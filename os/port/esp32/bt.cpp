// Bluetooth LE gamepads on NimBLE (os/hal/bt.h): a HID-over-GATT host, central role only.
#include "hal/bt.h"

#include "sdkconfig.h"

#if CONFIG_BT_NIMBLE_ENABLED

#include <string.h>

#include <mutex>

#include "esp_bt.h"
#include "hal/hal.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"

extern "C" void ble_store_config_init(void);

namespace arclet::hal::bt {

namespace {

constexpr uint16_t kUuidHid = 0x1812, kUuidDis = 0x180A;
constexpr uint16_t kUuidReportMap = 0x2A4B, kUuidReport = 0x2A4D, kUuidPnp = 0x2A50;
constexpr uint16_t kUuidReportRef = 0x2908, kUuidCccd = 0x2902;
constexpr int kMaxBonds = 8;

struct Report {
  uint16_t val = 0, end = 0;  // value handle; last handle of its descriptors
  uint16_t ref = 0, cccd = 0;
  uint8_t id = 0, type = 0;  // type 1 = input
};

struct Range {
  uint16_t start = 0, end = 0;
};

std::mutex g_mu;  // g_dev
Device g_dev;
volatile bool g_started = false, g_synced = false;
volatile Mode g_mode = Mode::Reconnect;
volatile Link g_link = Link::None;
Events *g_events = nullptr;
uint8_t g_own_addr = 0;
uint16_t g_conn = BLE_HS_CONN_HANDLE_NONE;
volatile uint32_t g_notifies = 0;

// Discovery of the connected device: one GATT request at a time, steps in order.
enum Step { SVCS, HID_CHRS, DIS_CHRS, DSCS, REFS, MAP, PNP, SUBSCRIBE, DONE };
int g_step = SVCS;
size_t g_index = 0;
Range g_hid, g_dis;
std::vector<Report> g_reports;
std::vector<uint16_t> g_chr_defs;  // definition handles of the HID characteristics, in order
uint16_t g_map = 0, g_pnp = 0;
std::vector<uint8_t> g_map_data;

int gapEvent(ble_gap_event *e, void *);
void step();

uint16_t uuid16(const ble_uuid_t *u) { return u->type == BLE_UUID_TYPE_16 ? BLE_UUID16(u)->value : 0; }

void startScan() {
  if (!g_synced || g_link != Link::None) return;
  ble_gap_disc_cancel();
  if (g_mode == Mode::Reconnect && bondCount() == 0) return;  // nobody to wait for
  ble_gap_disc_params p = {};
  p.itvl = 0x60;    // 60 ms
  p.window = 0x30;  // listening half of it: a gamepad advertises in short bursts
  p.filter_duplicates = 1;
  p.passive = 0;  // scan responses carry the names
  const int rc = ble_gap_disc(g_own_addr, BLE_HS_FOREVER, &p, gapEvent, nullptr);
  if (rc && rc != BLE_HS_EALREADY && rc != BLE_HS_EDISABLED) hal::log("[bt] scan failed: %d\n", rc);
}

void fail(const char *what, int rc) {
  hal::log("[bt] %s failed: %d\n", what, rc);
  if (g_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(g_conn, BLE_ERR_REM_USER_CONN_TERM);
}

bool bonded(const ble_addr_t &a) {
  ble_addr_t peers[kMaxBonds];
  int n = 0;
  if (ble_store_util_bonded_peers(peers, &n, kMaxBonds)) return false;
  for (int i = 0; i < n; i++)
    if (memcmp(peers[i].val, a.val, 6) == 0) return true;
  return false;
}

// ---- GATT discovery callbacks

int onSvc(uint16_t, const ble_gatt_error *err, const ble_gatt_svc *s, void *) {
  if (err->status == 0) {
    const uint16_t u = uuid16(&s->uuid.u);
    if (u == kUuidHid && !g_hid.start) g_hid = {s->start_handle, s->end_handle};
    if (u == kUuidDis) g_dis = {s->start_handle, s->end_handle};
    return 0;
  }
  if (err->status != BLE_HS_EDONE) return fail("services", err->status), 0;
  if (!g_hid.start) return fail("no HID service:", 0), 0;
  g_step = HID_CHRS;
  step();
  return 0;
}

int onHidChr(uint16_t, const ble_gatt_error *err, const ble_gatt_chr *c, void *) {
  if (err->status == 0) {
    const uint16_t u = uuid16(&c->uuid.u);
    g_chr_defs.push_back(c->def_handle);
    if (u == kUuidReportMap) g_map = c->val_handle;
    if (u == kUuidReport && (c->properties & BLE_GATT_CHR_PROP_NOTIFY)) {
      Report r;
      r.val = c->val_handle;
      g_reports.push_back(r);
    }
    return 0;
  }
  if (err->status != BLE_HS_EDONE) return fail("characteristics", err->status), 0;
  // A report's descriptors end where the next characteristic starts.
  for (Report &r : g_reports) {
    r.end = g_hid.end;
    for (uint16_t d : g_chr_defs)
      if (d > r.val) {
        r.end = uint16_t(d - 1);
        break;
      }
  }
  if (!g_map || g_reports.empty()) return fail("no HID reports:", 0), 0;
  g_step = DIS_CHRS;
  step();
  return 0;
}

int onDisChr(uint16_t, const ble_gatt_error *err, const ble_gatt_chr *c, void *) {
  if (err->status == 0) {
    if (uuid16(&c->uuid.u) == kUuidPnp) g_pnp = c->val_handle;
    return 0;
  }
  g_step = DSCS;  // Device Information is optional
  g_index = 0;
  step();
  return 0;
}

int onDsc(uint16_t, const ble_gatt_error *err, uint16_t, const ble_gatt_dsc *d, void *) {
  if (err->status == 0) {
    Report &r = g_reports[g_index];
    const uint16_t u = uuid16(&d->uuid.u);
    if (u == kUuidReportRef) r.ref = d->handle;
    if (u == kUuidCccd) r.cccd = d->handle;
    return 0;
  }
  if (err->status != BLE_HS_EDONE) return fail("descriptors", err->status), 0;
  g_index++;
  step();
  return 0;
}

int onRef(uint16_t, const ble_gatt_error *err, ble_gatt_attr *a, void *) {
  Report &r = g_reports[g_index];
  if (err->status == 0 && a && OS_MBUF_PKTLEN(a->om) >= 2) {
    uint8_t b[2];
    os_mbuf_copydata(a->om, 0, 2, b);
    r.id = b[0];
    r.type = b[1];
  } else {
    r.type = 1;  // no reference: an input report without an id
  }
  g_index++;
  step();
  return 0;
}

int onMap(uint16_t, const ble_gatt_error *err, ble_gatt_attr *a, void *) {
  if (err->status == 0) {
    const uint16_t n = OS_MBUF_PKTLEN(a->om);
    const size_t at = g_map_data.size();
    if (at + n > 2048) return fail("report map size", int(at + n)), BLE_HS_EDONE;
    g_map_data.resize(at + n);
    os_mbuf_copydata(a->om, 0, n, g_map_data.data() + at);
    return 0;
  }
  if (err->status != BLE_HS_EDONE) return fail("report map", err->status), 0;
  g_step = PNP;
  step();
  return 0;
}

int onPnp(uint16_t, const ble_gatt_error *err, ble_gatt_attr *a, void *) {
  if (err->status == 0 && a && OS_MBUF_PKTLEN(a->om) >= 7) {
    uint8_t b[7];
    os_mbuf_copydata(a->om, 0, 7, b);
    std::lock_guard<std::mutex> l(g_mu);
    g_dev.vendor = uint16_t(b[1] | b[2] << 8);
    g_dev.product = uint16_t(b[3] | b[4] << 8);
  }
  g_step = SUBSCRIBE;
  g_index = 0;
  step();
  return 0;
}

int onWrite(uint16_t, const ble_gatt_error *err, ble_gatt_attr *, void *) {
  if (err->status) return fail("subscribe", err->status), 0;
  g_index++;
  step();
  return 0;
}

int onMtu(uint16_t, const ble_gatt_error *, uint16_t, void *) {
  g_step = SVCS;
  step();
  return 0;
}

// The next request of the discovery, or "ready" at the end.
void step() {
  int rc = 0;
  switch (g_step) {
    case SVCS: rc = ble_gattc_disc_all_svcs(g_conn, onSvc, nullptr); break;
    case HID_CHRS: rc = ble_gattc_disc_all_chrs(g_conn, g_hid.start, g_hid.end, onHidChr, nullptr); break;
    case DIS_CHRS:
      if (!g_dis.start) {
        g_step = DSCS;
        g_index = 0;
        return step();
      }
      rc = ble_gattc_disc_all_chrs(g_conn, g_dis.start, g_dis.end, onDisChr, nullptr);
      break;
    case DSCS:
      if (g_index >= g_reports.size()) {
        g_step = REFS;
        g_index = 0;
        return step();
      }
      if (g_reports[g_index].end <= g_reports[g_index].val) {
        g_index++;
        return step();
      }
      // NimBLE starts at the value handle itself and reports what follows it.
      rc = ble_gattc_disc_all_dscs(g_conn, g_reports[g_index].val, g_reports[g_index].end, onDsc, nullptr);
      break;
    case REFS:
      while (g_index < g_reports.size() && !g_reports[g_index].ref) g_reports[g_index++].type = 1;
      if (g_index >= g_reports.size()) {
        g_step = MAP;
        return step();
      }
      rc = ble_gattc_read(g_conn, g_reports[g_index].ref, onRef, nullptr);
      break;
    case MAP:
      g_map_data.clear();
      rc = ble_gattc_read_long(g_conn, g_map, 0, onMap, nullptr);
      break;
    case PNP:
      if (!g_pnp) {
        g_step = SUBSCRIBE;
        g_index = 0;
        return step();
      }
      rc = ble_gattc_read(g_conn, g_pnp, onPnp, nullptr);
      break;
    case SUBSCRIBE: {
      while (g_index < g_reports.size() && (g_reports[g_index].type != 1 || !g_reports[g_index].cccd)) g_index++;
      if (g_index >= g_reports.size()) {
        g_step = DONE;
        return step();
      }
      static const uint8_t on[2] = {1, 0};  // notifications
      rc = ble_gattc_write_flat(g_conn, g_reports[g_index].cccd, on, sizeof on, onWrite, nullptr);
      break;
    }
    case DONE: {
      {
        std::lock_guard<std::mutex> l(g_mu);
        g_dev.report_map = g_map_data;
      }
      g_link = Link::Ready;
      for (const Report &r : g_reports)
        hal::log("[bt] report handle %u id %u type %u ref %u cccd %u\n", r.val, r.id, r.type, r.ref, r.cccd);
      hal::log("[bt] gamepad ready: %s, %u reports, map %u bytes\n", g_dev.name.c_str(), unsigned(g_reports.size()),
               unsigned(g_map_data.size()));
      if (g_events) g_events->ready();
      return;
    }
  }
  if (rc) fail("gatt request", rc);
}

// ---- GAP

bool isGamepadAdvert(const ble_hs_adv_fields &f) {
  for (int i = 0; i < f.num_uuids16; i++)
    if (f.uuids16[i].value == kUuidHid) return true;
  return f.appearance_is_present && f.appearance >= 0x03C0 && f.appearance <= 0x03C4;  // HID, joystick, gamepad
}

void connectTo(const ble_addr_t &a, const char *name, size_t name_len) {
  ble_gap_disc_cancel();
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_dev = Device{};
    g_dev.name.assign(name ? name : "", name ? name_len : 0);
  }
  g_link = Link::Connecting;
  const int rc = ble_gap_connect(g_own_addr, &a, 5000, nullptr, gapEvent, nullptr);
  if (rc) {
    hal::log("[bt] connect failed: %d\n", rc);
    g_link = Link::None;
    startScan();
  }
}

int gapEvent(ble_gap_event *e, void *) {
  switch (e->type) {
    case BLE_GAP_EVENT_DISC: {
      if (g_link != Link::None) return 0;
      ble_hs_adv_fields f;
      if (ble_hs_adv_parse_fields(&f, e->disc.data, e->disc.length_data)) memset(&f, 0, sizeof f);
      const bool known = bonded(e->disc.addr);
      const bool connectable = e->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                               e->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND;
      if (!connectable) return 0;
      if (known || (g_mode == Mode::Pair && isGamepadAdvert(f) && (f.flags & BLE_HS_ADV_F_DISC_GEN))) {
        hal::log("[bt] %s gamepad '%.*s' rssi %d\n", known ? "known" : "new", int(f.name_len),
                 f.name ? reinterpret_cast<const char *>(f.name) : "", e->disc.rssi);
        connectTo(e->disc.addr, reinterpret_cast<const char *>(f.name), f.name_len);
      }
      return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE: startScan(); return 0;
    case BLE_GAP_EVENT_CONNECT:
      if (e->connect.status) {
        g_link = Link::None;
        startScan();
        return 0;
      }
      g_conn = e->connect.conn_handle;
      g_step = SVCS;
      g_index = 0;
      g_hid = g_dis = {};
      g_reports.clear();
      g_chr_defs.clear();
      g_map = g_pnp = 0;
      // Encryption first: a bonded gamepad restores it, a new one pairs (Just Works).
      if (int rc = ble_gap_security_initiate(g_conn)) fail("security", rc);
      return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
      if (e->enc_change.status) {
        hal::log("[bt] encryption failed: %d\n", e->enc_change.status);
        ble_gap_conn_desc d;
        // The gamepad forgot us (paired with another device): forget it too.
        if (e->enc_change.status == BLE_HS_ERR_HCI_BASE + BLE_ERR_PINKEY_MISSING &&
            ble_gap_conn_find(e->enc_change.conn_handle, &d) == 0)
          ble_store_util_delete_peer(&d.peer_id_addr);
        ble_gap_terminate(e->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
      }
      ble_gattc_exchange_mtu(g_conn, onMtu, nullptr);
      return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
      ble_gap_conn_desc d;
      if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
      return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
      g_notifies = g_notifies + 1;
      if (g_link != Link::Ready || !g_events) return 0;
      for (const Report &r : g_reports)
        if (r.val == e->notify_rx.attr_handle) {
          static uint8_t b[512];  // HID parser limit; only used by the NimBLE callback
          uint16_t n = 0;
          if (ble_hs_mbuf_to_flat(e->notify_rx.om, b, sizeof b, &n) == 0) g_events->report(r.id, b, n);
          break;
        }
      return 0;
    }
    case BLE_GAP_EVENT_DISCONNECT: {
      const bool was = g_link == Link::Ready;
      hal::log("[bt] disconnected: %d\n", e->disconnect.reason);
      g_conn = BLE_HS_CONN_HANDLE_NONE;
      g_link = Link::None;
      if (was && g_events) g_events->lost();
      startScan();
      return 0;
    }
    default: return 0;
  }
}

void onSync() {
  ble_hs_util_ensure_addr(0);
  ble_hs_id_infer_auto(0, &g_own_addr);
  g_synced = true;
  startScan();
}

void onReset(int reason) {
  g_synced = false;
  hal::log("[bt] stack reset: %d\n", reason);
}

void hostTask(void *) {
  nimble_port_run();  // returns after nimble_port_stop()
  nimble_port_freertos_deinit();
}

}  // namespace

bool supported() { return true; }
uint32_t notifications() { return g_notifies; }

bool start() {
  if (g_started) return true;
#if CONFIG_IDF_TARGET_ESP32
  static bool released = false;  // classic Bluetooth is never used: its RAM goes back to the heap
  if (!released) {
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    released = true;
  }
#endif
  if (esp_err_t err = nimble_port_init()) {
    hal::log("[bt] start failed: %d\n", int(err));
    return false;
  }
  ble_hs_cfg.sync_cb = onSync;
  ble_hs_cfg.reset_cb = onReset;
  ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
  ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;  // Just Works: a console has no PIN to show
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_mitm = 0;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_store_config_init();
  g_started = true;
  nimble_port_freertos_init(hostTask);
  return true;
}

void stop() {
  if (!g_started) return;
  const bool was = g_link == Link::Ready;
  nimble_port_stop();
  nimble_port_deinit();
  g_started = false;
  g_synced = false;
  g_link = Link::None;
  g_conn = BLE_HS_CONN_HANDLE_NONE;
  if (was && g_events) g_events->lost();
}

bool started() { return g_started; }

void setMode(Mode m) {
  g_mode = m;
  if (g_synced && g_link == Link::None) startScan();
}
Mode mode() { return g_mode; }

Link link() { return g_link; }
Device device() {
  std::lock_guard<std::mutex> l(g_mu);
  return g_dev;
}
void disconnect() {
  if (g_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(g_conn, BLE_ERR_REM_USER_CONN_TERM);
}

int bondCount() {
  if (!g_started) return 0;
  ble_addr_t peers[kMaxBonds];
  int n = 0;
  return ble_store_util_bonded_peers(peers, &n, kMaxBonds) ? 0 : n;
}

void forgetAll() {
  disconnect();
  if (g_started) {
    ble_store_clear();
    return;
  }
  nvs_handle_t h;  // radio off: the bonds are only in NimBLE's NVS namespace
  if (nvs_open("nimble_bond", NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_all(h);
    nvs_commit(h);
    nvs_close(h);
  }
}

void setEvents(Events *e) { g_events = e; }

}  // namespace arclet::hal::bt

#else  // no Bluetooth in this build

namespace arclet::hal::bt {
bool supported() { return false; }
uint32_t notifications() { return 0; }
bool start() { return false; }
void stop() {}
bool started() { return false; }
void setMode(Mode) {}
Mode mode() { return Mode::Reconnect; }
Link link() { return Link::None; }
Device device() { return {}; }
void disconnect() {}
int bondCount() { return 0; }
void forgetAll() {}
void setEvents(Events *) {}
}  // namespace arclet::hal::bt

#endif
