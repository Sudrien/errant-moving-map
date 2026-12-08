/*
 * map_downloader.h -- the download page's running part: what has been
 * typed, the matching countries and states from the maps page's region
 * list, a square around here, and the plan and the download, run on a
 * worker thread with src/map/map_fetch.h over libcurl. The view model is
 * fed from the LVGL thread on a timer; the keys come from the app's
 * ShortcutController while the page is up.
 *
 *   Browse     type to search; 5/6 (up/down) choose; 7 the square's
 *              size; 8 (Enter) plans the chosen row; ESC or 4 clears,
 *              then leaves
 *   Planning   the outline and the build's directories read; ESC cancels
 *   Ready      the file's name and size; 8 (Enter) downloads; ESC back
 *   Fetching   the tiles; ESC cancels, and nothing part-written is left
 *   Done/Error what happened; any key back to Browse
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "application_config.h"
#include "base_viewmodel.h"
#include "map_controller.h"
#include "map_fetch.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace app {

class MapDownloader {
public:
    MapDownloader(viewmodel::BaseViewModel& view_model, MapController& map, const ApplicationConfig& config);
    ~MapDownloader();

    MapDownloader(const MapDownloader&) = delete;
    MapDownloader& operator=(const MapDownloader&) = delete;

    /* A key while the download page is up. True if it was used; false
     * hands it on (ESC from an empty search leaves the page). */
    bool handle_key(uint32_t key);

private:
    enum class State { Browse, Planning, Ready, Fetching, Done, Error };

    void start_index();
    void choose();
    void start_download();
    void back_to_browse();
    void run(std::function<void()> work);
    void refresh();
    void publish();

    static void timer_cb(lv_timer_t* timer);
    static void page_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void key_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    MapController& map_;
    std::string out_dir_, source_, regions_url_, cache_dir_;

    /* LVGL thread only */
    std::string query_;
    int selected_{0};
    int top_{0};
    size_t size_ix_{1};
    std::vector<const errant::fetch::Region*> hits_;
    lv_timer_t* timer_{nullptr};
    lv_observer_t* page_observer_{nullptr};
    lv_observer_t* key_observer_{nullptr};
    bool index_started_{false};

    /* shared with the worker, under lock_ */
    std::mutex lock_;
    State state_{State::Browse};
    std::string status_;
    std::vector<std::string> info_;     /* rows shown instead of the list */
    int progress_{-1};
    bool index_ready_{false};
    errant::fetch::RegionIndex index_;
    errant::fetch::PlanInfo plan_;
    std::string saved_path_;
    double centre_lat_{0}, centre_lon_{0};
    bool landed_{false};                /* a finished file to open on the map */

    std::thread worker_;
    std::atomic<bool> cancel_{false};
    std::unique_ptr<errant::fetch::Fetch> fetch_;
};

} // namespace app
