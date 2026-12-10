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

    /* [map] -- the settings page writes auto_night, labels and
     * gnss_linger back to the user's copy (save_config_values()); the
     * rest only from the file. */
    std::vector<std::string> maps;      /* maps=, repeatable: files or directories */
    std::string gnss_device;            /* gnss_device=; empty for none */
    int gnss_baud = 115200;             /* gnss_baud= */
    std::string gnss_power;             /* gnss_power=: the Cap's EXT5V switch; empty leaves it */
    int gnss_linger = 0;                /* gnss_linger=: seconds the Cap stays on after the map */
    bool auto_night = true;             /* auto_night=: the palette follows the sun */
    bool labels = true;                 /* labels=: place names on the map */

    /* [download] -- read only, as [map]. Empty: map_fetch.h's defaults. */
    std::string download_dir = "~/maps";    /* dir=: where new maps go */
    std::string download_source;            /* source=: a Protomaps build's URL */
    std::string download_regions;           /* regions=: the maps page's regions/ URL */
};

bool load_application_config(const std::string& path,
                             ApplicationConfig& config,
                             std::string& error);
/* One key's new value, for save_config_values(). */
struct ConfigValue {
    std::string section;    /* lowercase, without brackets: "map" */
    std::string key;
    std::string value;
};

/* The values written into the file at `path` (made if missing), every
 * other line kept: what the settings page changes, in the user's copy. */
bool save_config_values(const std::string& path,
                        const std::vector<ConfigValue>& values,
                        std::string& error);

bool save_application_config(const std::string& path,
                             const ApplicationConfig& config,
                             std::string& error);

} // namespace app
