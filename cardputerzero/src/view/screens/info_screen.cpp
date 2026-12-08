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
    /* 11 px: seven lines and the constellations in 110 px, mostly; up
     * and down scroll the rest (a long line wraps in some languages). */
    auto* font = assets().load_standard_font(11, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_pad_bottom(label, 4, 0);
    lv_obj_add_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_AUTO);
    content_ = content;
    lv_label_bind_text(label, view_model().info_subject(), nullptr);
    reactive::bind_theme(label, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
    reactive::observe_obj(content, view_model().info_scroll_subject(), scroll_cb, this);
}

void InfoScreen::scroll_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<InfoScreen*>(lv_observer_get_user_data(observer));
    const int step = lv_subject_get_int(subject);
    if (!self || !self->content_ || step == 0) {
        return;
    }
    /* src: chosen, about two lines a press. */
    lv_obj_scroll_by_bounded(self->content_, 0, step > 0 ? -32 : 32, LV_ANIM_ON);
}

} // namespace screen
