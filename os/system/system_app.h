/* System API: the contract between Arclet OS and its own apps (spec 6.5). It belongs to this
 * repository and is not part of the public SDK; a game never gets it.
 *
 * A system app is a .arc module with "kind": "system" in game.json. The console runs it only
 * when it is signed by the project key, or by a key the project key vouched for under the
 * name "system" or "store". The app lists what it may touch ("permissions") and the oldest
 * OS it runs on ("min_system"); both are signed with the module and checked when it is
 * installed and again when it starts.
 *
 *   const ArcSystemApi *app = arc_system_api(sys);  // NULL for a game
 *
 * The app runs in its own task. Everything it asks for is queued and done by the kernel's
 * main task; everything it reads is a snapshot the main task published. A read after a
 * request already shows that request.
 */
#ifndef ARCLET_SYSTEM_APP_H
#define ARCLET_SYSTEM_APP_H

#include <stddef.h>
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
  ARC_PERM_LAUNCH = 1u << 1,  /* start a game or another app after this one */
  ARC_PERM_WIFI = 1u << 2,    /* look for, join and forget networks */
  ARC_PERM_JAVA = 1u << 3,    /* run a Java ME game (java_host) */
  ARC_PERM_SETTINGS = 1u << 4, /* language, sound, screen, the console's name and details */
  ARC_PERM_GAMEPAD = 1u << 5,  /* pair and forget gamepads */
  ARC_PERM_UPDATE = 1u << 6,   /* look for a new system and install it */
  ARC_PERM_STORAGE = 1u << 7,  /* move and delete files, format the card */
  ARC_PERM_RESET = 1u << 8,    /* factory reset */
  ARC_PERM_GAMES = 1u << 9,    /* the library: list and delete games, erase saves */
  ARC_PERM_PLAYERS = 1u << 10, /* player profiles and their achievements */
  ARC_PERM_ACCOUNT = 1u << 11, /* Arclet ID: sign in and out, requests from the web Store */
  ARC_PERM_SOCIAL = 1u << 12,  /* Arclet ID: friends and chat */
  ARC_PERM_ALL = (1u << 13) - 1,
};

/* Required after ArcManifest for each system app and driver, even with zero permissions. */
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
/* Nonzero is external power, preserving earlier boolean clients. */
enum { ARC_POWER_NONE_OR_UNKNOWN = 0, ARC_POWER_CONNECTED = 1, ARC_POWER_FULL = 2 };
typedef struct ArcSystemState {
  int16_t clock;      /* local time, minutes since midnight; -1 = not known yet */
  int8_t battery;     /* 0..100; -1 = unknown */
  uint8_t wifi;       /* ARC_WIFI_* */
  uint8_t language;   /* ARC_LANG_* */
  uint8_t power;      /* ARC_POWER_*; layout and nonzero external-power convention unchanged. */
  uint8_t developer;  /* developer mode is on */
  uint8_t reserved;
} ArcSystemState;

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
  uint32_t drivers;  /* since 0.1.54: store_driver(0 .. drivers-1) */
} ArcStoreStatus;

typedef struct ArcStoreGame {
  const char *id, *title, *author, *genre, *description, *license, *version; /* in the UI language */
  const char *icon_base64;  /* optional: base64-encoded 16x16 RGB332 icon */
  const char *missing;  /* "" = playable here; else what this console lacks */
  uint32_t version_num, size;
  uint8_t state;        /* ARC_GAME_* */
  uint8_t reserved[3];
} ArcStoreGame;

/* Optional game storage operations; these do not change existing ABI structs. */
enum { ARC_GAME_STORAGE_FLASH = 0, ARC_GAME_STORAGE_SD = 1, ARC_GAME_STORAGE_ASK = 2,
       ARC_GAME_STORAGE_CONFLICT = 4 };
enum { ARC_INSTALL_TARGET_UNKNOWN = 0, ARC_INSTALL_TARGET_READY = 1,
       ARC_INSTALL_TARGET_UNMOUNTED, ARC_INSTALL_TARGET_FULL,
       ARC_INSTALL_TARGET_OTHER_VOLUME, ARC_INSTALL_TARGET_SD_REQUIRED };
/* ---------------- the console itself ----------------
   Strings in these structs stay valid until the next call of the same function. Without
   the permission a status is all zeros (its strings are "") and a request does nothing. */
enum { ARC_SET_LANGUAGE = 0, ARC_SET_VOLUME = 1, ARC_SET_BRIGHTNESS = 2, ARC_SET_THEME = 3,
       ARC_SET_ZONE = 4 };
typedef struct ArcSettings {
  uint8_t language;     /* ARC_LANG_* */
  uint8_t volume;       /* 0..10 */
  uint8_t brightness;   /* 1..4 */
  uint8_t theme, theme_count;  /* colours of mono games on a colour display */
  uint8_t reserved;
  uint16_t zone;        /* the time zone: system/zones.h */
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

/* ---------------- the library ---------------- */
#define ARC_GAMES_PAGE 12u
enum { ARC_GAME_RUNTIME_NATIVE = 0, ARC_GAME_RUNTIME_JAVA_ME = 1 };
typedef struct ArcGame {
  const char *id, *title, *author;  /* title in the system language */
  const char *missing;              /* "" = playable here, else what this console lacks */
  const uint8_t *icon;              /* 16x16 RGB332, or NULL */
  uint32_t version;                 /* major << 16 | minor << 8 | patch */
  uint32_t size, save_bytes;
} ArcGame;

/* ---------------- player profiles ---------------- */
#define ARC_PLAYERS_MAX 4u
#define ARC_PLAYER_NAME_MAX 12u
typedef struct ArcPlayers {
  uint8_t count, active;  /* active: a slot */
  uint8_t linked;         /* bit per slot: signed in with Arclet ID, which gives it its name */
  uint8_t attached;       /* the active one may still be linked on the server: detach it before erasing */
  const char *names[ARC_PLAYERS_MAX]; /* by slot; "" = a free slot */
} ArcPlayers;
typedef struct ArcAward {
  const char *game, *title;
  uint32_t progress, goal;
} ArcAward;

/* ---------------- Arclet ID ----------------
   One question to Arclet Network at a time, for the active player. The session, the ticket
   of a browser sign-in and the number of a Store request stay in the kernel. */
enum {
  ARC_ID_ME = 0,           /* ACCOUNT: nick, owner */
  ARC_ID_LOGIN = 1,        /* nick, password */
  ARC_ID_REGISTER = 2,     /* nick, password, email or NULL; answers with a recovery code */
  ARC_ID_RECOVER = 3,      /* nick, password (the new one), recovery; answers with a new code */
  ARC_ID_BROWSER = 4,      /* answers with a code to enter on the site */
  ARC_ID_BROWSER_CHECK = 5, /* nick is "" until somebody entered it */
  ARC_ID_BROWSER_FINISH = 6, /* signs in the nick of the last check */
  ARC_ID_LOGOUT = 7,
  ARC_ID_PENDING = 8,      /* the owner's next Store request: waiting, requester, operation, game */
  ARC_ID_ACCEPT = 9,       /* the request of the last ARC_ID_PENDING */
  ARC_ID_REJECT = 10,
  ARC_ID_LINKS = 11,       /* PLAYERS: nick, owner, and who else is linked to this console (items) */
  ARC_ID_DETACH = 12,      /* nick: the new owner, or NULL */
  ARC_ID_SOCIAL = 13,      /* SOCIAL: action, nick, text, cursor; answers with items, next, unread */
  ARC_ID_AWARD_ART = 14,   /* PLAYERS: cursor is local award index; answer operation=visible/hidden, code=packed-art hex */
  ARC_ID_COUNT
};
typedef struct ArcIdRequest {
  uint32_t op;
  const char *nick, *password, *email, *recovery, *action, *text; /* NULL = "" */
  uint64_t cursor;
} ArcIdRequest;
enum { ARC_ID_IDLE = 0, ARC_ID_WAITING = 1, ARC_ID_DONE = 2 };
typedef struct ArcIdAnswer {
  uint8_t state;   /* ARC_ID_IDLE ... */
  uint8_t linked;  /* the active player is signed in */
  uint8_t owner, waiting;
  int32_t status;  /* like HTTP; 0 = no Wi-Fi; negative = no answer, why: ApiFailure in hal/net.h */
  uint32_t items, unread; /* a refused sign-in (409) has a code: "account" = this player has another
                             Arclet ID, "slot:N" = this Arclet ID belongs to the player in slot N */
  uint64_t next;   /* cursor of the next page, 0 = none */
  const char *nick, *code, *recovery, *requester, *operation, *game;
} ArcIdAnswer;
typedef struct ArcIdItem {
  uint64_t id;
  uint32_t unread;
  const char *nick, *state, *status, *avatar, *game, *text, *at;
} ArcIdItem;

#define ARC_SYSTEM_VERSION ARC_VERSION(1, 0)
#ifndef ARC_BTN_CORE
#define ARC_BTN_CORE (ARC_BTN_DPAD | ARC_BTN_A | ARC_BTN_B) /* the six buttons every board has */
#endif
typedef struct ArcDevMode {
  uint8_t on;
  uint8_t fixed;            /* this firmware is always in the mode */
  uint16_t games, drivers;  /* what the mode brought to this console */
  uint64_t bytes;           /* and how much it takes, with saves */
} ArcDevMode;

typedef struct ArcSystemApi {
  ArcInterface hdr; /* ARC_IF_SYSTEM, ARC_SYSTEM_VERSION, sizeof(ArcSystemApi) */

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

  uint32_t (*games)(uint32_t *revision);              /* GAMES: how many; revision changes with the library */
  uint32_t (*games_load)(uint32_t first);             /* reads up to ARC_GAMES_PAGE of them; how many */
  int (*game)(uint32_t i, ArcGame *out);              /* i counts from 0 in the library; 0 = not loaded */
  int (*game_delete)(const char *id);
  int (*game_erase_saves)(const char *id);            /* the active player's */

  void (*players)(ArcPlayers *out);                   /* PLAYERS */
  int (*player_select)(uint32_t slot);
  int (*player_add)(const char *name);                /* and selects it */
  int (*player_rename)(const char *name);             /* the active one; 0 = taken, or Arclet ID names it */
  int (*player_can_erase)(void);                      /* 0 = the card with its saves is out */
  int (*player_erase)(void);                          /* the active one, with its data */
  uint32_t (*awards_load)(void);                      /* the active player's achievements: how many */
  int (*award)(uint32_t i, ArcAward *out);

  int (*id_request)(const ArcIdRequest *request);     /* ACCOUNT, SOCIAL, PLAYERS: 1 = asked */
  void (*id_answer)(ArcIdAnswer *out);
  int (*id_item)(uint32_t i, ArcIdItem *out);

  /* Like launch_after, with a word for another system app: launch_argument() there. */
  void (*launch_with)(const char *id, const char *argument);
  const char *(*launch_argument)(void);               /* "" = opened from the home screen */

  /* ---- since 0.1.47 */
  const void *ui; /* arc::ui::Api (system/ui_api.h): the firmware's arc::ui, shared by all apps */

  /* ---- since 0.1.54: drivers from the system catalog (the 3D driver); store_install
     installs one like a game. A game that draws in 3D brings its driver along. */
  int (*store_driver)(uint32_t i, ArcStoreGame *out); /* 0 = no such driver */

  /* Optional library metadata, on a loaded row. Does not change ArcGame layout. */
  uint32_t (*game_runtime)(uint32_t i);

  /* Optional storage policy. The getter returns a policy plus conflict flag,
     or -1 on denial. Store may read but only Settings may set. */
  int (*game_storage_policy)(void);
  int (*game_storage_set_policy)(uint32_t policy);
  /* The low byte is the Flash result, the next byte the SD result. A fresh
     install may queue one physical target; this never changes the default. */
  uint32_t (*store_game_targets)(const char *id);
  int (*store_install_to)(const char *id, uint32_t target);

  /* ---- since 0.2.23, RESET: developer mode. Turning it off erases the developer's games,
     drivers and their saves; 0 = failed. */
  int (*dev_mode)(ArcDevMode *out);
  int (*dev_mode_set)(int on);
} ArcSystemApi;

/* The system interface of a system app; NULL for a game or a host without it. */
static inline const ArcSystemApi *arc_system_api(const ArcSys *sys) {
  const ArcInterface *t = arc_query(sys->host, ARC_IF_SYSTEM, ARC_SYSTEM_VERSION);
  return t && t->id == ARC_IF_SYSTEM && t->size >= offsetof(ArcSystemApi, game_runtime) ? (const ArcSystemApi *)t : 0;
}

static inline uint32_t arc_game_runtime(const ArcSystemApi *api, uint32_t i) {
  return api && api->hdr.size >= offsetof(ArcSystemApi, game_runtime) + sizeof(api->game_runtime) && api->game_runtime
      ? api->game_runtime(i) : (uint32_t)ARC_GAME_RUNTIME_NATIVE;
}

static inline int arc_has_dev_mode(const ArcSystemApi *api) {
  return api && api->hdr.size >= offsetof(ArcSystemApi, dev_mode_set) + sizeof(api->dev_mode_set);
}

static inline int arc_has_game_storage(const ArcSystemApi *api) {
  return api && api->hdr.size >= offsetof(ArcSystemApi, store_install_to) + sizeof(api->store_install_to);
}

#ifdef __cplusplus
}
#endif

#endif /* ARCLET_SYSTEM_APP_H */
