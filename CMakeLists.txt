# Lite's stage and core, built and tested on a computer (the firmware builds the same sources with ESP-IDF).
cmake_minimum_required(VERSION 3.16)
project(lite C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_subdirectory(third_party/babytalk)
add_subdirectory(third_party/miniz)
add_subdirectory(third_party/qrcodegen)
add_subdirectory(third_party/stb_truetype)
add_subdirectory(third_party/svox_pico)
add_subdirectory(third_party/tweetnacl)
add_subdirectory(stage)
add_subdirectory(core)
add_subdirectory(host)

enable_testing()
add_subdirectory(tests)
