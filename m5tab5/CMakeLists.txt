cmake_minimum_required(VERSION 3.16)
# u-errant-0010: CMake 4.5's policy CMP0225 (ExternalProject passes
# CMAKE_INSTALL_PREFIX=<INSTALL_DIR>), NEW, for ESP-IDF's own
# ExternalProject calls -- the bootloader's -- which otherwise warn at every
# configure. Set before project.cmake: its functions keep the policies of
# its cmake_minimum_required(), which takes the default from here. Older
# CMake ignores it; nothing is installed either way.
set(CMAKE_POLICY_DEFAULT_CMP0225 NEW)

# exFAT (0018) is feckless-libs' fatfs component since 0041, named in
# main/idf_component.yml: it patches this IDF's FatFs at configure time.
# CONFIG_FECKLESS_FATFS_EXFAT=n builds FAT32 only.

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
# u-errant-0023: the box's "window of N ms or more without a host call"
# warning (feckless_umode umode_idf.c) at 250 ms rather than 30. The map
# draws for 70-200 ms between host calls in its ordinary loop, so at 30 it
# was a line a second for ever; at 250 only a real stall is said. Lower it
# again (or remove this) to look for long windows.
idf_build_set_property(COMPILE_DEFINITIONS "FECKLESS_UMODE_LONG_WINDOW_US=250000" APPEND)
project(errant_moving_map_for_m5tab5)

# 0043: the map itself is an ELF built against the feckless ABI, by elf/;
# this build is main/standalone.c, which brings storage up, embeds that
# ELF and loads it. libversions.h is elf/'s, with the code that includes
# it. On its own:
#   idf.py -C elf -B build-elf build
