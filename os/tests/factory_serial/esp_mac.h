#pragma once
#include <stdint.h>

// Test stand-in for the ESP-IDF eFuse API.
constexpr int ESP_OK = 0;
int esp_efuse_mac_get_default(uint8_t *mac);
