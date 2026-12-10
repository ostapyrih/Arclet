// Launcher UI strings, English and Ukrainian (spec 6.4). English is the default.
#pragma once

namespace arclet::launcher {

enum Str {
  S_CONTINUE, S_LIBRARY, S_SETTINGS, S_ABOUT,
  S_PLAY, S_DELETE_SAVES, S_DELETE_GAME, S_BACK,
  S_LANGUAGE, S_VOLUME, S_BRIGHTNESS, S_THEME, S_RESET,
  S_YES, S_NO, S_OK,
  S_CONFIRM_DELETE_GAME, S_CONFIRM_DELETE_SAVES, S_CONFIRM_RESET,
  S_NO_GAMES, S_CRASHED, S_NEEDS, S_BUILTIN, S_INSTALLED, S_SAVES, S_NO_SAVES, S_SIZE,
  S_VERSION, S_BOARD, S_CHIP, S_STORAGE, S_GAMES_SPACE, S_MEMORY, S_LICENSE,
  S_CHOOSE_LANGUAGE, S_DONE, S_BY,
  S_CONNECT_GAMEPAD, S_LOAD_FAILED,
  S_COUNT
};

const char *tr(int lang, Str s);

}  // namespace arclet::launcher
