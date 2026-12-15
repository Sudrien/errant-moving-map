/*
 * licences.cpp -- see licences.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "licences.h"

#include "tr.h"

#include <curl/curl.h>
#include <fmt/core.h>
#include <zlib.h>

#include "lvgl.h"

#ifndef ERRANT_MAP_VERSION
#define ERRANT_MAP_VERSION "?"
#endif
#ifndef ERRANT_DOC_DIR
#define ERRANT_DOC_DIR "/usr/share/doc/errant-map"
#endif

namespace app {

const char* osm_attribution() {
    return "\xC2\xA9 OpenStreetMap contributors, ODbL";
}

std::string licences_text() {
    const auto* curl = curl_version_info(CURLVERSION_NOW);
    std::string t;
    const auto line = [&t](const std::string& s) {
        t += s;
        t += '\n';
    };
    line(_("Map data"));
    line(std::string("  ") + osm_attribution() + " 1.0");
    line("  openstreetmap.org/copyright");
    line(_("  tiles: Protomaps basemap, from OpenStreetMap"));
    line(_("  region outlines: Natural Earth, public domain"));
    line(_("Software"));
    line("  Errant Moving Map " ERRANT_MAP_VERSION ", MIT");
    line("  CardputerZero/template (M5Stack), MIT");
    line("  CardputerZero/launcher (M5Stack), title line art, MIT");
    line(tr::format("  LVGL %d.%d.%d, MIT", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH));
    line(tr::format("  {fmt} %d.%d.%d, MIT", FMT_VERSION / 10000, FMT_VERSION / 100 % 100, FMT_VERSION % 100));
    line(tr::format("  zlib %s, zlib", zlibVersion()));
    line(tr::format("  libcurl %s, curl", curl && curl->version ? curl->version : "?"));
    line(_("Fonts and icons"));
    line("  Phosphor icons, MIT");
    line("  Kenney input prompts, CC0 1.0");
    line(_("  Noto Sans CJK (the system's), OFL 1.1"));
    line(tr::format(_("The full texts: %s"), ERRANT_DOC_DIR));
    return t;
}

} // namespace app
