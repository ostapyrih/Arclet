#pragma once

#include <driver/spi_common.h>

namespace arclet::hal {

// Mount on an initialized SPI bus using a separate chip select.
bool mountSpiCard(spi_host_device_t bus, int cs);

}  // namespace arclet::hal
