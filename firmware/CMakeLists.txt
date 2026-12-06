# Lite's firmware: the ESP-IDF project for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (decision L-002).
# The stage and core come from ../stage and ../core (components/lite); the board's screen from Waveshare's board
# package (main/idf_component.yml).
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lite)
