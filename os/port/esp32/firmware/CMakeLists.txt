# The whole firmware as one ESP-IDF component: kernel, launcher, drivers, boards, this
# port and the engine (os/launcher/sim is the desktop simulator's, not built here).
set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set(TRACK_SOURCE_FILES CONFIGURE_DEPENDS)
endif()
file(GLOB_RECURSE SRCS ${TRACK_SOURCE_FILES}
     "${ROOT}/os/kernel/*.cpp" "${ROOT}/os/launcher/*.cpp" "${ROOT}/os/drivers/*.cpp" "${ROOT}/os/boards/*.cpp"
     "${ROOT}/os/port/esp32/*.cpp" "${ROOT}/engine/*.cpp")
# arc::ui, once for all system apps (they link os/system/link instead).
file(GLOB SYSTEM_UI_SRCS ${TRACK_SOURCE_FILES} "${ROOT}/os/system/*.cpp")
list(APPEND SRCS ${SYSTEM_UI_SRCS})
list(FILTER SRCS EXCLUDE REGEX "/os/launcher/sim/")
# Only package decompression and the RGB332 display adapter are used by the OS.
list(APPEND SRCS "${ROOT}/apps/j2me/vm/inflate.cpp" "${ROOT}/apps/j2me/midp/natives.cpp")
idf_component_register(
  SRCS ${SRCS}
  INCLUDE_DIRS "${ROOT}" "${ROOT}/os" "${ROOT}/build/toolchain/sdk/engine/include" "${ROOT}/build/toolchain/sdk/sdk/include" "${ROOT}/build/generated"
  REQUIRES fatfs esp_driver_sdspi sdmmc esp_wifi esp_eth esp_netif esp_event esp_http_client esp-tls mbedtls nvs_flash app_update esp_partition
           spi_flash esp_timer esp_driver_gpio esp_driver_uart esp_driver_i2c esp_driver_spi esp_driver_ledc
           esp_driver_i2s esp_adc esp_lcd lwip esp_system heap freertos bt
  PRIV_REQUIRES http_parser)
if(CONFIG_SOC_DAC_SUPPORTED)
  idf_component_optional_requires(PRIVATE esp_driver_dac)
endif()
if(CONFIG_SOC_USB_SERIAL_JTAG_SUPPORTED)
  idf_component_optional_requires(PRIVATE esp_driver_usb_serial_jtag)
endif()
if(CONFIG_SOC_SDMMC_HOST_SUPPORTED)
  idf_component_optional_requires(PRIVATE esp_driver_sdmmc)
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17> -Wall)
# The Java machine: Java float semantics (no fused multiply-add), and found as vm/... too.
file(GLOB J2ME_SRCS "${ROOT}/apps/j2me/vm/*.cpp" "${ROOT}/apps/j2me/midp/*.cpp")
set_source_files_properties(${J2ME_SRCS} PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-O2")
target_include_directories(${COMPONENT_LIB} PRIVATE "${ROOT}/apps/j2me")
