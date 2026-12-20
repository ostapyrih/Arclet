// J2ME games are installed on the games volume and restored into the spare system
// slot as needed for memory-mapped execution through the normal game runner.
#pragma once
#include "kernel/library.h"
#include "kernel/import_registry.h"
#include "hal/storage.h"

namespace arclet::j2me_host {

void scan(std::vector<library::Game> &out);
void adoptLegacy();  // make a previous USB installation durable where there is room
uint32_t spareOccupied();  // protected prefix of the inactive OTA slot, with its lease held
bool installUsb();  // receive a prepared package over the developer serial console
imported::InstallResult installPackage(uint32_t size, hal::Fs::Source source, void *ctx,
                                       const imported::InstallOptions &opts);
// A managed import's optional RGB332 art, tied to the installed package.
std::vector<uint8_t> icon(const library::Game &g);
void removeIcon(hal::Fs &fs, const std::string &package);
void moveIcon(const std::string &package, bool fromCard);
int run(const library::Game &g);  // exit code, -1 = stopped or could not start

}  // namespace arclet::j2me_host
