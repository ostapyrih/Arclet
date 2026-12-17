/* System API: the contract between Arclet OS and its own apps (spec 6.5). It belongs to this
 * repository and is not part of the public SDK; a game never gets it.
 *
 * A system app is a .arc module with "kind": "system" in game.json. The console runs it only
 * when it is signed by the project key, or by a key the project key vouched for under the
 * name "system" or "store". The app lists what it may touch ("permissions") and the oldest
 * OS it runs on ("min_system"); both are signed with the module and checked when it is
 * installed and again when it starts.
 *
 *   const ArcSystemApi *app = (const ArcSystemApi *)sys->system_app();  // NULL for a game
 *
 * The app runs in its own task. Everything it asks for is queued and done by the kernel's
 * main task; everything it reads is a snapshot the main task published. A read after a
 * request already shows that request.
 */
#ifndef ARCLET_SYSTEM_APP_H
#define ARCLET_SYSTEM_APP_H

#include <stdint.h>

#include <arclet/system_api.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- what an app may do ----------------
   Names in game.json: the lower-case ends of these constants. A request without its permission
   does nothing. An app that asks for a bit this OS does not know needs a newer OS. */
enum {
  ARC_PERM_STORE = 1u << 0,   /* browse the catalog, install */
  ARC_PERM_LAUNCH = 1u << 1,  /* start a game after the app */
  ARC_PERM_WIFI = 1u << 2,    /* look for, join and forget networks */
  ARC_PERM_JAVA = 1u << 3,    /* run a Java ME game (java_host) */
  ARC_PERM_SETTINGS = 1u << 4, /* language, sound, screen, the console's name and details */
  ARC_PERM_GAMEPAD = 1u << 5,  /* pair and forget gamepads */
  ARC_PERM_UPDATE = 1u << 6,   /* look for a new system and install it */
  ARC_PERM_STORAGE = 1u << 7,  /* move and delete files, format the card */
  ARC_PERM_RESET = 1u << 8,    /* factory reset */
  ARC_PERM_ALL = (1u << 9) - 1,
  /* Apps published before permissions existed: the Store and Java ME. Fixed. */
  ARC_PERM_LEGACY = ARC_PERM_STORE | ARC_PERM_LAUNCH | ARC_PERM_WIFI | ARC_PERM_JAVA,
};

/* Follows ArcManifest inside the module's manifest (header.manifest_size covers both). An
   OS from before this block skips it. */
#define ARC_SYSTEM_MANIFEST_MAGIC 0x50535241u /* "ARSP" */
typedef struct ArcSystemManifest {
  uint32_t magic;
  uint16_t size;         /* sizeof(ArcSystemManifest), or more from a newer packer */
  uint16_t reserved;
  uint32_t permissions;  /* ARC_PERM_* */
  uint32_t min_system;   /* major << 16 | minor << 8 | patch */
} ArcSystemManifest;

/* ---------------- the console's state: no permission needed ---------------- */
enum { ARC_WIFI_OFF = 0, ARC_WIFI_CONNECTING = 1, ARC_WIFI_CONNECTED = 2, ARC_WIFI_FAILED = 3 };
typedef struct ArcSystemState {
  int16_t clock;      /* local time, minutes since midnight; -1 = not known yet */
  int8_t battery;     /* 0..100; -1 = unknown */
  uint8_t wifi;       /* ARC_WIFI_* */
  uint8_t language;   /* ARC_LANG_* */
  uint8_t reserved[3];
} ArcSystemState;

/* ---------------- widgets: the launcher's own look ----------------
   Every drawing call uses the canvas that ui->begin() set up. Colours are palette
   indexes of the current theme; ask color() rather than hard-coding them. */
enum {
  ARC_UI_BG = 0,      /* screen background */
  ARC_UI_FG = 1,      /* text */
  ARC_UI_DIM = 2,     /* secondary text */
  ARC_UI_SEL_BG = 3,  /* selected row */
  ARC_UI_SEL_FG = 4,
  ARC_UI_WARN = 5,    /* errors, "cannot be played here" */
  ARC_UI_PANEL = 6,   /* cards, dialogs */
  ARC_UI_ACCENT = 7,  /* progress, focus */
};
enum { ARC_UI_BAR_H = 0, ARC_UI_ROW_H = 1, ARC_UI_PAD = 2 }; /* metric() */

typedef struct ArcUiItem {
  const char *label;
  const char *value;  /* right-aligned; NULL = none */
  uint8_t enabled;    /* 0 = drawn dimmed, A does nothing */
  uint8_t info;       /* a read-only line the cursor skips */
  uint8_t reserved[2];
} ArcUiItem;

/* list(): called every frame to refill the items (state may change while the list is
   shown). Returns how many it wrote (at most max) and may set *message (shown above). */
typedef uint32_t (*ArcUiListFill)(void *ctx, ArcUiItem *items, uint32_t max, const char **message);

typedef struct ArcUi {
  uint16_t size; /* sizeof(ArcUi) */
  uint16_t reserved;

  void (*begin)(void);                 /* canvas, fonts and frame rate of the launcher */
  int (*mono)(void);                   /* 1 = 128x64 mono display */
  uint32_t (*color)(uint32_t role);    /* ARC_UI_* colour roles */
  int (*metric)(uint32_t which);       /* ARC_UI_BAR_H, ... */
  /* Input of this frame for menus: ARC_BTN_UP/DOWN/LEFT/RIGHT/A/B (after next_frame()). */
  uint32_t (*navigation)(void);

  /* ---- drawing */
  void (*status_bar)(const char *title);   /* title, battery; call after gfx_clear() */
  void (*box)(int x, int y, int w, int h, int radius, uint32_t color);
  void (*frame)(int x, int y, int w, int h, int radius, int thickness, uint32_t color, uint32_t inside);
  /* Cuts text to max_w pixels (current font), ending in "..". Returns out. */
  const char *(*fit)(const char *utf8, int max_w, char *out, uint32_t out_size);
  /* A game's tile with optional base64-encoded 16x16 RGB332 icon. If icon_base64 is NULL
     or missing, falls back to initials. */
  void (*game_tile)(const char *id, const char *title, const char *icon_base64, int x, int y, int size, int selected, int unavailable);
  void (*progress)(int x, int y, int w, int percent);  /* a progress bar with the number below */

  /* ---- whole screens: they run their own frame loop and return */
  /* A list with a status bar. Returns the chosen item, or -1 = back (B or HOME). */
  int (*list)(const char *title, ArcUiListFill fill, void *ctx, int *selected);
  /* A dialog with 1-3 buttons. Returns the button, or -1 = back. */
  int (*dialog)(const char *title, const char *message, const char *const *buttons, uint32_t count, int selected);
  void (*wifi_settings)(void);         /* the system's Wi-Fi screen */
} ArcUi;

/* ---------------- the store (privileged) ---------------- */
enum { ARC_STORE_EMPTY = 0, ARC_STORE_LOADING = 1, ARC_STORE_READY = 2, ARC_STORE_FAILED = 3 };
enum { ARC_JOB_NONE = 0, ARC_JOB_DOWNLOADING = 1, ARC_JOB_DONE = 2, ARC_JOB_FAILED = 3 };
enum { ARC_GAME_GET = 0, ARC_GAME_INSTALLED = 1, ARC_GAME_UPDATE = 2 };

/* Strings stay valid until the next store_status() call. */
typedef struct ArcStoreStatus {
  uint8_t state;     /* ARC_STORE_* */
  uint8_t cached;    /* the list was not refreshed online since boot */
  uint8_t online;    /* Wi-Fi connected */
  uint8_t job;       /* ARC_JOB_*: the last install */
  int32_t progress;  /* ARC_JOB_DOWNLOADING: 0..100 */
  uint32_t count;    /* games: store_game(0 .. count-1) */
  const char *date, *error, *job_id, *job_error;
} ArcStoreStatus;

typedef struct ArcStoreGame {
  const char *id, *title, *author, *genre, *description, *license, *version; /* in the UI language */
  const char *icon_base64;  /* optional: base64-encoded 16x16 RGB332 icon */
  const char *missing;  /* "" = playable here; else what this console lacks */
  uint32_t version_num, size;
  uint8_t state;        /* ARC_GAME_* */
  uint8_t reserved[3];
} ArcStoreGame;

/* ---------------- the console itself ----------------
   Strings in these structs stay valid until the next call of the same function. Without
   the permission a status is all zeros (its strings are "") and a request does nothing. */
enum { ARC_SET_LANGUAGE = 0, ARC_SET_VOLUME = 1, ARC_SET_BRIGHTNESS = 2, ARC_SET_THEME = 3 };
typedef struct ArcSettings {
  uint8_t language;     /* ARC_LANG_* */
  uint8_t volume;       /* 0..10 */
  uint8_t brightness;   /* 1..4 */
  uint8_t theme, theme_count;  /* colours of mono games on a colour display */
  uint8_t reserved[3];
  const char *theme_name;
} ArcSettings;

typedef struct ArcSystemInfo {
  const char *version, *board, *chip, *name;  /* name: what the owner called this console */
  uint64_t flash_used, flash_total, card_used, card_total;  /* bytes; total 0 = unknown or none */
  uint32_t ram_free, psram_free, psram_total;
  uint8_t storage_pending;  /* the sizes are still being measured */
  uint8_t can_format;       /* there is a card to format */
  uint8_t on_card;          /* bit ARC_FILES_*: new files of this kind go to the card */
  uint8_t reserved;
} ArcSystemInfo;

typedef struct ArcNetStatus {
  uint8_t state;      /* ARC_WIFI_* */
  uint8_t saved;      /* a network is remembered */
  uint8_t scanning;
  uint8_t reserved;
  uint32_t count;     /* networks found: net_network(0 .. count-1), strongest first */
  const char *ssid, *ip;
} ArcNetStatus;
typedef struct ArcNetwork {
  const char *ssid;
  int16_t rssi;       /* dBm */
  uint8_t open;       /* no password */
  uint8_t reserved;
} ArcNetwork;

enum { ARC_PAD_PAIR = 0, ARC_PAD_CANCEL = 1, ARC_PAD_FORGET = 2 };
typedef struct ArcPadStatus {
  uint8_t supported, pairing, connecting, connected;
  uint8_t paired;     /* a gamepad is remembered */
  uint8_t reserved[3];
  const char *name;   /* the connected one */
} ArcPadStatus;

enum {
  ARC_UPDATE_IDLE = 0, ARC_UPDATE_CHECKING = 1, ARC_UPDATE_NONE = 2, ARC_UPDATE_AVAILABLE = 3,
  ARC_UPDATE_DOWNLOADING = 4, ARC_UPDATE_RESTARTING = 5, ARC_UPDATE_FAILED = 6,
};
typedef struct ArcUpdateStatus {
  uint8_t state;      /* ARC_UPDATE_* */
  uint8_t progress;   /* DOWNLOADING: 0..100 */
  uint8_t reserved[2];
  const char *current, *version, *changes, *error;  /* version, changes: the one found */
} ArcUpdateStatus;

/* Files: storage_list() takes a list, storage_file() reads it, storage_move() and
   storage_delete() act on a row of it. Take a new list after a change. */
enum { ARC_FILES_GAMES = 0, ARC_FILES_APPS = 1, ARC_FILES_SAVES = 2, ARC_FILES_KINDS = 3 };
typedef struct ArcFile {
  const char *title;
  uint32_t size;
  uint8_t card;       /* on the SD card */
  uint8_t reserved[3];
} ArcFile;

/* The console's name belongs to the account of its owner and is changed online. */
enum { ARC_NAME_IDLE = 0, ARC_NAME_WAITING = 1, ARC_NAME_DONE = 2 };
typedef struct ArcConsoleName {
  uint8_t state;      /* ARC_NAME_* */
  uint8_t linked;     /* this player has an Arclet ID here */
  uint8_t owner;      /* DONE: this player may rename the console */
  uint8_t reserved;
  int32_t status;     /* DONE: 200, an HTTP error, or 0 = the service is offline */
  const char *name;   /* DONE, 200: the current name */
} ArcConsoleName;

typedef struct ArcSystemApi {
  uint16_t size; /* sizeof(ArcSystemApi) */
  uint16_t reserved;
  const ArcUi *ui;

  void (*store_status)(ArcStoreStatus *out); /* a fresh snapshot of the catalog and the install job */
  int (*store_game)(uint32_t i, ArcStoreGame *out); /* 0 = no such game */
  void (*store_refresh)(void);                 /* download the catalog again (background) */
  void (*store_install)(const char *id);       /* download, check and install (background) */
  /* Start this game once the app returns from game_main (the "Play" button). */
  void (*launch_after)(const char *id);
  const struct ArcJavaHost *java_host; /* only while launching an installed MIDlet */
  void (*store_page)(uint32_t page); /* 1-based; 0 releases page */
  void (*store_page_info)(uint32_t *page, uint32_t *pages);
  void (*store_detail)(const char *id); /* load full verified record by ID */
  int (*store_detail_status)(ArcStoreGame *out); /* 0 pending, 1 ready, -1 failed, -2 unsupported */

  uint32_t permissions;                /* what this app was granted: ARC_PERM_* */
  void (*state)(ArcSystemState *out);  /* cheap: call it every frame */
  void (*canvas)(void);                /* the system screens' canvas, for arc::ui */

  /* ---- since 0.1.43. "Returns 1" calls wait until the kernel has finished. */
  void (*settings)(ArcSettings *out);                 /* SETTINGS */
  void (*set_setting)(uint32_t which, int value);     /* ARC_SET_*; out of range = ignored */
  void (*system_info)(ArcSystemInfo *out);
  void (*console_name)(ArcConsoleName *out);
  void (*console_name_request)(const char *name);     /* NULL = ask for it, else rename */

  void (*net_status)(ArcNetStatus *out);              /* WIFI */
  int (*net_network)(uint32_t i, ArcNetwork *out);    /* of the last net_status(); 0 = no such one */
  void (*net_scan)(void);
  void (*net_join)(const char *ssid, const char *password);
  void (*net_forget)(void);

  void (*pad_status)(ArcPadStatus *out);              /* GAMEPAD */
  void (*pad_command)(uint32_t command);              /* ARC_PAD_* */

  void (*update_status)(ArcUpdateStatus *out);        /* UPDATE */
  void (*update_check)(void);
  void (*update_install)(void);                       /* the console restarts when it is done */

  void (*storage_measure)(void);                      /* STORAGE: refresh the sizes in system_info() */
  uint32_t (*storage_list)(uint32_t kind);            /* ARC_FILES_*: how many */
  int (*storage_file)(uint32_t i, ArcFile *out);
  int (*storage_move)(uint32_t i);                    /* to the other volume; 1 = done */
  int (*storage_delete)(uint32_t i);
  int (*storage_default)(uint32_t kind, int card);    /* where new files go */
  int (*storage_format)(void);                        /* erases the card */

  int (*factory_reset)(void);                         /* RESET: then return from game_main */

  uint32_t (*taps)(void);                             /* ARC_BTN_*: presses since the last next_frame(),
                                                         also those that ended during a slow frame */
} ArcSystemApi;

#ifdef __cplusplus
}
#endif

#endif /* ARCLET_SYSTEM_APP_H */
