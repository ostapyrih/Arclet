#pragma once
#include "hal/storage.h"
#include "storage_types.h"

namespace arclet::volumes {


inline hal::Fs &disk(bool sd) { return sd ? hal::fsCard() : hal::fsStorage(); }
bool prefersCard(Type type);
bool setDefault(Type type, bool sd);
// Existing files stay on their original volume on update or rewrite.
hal::Fs &target(Type type, const std::string &path);
bool copy(hal::Fs &src, const std::string &from, hal::Fs &dst, const std::string &to, uint32_t size);
bool move(bool fromCard, const std::string &path, uint32_t size);
bool remove(bool fromCard, const std::string &path);
}  // namespace arclet::volumes
