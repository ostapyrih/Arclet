// System network service (spec 7.3, 8.1): Wi-Fi with the saved network, network
// search, SNTP, and system updates from GitHub Releases. Runs as one task on
// the system core; the launcher reads status() every frame and posts requests.
// Games never see it: the radio is off while a game runs (spec 4.5).
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::network {

enum class Wifi : uint8_t { Off, Connecting, Connected, Failed };

struct Network {
  std::string ssid;
  int rssi;
  bool open;
};
enum class Update : uint8_t { Idle, Checking, UpToDate, Available, Downloading, Restarting, Failed };

struct Status {
  Wifi wifi = Wifi::Off;
  std::string ssid, ip;
  bool saved = false;  // a network is remembered
  bool scanning = false;
  std::vector<Network> networks;  // the last search, strongest first
  Update update = Update::Idle;
  std::string version, changes_en, changes_uk, error;  // the release found / what went wrong
  int progress = 0;                                    // download, 0..100
};

void begin();  // starts the task; joins the saved network
Status status();

void scan();                                               // search for networks in range
void join(const std::string &ssid, const std::string &pass);  // remember it and connect
void forget();                                             // forget the saved network
void pause();         // radio off (a game is about to run)
void resume();        // back in the launcher

void checkUpdate();
void installUpdate();  // after a check found one; reboots when done

// Boot, after the kernel's self-check (display, buttons, files, a game loads):
// a fresh update that passed is kept, one that failed goes back to the previous
// version (this reboots). Tells the kernel what to say to the player.
enum class Boot : uint8_t { Normal, Updated, RolledBack };
Boot afterBoot(bool healthy);

const char *version();  // this firmware, "0.1.0"
std::string updateUrl();
void setUpdateUrl(const std::string &url);  // dev console; "" = the default

}  // namespace arclet::network
