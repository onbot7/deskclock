# Desk Clock firmware — ESP-IDF 5.5.x, ESP32-WROOM-32
cmake_minimum_required(VERSION 3.16)

# Secrets / personal settings live in sdkconfig.secrets (git-ignored), merged
# after the tracked defaults. A build that passes -D SDKCONFIG_DEFAULTS (the QEMU
# build) keeps its own list.
if(NOT DEFINED SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.secrets")
        list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.secrets")
    endif()
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(deskclock)

# LVGL asserts abort (core dump + restart) instead of spinning forever.
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_compile_options(${lvgl_lib} PRIVATE -include ${CMAKE_CURRENT_LIST_DIR}/main/lv_assert_hook.h)
