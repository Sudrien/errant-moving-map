/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <vector>

namespace app {

struct ApplicationConfig {
    bool dark_mode = false;

    /* [map] -- read only; save_application_config() writes dark_mode and
     * keeps every other line as it was. */
    std::vector<std::string> maps;      /* maps=, repeatable: files or directories */
    std::string gnss_device;            /* gnss_device=; empty for none */
    int gnss_baud = 115200;             /* gnss_baud= */
    std::string gnss_power;             /* gnss_power=: the Cap's EXT5V switch; empty leaves it */
    int gnss_linger = 0;                /* gnss_linger=: seconds the Cap stays on after the map */
    bool auto_night = true;             /* auto_night=: the palette follows the sun */

    /* [download] -- read only, as [map]. Empty: map_fetch.h's defaults. */
    std::string download_dir = "~/maps";    /* dir=: where new maps go */
    std::string download_source;            /* source=: a Protomaps build's URL */
    std::string download_regions;           /* regions=: the maps page's regions/ URL */
};

bool load_application_config(const std::string& path,
                             ApplicationConfig& config,
                             std::string& error);
bool save_application_config(const std::string& path,
                             const ApplicationConfig& config,
                             std::string& error);

} // namespace app
