# Lite's firmware: the ESP-IDF project for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (decision L-002).
# The stage and core come from ../stage and ../core (components/lite); the board's screen from Waveshare's board
# package (main/idf_component.yml).
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The firmware's version, which updates compare (docs/08-updates.md): a release is built with it given
# (LITE_VERSION=2026.12.14 idf.py build); any other build is "0", a development copy, which every published update is
# newer than.
if(DEFINED ENV{LITE_VERSION} AND NOT "$ENV{LITE_VERSION}" STREQUAL "")
  set(PROJECT_VER "$ENV{LITE_VERSION}")
else()
  set(PROJECT_VER "0")
endif()
project(lite)
