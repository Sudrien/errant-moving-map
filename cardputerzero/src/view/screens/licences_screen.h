/*
 * licences_screen.h -- the licences page: app/licences.cpp's text, set
 * once into the view model, scrolled as the GPS page is (the same
 * info_scroll_subject: only one of the two is ever up).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

namespace screen {

class LicencesScreen : public BaseScreen {
public:
    LicencesScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

private:
    void build_content(lv_obj_t* content) override;
    static void scroll_cb(lv_observer_t* observer, lv_subject_t* subject);

    lv_obj_t* content_{nullptr};
};

} // namespace screen
