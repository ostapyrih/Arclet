# Arclet OS firmware: an ESP-IDF project (PlatformIO runs it: `pio run -e <board>`).
# The sources are one component, os/port/esp32/firmware; settings are os/sdkconfig.arclet
# plus os/sdkconfig.<chip>, plus os/sdkconfig.<env> when a board needs its own (the env
# name comes from os/port/esp32/pio_sdkconfig.py).
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.arclet;${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.${IDF_TARGET}")
if(DEFINED ENV{ARCLET_PIOENV} AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.$ENV{ARCLET_PIOENV}")
  list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.$ENV{ARCLET_PIOENV}")
endif()
# A virtual console always tells Studio what each task takes.
if(NOT "$ENV{ARCLET_RELEASE}" STREQUAL "1" OR "$ENV{ARCLET_PIOENV}" MATCHES "^studio-")
  list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.profiler")
endif()
if("$ENV{ARCLET_PIOENV}" MATCHES "^studio-")
  list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/os/sdkconfig.studio")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(arclet)
