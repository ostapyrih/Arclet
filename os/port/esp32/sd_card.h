#pragma once

#include <driver/spi_common.h>

namespace arclet::hal {

// Attach on an initialized SPI bus, even if the card has no FAT volume yet.
bool attachSpiCard(spi_host_device_t bus, int cs);

}  // namespace arclet::hal
