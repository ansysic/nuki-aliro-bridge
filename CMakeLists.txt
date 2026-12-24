cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.2.0")
if(NOT DEFINED SDKCONFIG_DEFAULTS) # tools/release.py uses its own
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    # Personal settings, ignored by git
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local")
        list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local")
    endif()
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(nuki-aliro-bridge)

idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17;-DCHIP_HAVE_CONFIG_H;-Wno-overloaded-virtual" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-format-nonliteral;-Wno-format-security" APPEND)
