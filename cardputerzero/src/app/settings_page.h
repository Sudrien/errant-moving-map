/*
 * settings_page.h -- the settings page's running part: what the map's
 * old 6 and 7 keys did, and what had only a config line, as rows.
 *
 *   theme         auto (the palette follows the sun) / day / night
 *   full screen   off / on            (this run only)
 *   labels        on / off            (L on the map as well)
 *   GPS linger    off / 1 / 5 / 15 min (the Cap kept on after the map)
 *   licences      8 opens them (app/licences.cpp); 4 comes back here
 *
 *   ESC                        back to the map
 *   up / down, ; / .           choose a row
 *   8 / Enter                  the row's next value
 *
 * Theme, labels and linger are written to the user's config at once
 * (save_config_values()), so they hold across restarts; full screen does
 * not, as the Tab5's overrides do not.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_viewmodel.h"
#include "map_controller.h"

#include <cstdint>
#include <string>

namespace app {

class SettingsPage {
public:
    SettingsPage(viewmodel::BaseViewModel& view_model, MapController& map, std::string config_path);
    ~SettingsPage();

    SettingsPage(const SettingsPage&) = delete;
    SettingsPage& operator=(const SettingsPage&) = delete;

    /* A key while the settings page is up. True if it was used; false
     * hands it on (ESC leaves the page). */
    bool handle_key(uint32_t key);

private:
    enum Row { kTheme = 0, kFullscreen, kLabels, kLinger, kLicences, kRowCount };

    void change();
    void save(const char* what);
    void publish();

    static void page_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void key_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void changed_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    MapController& map_;
    std::string config_path_;
    int selected_{0};
    std::string note_;
    lv_observer_t* page_observer_{nullptr};
    lv_observer_t* key_observer_{nullptr};
    lv_observer_t* dark_observer_{nullptr};
    lv_observer_t* labels_observer_{nullptr};
};

} // namespace app
