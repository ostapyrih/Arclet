// System network service (spec 7.1, 7.3, 8.1): Wi-Fi with the saved network, network
// search, SNTP, system updates from GitHub Releases, and the store catalog and game
// downloads. Runs as one task on
// the system core; the launcher reads status() every frame and posts requests.
// Games never see it: the radio is off while a game runs (spec 4.5).
#pragma once
#include <stdint.h>
#include "identity.h"
#include "kernel/game_service_wire.h"
#include "kernel/cloud_database.h"

#include <memory>
#include <string>
#include <vector>

#include "kernel/store/catalog.h"

namespace arclet::network {

enum class Wifi : uint8_t { Off, Connecting, Connected, Failed };

struct Network {
  std::string ssid;
  int rssi;
  bool open;
};
enum class Update : uint8_t { Idle, Checking, UpToDate, Available, Downloading, Restarting, Failed };
enum class Store : uint8_t { Empty, Loading, Ready, Failed };  // Failed: no catalog at all
enum class Job : uint8_t { None, Downloading, Installed, Failed };

struct Status {
  Wifi wifi = Wifi::Off;
  std::string ssid, ip;
  bool saved = false;  // a network is remembered
  bool scanning = false;
  std::vector<Network> networks;  // the last search, strongest first
  Update update = Update::Idle;
  std::string version, changes_en, changes_uk, error;  // the release found / what went wrong
  int progress = 0;                                    // download, 0..100

  Store store = Store::Empty;
  std::shared_ptr<const store::Catalog> catalog;  // the last good one (maybe from the cache)
  std::shared_ptr<const store::Catalog> page_catalog;
  std::shared_ptr<const store::Entry> detail, remote_detail;
  uint32_t page = 0, pages = 0, page_epoch = 1;
  bool detail_loading = false, remote_detail_loading = false;
  bool catalog_cached = false;                    // not refreshed online since boot
  std::string store_error;
  Job job = Job::None;
  std::string job_id, job_error;
  int job_progress = 0;
  uint32_t installs = 0;  // goes up after every install: the library rescans
  std::string package_title;
  int package_progress = -1;  // Companion package stream; separate from catalog downloads
};

bool begin();  // starts the task; joins the saved network
Status status();
Wifi wifiState();

void scan();                                               // search for networks in range
void join(const std::string &ssid, const std::string &pass);  // remember it and connect
void forget();                                             // forget the saved network
void pause();         // radio off (a game is about to run)
bool tryPause();      // the same without waiting; false: work is still going on, call again or resume()
void resume();        // back in the launcher

// Only the kernel may create a launch scope; games see bounded dispatcher ops.
bool startDatabase(const cloud_database::Scope &scope);
int32_t verifyStudioDatabase();
cloud_database::Stage cloudStage(uint32_t bytes);  // a file for a body too large for RAM
void stopDatabase();
bool databaseAvailable(bool files = false);
int32_t databaseCall(int32_t operation, uint32_t arg, ArcLocal *message);

bool startGameServices(const cloud_database::Scope &scope);
void revokeGameServices(); // prunes a run immediately; keeps Testers' isolated worker until exit
void stopGameServices();   // supervisor only, after game is gone
bool submitGameService(int slot, const game_service::Command &);
bool takeGameService(game_service::Answer &);
bool gameSeatValid();
void endGameSeat();
void checkUpdate();
void installUpdate();  // after a check found one; reboots when done

void storeRefresh();                    // download the catalog again
void storePage(uint32_t page);  // 0 closes the browser and releases its page
void storeDetail(const std::string &id);
void storeRemoteDetail(const std::string &id);
void storeInstall(const std::string &id, volumes::Destination destination = volumes::Destination::DeviceDefault);  // download, check and install (or update) a game
std::string storeUrl();
void setStoreUrl(const std::string &url);  // dev console; "" = the default

bool serviceAvailable();
void downloadPackage(const std::string &url, const std::string &body, identity::Reply &out,
                  const std::vector<uint8_t> &icon);
bool submitSync(int slot, identity::Request request);
bool takeSync(identity::Reply &reply);
bool submitIdentity(int slot, const identity::Request &request);
bool takeIdentity(identity::Reply &reply);
void abandonIdentity();  // nobody will take the reply
identity::Reply runIdentity(int slot, const identity::Request &request);
#ifdef ARCLET_STUDIO_QEMU
std::string consoleKey();  // Studio signs its virtual consoles in as test players
#endif
const char *version();  // this firmware, "0.1.0"
std::string updateUrl();
bool setUpdateUrl(const std::string &url);  // dev console; "" = the default, false for an invalid override

}  // namespace arclet::network
