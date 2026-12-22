#
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT
# Packaging and install layout for CardputerZero Debian builds.

include(GNUInstallDirs)

set(APP_DISPLAY_NAME "ErrantMap" CACHE STRING "Human-readable application name used by launchers and package filename")
# The Debian package's name, and its file's: errant-map_<version>_arm64.deb.
# Not the CMake project's errant_map, which app-builder.json's package_name
# must match (the validator), since _ is not allowed in a Debian name.
set(APP_DEBIAN_PACKAGE_NAME "errant-map" CACHE STRING "Debian package name, and the package file's")
# Empty: Debian version <version>. A tag's suffix (v0.3.0-pre1) sets it,
# from the workflow, and makes 0.3.0~pre1, which apt puts before 0.3.0;
# 0.3.0-pre1 would be after it. The file's name has no ~: GitHub changes it.
set(APP_DEBIAN_REVISION "" CACHE STRING "Debian prerelease suffix (pre1); empty for none")
set(APP_DEBIAN_ARCHITECTURE "arm64" CACHE STRING "Debian package architecture")
# Deliberately a placeholder: the store rejects packages whose Maintainer is
# still a template/M5Stack identity, so set your own name and email here.
set(APP_MAINTAINER "Sudrien <_+github@sudrien.net>" CACHE STRING "Debian package maintainer")
set(APP_PACKAGE_DESCRIPTION "Offline moving map with the Cap LoRa-1262 GNSS receiver" CACHE STRING "Debian package summary")
# Off: the map is opened from APPLaunch, not run at boot -- as a service it
# would start on multi-user.target and hold the screen and the keyboard.
set(APP_INSTALL_SYSTEMD_SERVICE OFF CACHE BOOL "Install a systemd service file for embedded deployments")

set(APP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/package")
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/templates/app.desktop.in"
    "${APP_GENERATED_DIR}/${PROJECT_NAME}.desktop"
    @ONLY
)

if(APP_INSTALL_SYSTEMD_SERVICE)
    configure_file(
        "${CMAKE_CURRENT_LIST_DIR}/templates/app.service.in"
        "${APP_GENERATED_DIR}/${PROJECT_NAME}.service"
        @ONLY
    )
endif()

install(TARGETS ${PROJECT_NAME} errant_map_fetch
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# The device's defaults: the receiver on /dev/ttyS0, powered through
# ext_5v_out (config/errant-map.conf is the desktop's, with none).
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/config/device/errant-map.conf"
    DESTINATION "/etc"
)

# The gpio group may switch the Cap's power: systemd-tmpfiles at boot,
# postinst below now. Not a udev rule: the store allows none that runs a
# command, and udev cannot give a sysfs attribute a group otherwise.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/errant-map.tmpfiles.conf"
    DESTINATION "/usr/lib/tmpfiles.d"
    RENAME "errant-map.conf"
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/audio"
    PATTERN ".DS_Store" EXCLUDE
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/fonts"
    PATTERN ".DS_Store" EXCLUDE
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/images"
    PATTERN ".DS_Store" EXCLUDE
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/APPLaunch/share/images"
    FILES_MATCHING
    PATTERN "errant*.png"
)

install(FILES "${APP_GENERATED_DIR}/${PROJECT_NAME}.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/APPLaunch/applications"
)

if(APP_INSTALL_SYSTEMD_SERVICE)
    install(FILES "${APP_GENERATED_DIR}/${PROJECT_NAME}.service"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/systemd/system"
    )
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/LICENSE.txt"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    RENAME "third-party-assets-license.txt"
)
# The texts the licences page points to: the app's, the template's, and
# LVGL's (built in). fmt, zlib and libcurl are the system's, with their
# own packages' copyright files; fmt fetched instead is built in, so its
# text comes too.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    RENAME "LICENSE"
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    RENAME "template-LICENSE"
)
install(FILES "${LVGL_SOURCE_DIR}/LICENCE.txt"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    RENAME "lvgl-LICENCE.txt"
)
if(DEFINED fmt_SOURCE_DIR)
    file(GLOB _fmt_licence "${fmt_SOURCE_DIR}/LICENSE*")
    if(_fmt_licence)
        install(FILES ${_fmt_licence} DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "fmt-LICENSE")
    endif()
endif()

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_OUTPUT_FILE_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/dist")
set(CPACK_PACKAGE_NAME "${APP_DEBIAN_PACKAGE_NAME}")
set(CPACK_PACKAGE_VENDOR "${APP_MAINTAINER}")
set(CPACK_PACKAGE_CONTACT "${APP_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${APP_PACKAGE_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
if(APP_DEBIAN_REVISION)
    set(CPACK_PACKAGE_FILE_NAME "${APP_DEBIAN_PACKAGE_NAME}_${PROJECT_VERSION}_${APP_DEBIAN_REVISION}_${APP_DEBIAN_ARCHITECTURE}")
else()
    set(CPACK_PACKAGE_FILE_NAME "${APP_DEBIAN_PACKAGE_NAME}_${PROJECT_VERSION}_${APP_DEBIAN_ARCHITECTURE}")
endif()
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/LICENSE.txt")

set(CPACK_DEBIAN_PACKAGE_NAME "${APP_DEBIAN_PACKAGE_NAME}")
set(CPACK_DEBIAN_PACKAGE_VERSION "${PROJECT_VERSION}")
if(APP_DEBIAN_REVISION)
    string(APPEND CPACK_DEBIAN_PACKAGE_VERSION "~${APP_DEBIAN_REVISION}")
endif()
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${APP_DEBIAN_ARCHITECTURE}")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${APP_MAINTAINER}")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(APP_DEBIAN_DEPENDS "libc6, libstdc++6, libgcc-s1, libfreetype6, libpng16-16, libjpeg62-turbo, zlib1g, libcurl4t64 | libcurl4")
if(FMT_INCLUDE_DIR AND FMT_LIBRARY)
    string(APPEND APP_DEBIAN_DEPENDS ", libfmt10")
endif()
# Chinese and Japanese: Noto Sans CJK, and AlibabaPuHuiTi, which no Debian
# package has: the launcher's, applaunch, does.
string(APPEND APP_DEBIAN_DEPENDS ", fonts-noto-cjk, applaunch")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "${APP_DEBIAN_DEPENDS}")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)

configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/templates/conffiles.in"
    "${APP_GENERATED_DIR}/conffiles"
    @ONLY
)
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/packaging/postinst"
    DESTINATION "${APP_GENERATED_DIR}"
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
)
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "${APP_GENERATED_DIR}/conffiles;${APP_GENERATED_DIR}/postinst")

include(CPack)
