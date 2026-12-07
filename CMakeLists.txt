# SPDX-License-Identifier: GPL-2.0-only
cmake_minimum_required(VERSION 3.31)
project(qvnusbdvb LANGUAGES C CXX)

if(NOT APPLE)
    message(FATAL_ERROR "The compatibility layer is written for macOS; Linux has these drivers in its kernel.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(libusb REQUIRED IMPORTED_TARGET libusb-1.0>=1.0.30)

include(cmake/PinnedSources.cmake)
# Linux v7.3.8; the folder name is the one webcamd's global header includes.
qvn_pinned_source(media_tree https://github.com/gregkh/linux 5c986616994475d0e5f56f22dfddd2fadcd2c07b
    SPARSE drivers/media include)
qvn_pinned_source(webcamd https://github.com/hselasky/webcamd 5e085e420fe9599a8e77e549cd116a50c753f77b
    PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/webcamd-linux-7.3-darwin.patch")

set(upstream "${CMAKE_BINARY_DIR}/upstream")
set(media "${upstream}/media_tree/drivers/media")
set(webcamd "${upstream}/webcamd")

set(driver_sources
    ${media}/tuners/si2157.c
    ${media}/dvb-frontends/si2168.c
    ${media}/usb/em28xx/em28xx-cards.c
    ${media}/usb/em28xx/em28xx-core.c
    ${media}/usb/em28xx/em28xx-dvb.c
    ${media}/usb/em28xx/em28xx-i2c.c
    ${media}/dvb-core/dmxdev.c
    ${media}/dvb-core/dvb_demux.c
    ${media}/dvb-core/dvb_frontend.c
    ${media}/dvb-core/dvb_ringbuffer.c
    ${media}/dvb-core/dvbdev.c)

set(shim_sources)
foreach(part defs firmware func i2c i2c_mux idr mod_param radix section struct task thread timer xarray)
    list(APPEND shim_sources ${webcamd}/kernel/linux_${part}.c)
endforeach()
# The shim still defines class_create with its old arguments.
set_source_files_properties(${shim_sources} PROPERTIES COMPILE_DEFINITIONS QVN_SHIM_SOURCE)

# An object library, so that the module init entries of every driver reach the executable.
add_library(qvnkernel OBJECT ${driver_sources} ${shim_sources}
    src/kernel/host.c src/kernel/solohd_chips.c src/kernel/usb_core.c)
target_include_directories(qvnkernel
    PUBLIC include
    PRIVATE compat compat/darwin ${upstream} ${webcamd} ${webcamd}/dummy ${webcamd}/headers ${webcamd}/kernel
        ${media}/tuners ${media}/dvb-frontends ${media}/common ${media}/usb/em28xx
        ${upstream}/media_tree/include/media ${upstream}/media_tree/include ${upstream}/media_tree/include/uapi)
target_compile_definitions(qvnkernel PRIVATE _GNU_SOURCE LINUX __KERNEL__)
# Imported code is not linted, but what C accepts silently and breaks at run time stays an error.
target_compile_options(qvnkernel PRIVATE
    -Wno-everything -Werror=implicit-int -Werror=implicit-function-declaration -Werror=int-conversion
    -Werror=incompatible-function-pointer-types
    "SHELL:-include linux/qvn_prelude.h" "SHELL:-include webcamd_global.h" "SHELL:-include linux/qvn_compat.h")

add_library(qvnhost STATIC src/usb_bus.cpp)
target_include_directories(qvnhost PUBLIC src)
target_link_libraries(qvnhost PUBLIC PkgConfig::libusb)

add_executable(qvnusbdvb src/main.cpp)
target_link_libraries(qvnusbdvb PRIVATE qvnkernel qvnhost)
add_executable(qvnusbdvb_tests tests/probe_tests.cpp)
target_link_libraries(qvnusbdvb_tests PRIVATE qvnkernel qvnhost)
foreach(target qvnhost qvnusbdvb qvnusbdvb_tests)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endforeach()

include(CTest)
if(BUILD_TESTING)
    foreach(case claims_solohd ignores_strangers empty_bus silent_demodulator failing_demodulator
            unknown_demodulator demodulator_alone both_chips)
        add_test(NAME ${case} COMMAND qvnusbdvb_tests ${case})
        set_tests_properties(${case} PROPERTIES TIMEOUT 30)
    endforeach()
    add_test(NAME probe_usage COMMAND qvnusbdvb probe --log loud)
    set_tests_properties(probe_usage PROPERTIES WILL_FAIL TRUE TIMEOUT 30)
endif()
