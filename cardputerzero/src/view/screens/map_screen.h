/*
 * map_screen.h -- the moving map: the map controller's RGB565 window in
 * an lv_image, and a one-line status strip over its top edge.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "map_source.h"

#include <vector>

namespace screen {

class MapScreen : public BaseScreen {
public:
    MapScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets, view::MapSource& source);
    ~MapScreen() override;

private:
    void build_content(lv_obj_t* content) override;
    void refresh(bool force);
    void apply_status_colour();

    static void refresh_timer_cb(lv_timer_t* timer);
    static void fullscreen_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void fix_state_cb(lv_observer_t* observer, lv_subject_t* subject);

    view::MapSource& source_;
    std::vector<uint16_t> pixels_;
    lv_image_dsc_t dsc_{};
    lv_obj_t* image_{nullptr};
    lv_obj_t* status_{nullptr};
    lv_timer_t* timer_{nullptr};
    int w_{0}, h_{0};
};

} // namespace screen
