# Arclet OS firmware: an ESP-IDF project (PlatformIO runs it: `pio run -e <board>`).
# The sources are one component, os/port/esp32/firmware; settings are os/sdkconfig.arclet
# plus os/sdkconfig.<chip>.
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.arclet;${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.${IDF_TARGET}")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(arclet)
