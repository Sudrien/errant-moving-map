/*
 * download_screen.h -- maps downloaded on the device: a search line, the
 * rows under it (a square around here, then the countries and states
 * that match, or what a plan or a download says), a progress bar and a
 * status line. app/map_downloader.cpp runs it; this only shows the view
 * model's dl_* subjects.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <array>

namespace screen {

class DownloadScreen : public BaseScreen {
public:
    DownloadScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

private:
    void build_content(lv_obj_t* content) override;
    void update_rows();
    void update_progress();

    static void rows_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void progress_cb(lv_observer_t* observer, lv_subject_t* subject);

    lv_obj_t* query_{nullptr};
    std::array<lv_obj_t*, 3> rows_{};    /* app/map_downloader.cpp kRows */
    lv_obj_t* bar_{nullptr};
    lv_obj_t* status_{nullptr};
};

} // namespace screen
