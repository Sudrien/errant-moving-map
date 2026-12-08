/*
 * info_screen.h -- the receiver's detail: fix, satellites per
 * constellation, HDOP, altitude, the port, and the archives open.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

namespace screen {

class InfoScreen : public BaseScreen {
public:
    InfoScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

private:
    void build_content(lv_obj_t* content) override;
    static void scroll_cb(lv_observer_t* observer, lv_subject_t* subject);

    lv_obj_t* content_{nullptr};
};

} // namespace screen
