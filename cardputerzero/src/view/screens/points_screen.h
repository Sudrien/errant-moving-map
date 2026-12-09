/*
 * points_screen.h -- the saved points: five rows, the chosen one lit,
 * and a status line under them -- the way to the target, the count, or
 * what the last key did. app/points_page.cpp runs it; this only shows
 * the view model's pt_* subjects.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <array>

namespace screen {

class PointsScreen : public BaseScreen {
public:
    PointsScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

private:
    void build_content(lv_obj_t* content) override;
    void update_rows();

    static void rows_cb(lv_observer_t* observer, lv_subject_t* subject);

    std::array<lv_obj_t*, 5> rows_{};    /* app/points_page.cpp kRows */
    lv_obj_t* status_{nullptr};
};

} // namespace screen
