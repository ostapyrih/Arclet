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
   Names in game.json: "store", "launch", "wifi", "java". A request without its permission
   does nothing. An app that asks for a bit this OS does not know needs a newer OS. */
enum {
  ARC_PERM_STORE = 1u << 0,   /* browse the catalog, install */
  ARC_PERM_LAUNCH = 1u << 1,  /* start a game after the app */
  ARC_PERM_WIFI = 1u << 2,    /* look for, join and forget networks */
  ARC_PERM_JAVA = 1u << 3,    /* run a Java ME game (java_host) */
  ARC_PERM_ALL = (1u << 4) - 1,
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
} ArcSystemApi;

#ifdef __cplusplus
}
#endif

#endif /* ARCLET_SYSTEM_APP_H */
