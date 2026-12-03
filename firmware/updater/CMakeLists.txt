# Updater: a small app in the `factory` slot that receives the clock firmware
# over Wi-Fi (POST /ota) into `ota_0`, with a progress bar on the LCD. The
# ESP32 can't enter its serial download mode from software, and two full
# clock-size slots don't fit 4 MB beside art and wallpapers.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(updater)
