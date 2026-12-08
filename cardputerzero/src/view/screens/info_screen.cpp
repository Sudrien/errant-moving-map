/*
 * info_screen.cpp -- see info_screen.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "info_screen.h"

#include "asset_manager.h"
#include "bindings.h"

namespace screen {

InfoScreen::InfoScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void InfoScreen::build_content(lv_obj_t* content) {
    auto* label = lv_label_create(content);
    lv_obj_set_width(label, LV_PCT(100));
    lv_obj_set_style_pad_hor(label, 8, 0);
    lv_obj_set_style_pad_top(label, 4, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    auto* font = assets().load_standard_font(12, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_12, 0);
    lv_label_bind_text(label, view_model().info_subject(), nullptr);
    reactive::bind_theme(label, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
}

} // namespace screen
