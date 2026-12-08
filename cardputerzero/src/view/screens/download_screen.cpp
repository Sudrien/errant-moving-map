/*
 * download_screen.cpp -- see download_screen.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "download_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "theme.h"
#include "tr.h"

#include <string>

namespace screen {
namespace {

/* src: Noto Sans CJK's lines (the device's font) are about 1.45 times
 * its size: 17 px at 12. In 110 px between the bars: a 25 px search line
 * (the theme's Button role pads it 3 px and borders it 1), three 17 px
 * rows, a 4 px bar, a 17 px status line. */
constexpr int kQueryH = 25;
constexpr int kRowH = 17;
constexpr int kBarH = 4;

} // namespace

DownloadScreen::DownloadScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void DownloadScreen::build_content(lv_obj_t* content) {
    auto* font = assets().load_standard_font(12, app::StandardFontWeight::Regular);
    auto* bold = assets().load_standard_font(12);
    const lv_font_t* f12 = font ? font : &lv_font_montserrat_12;

    query_ = lv_label_create(content);
    lv_obj_set_size(query_, LV_PCT(100), kQueryH);
    lv_obj_set_pos(query_, 0, 0);
    lv_label_set_long_mode(query_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(query_, bold ? bold : &lv_font_montserrat_12, 0);
    lv_label_bind_text(query_, view_model().dl_query_subject(), _("Find: %s_"));
    reactive::bind_theme(query_, view_model().dark_mode_subject(), reactive::ThemeRole::Button);

    for (size_t i = 0; i < rows_.size(); ++i) {
        auto* row = lv_label_create(content);
        lv_obj_set_size(row, LV_PCT(100), kRowH);
        lv_obj_set_pos(row, 0, kQueryH + 1 + static_cast<int>(i) * kRowH);
        lv_obj_set_style_pad_left(row, 6, 0);
        lv_label_set_long_mode(row, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(row, f12, 0);
        lv_label_set_text(row, "");
        rows_[i] = row;
    }

    const int bar_y = kQueryH + 1 + static_cast<int>(rows_.size()) * kRowH + 1;
    bar_ = lv_bar_create(content);
    lv_obj_set_size(bar_, view::kScreenWidth - 12, kBarH);
    lv_obj_set_pos(bar_, 6, bar_y);
    lv_bar_set_range(bar_, 0, 1000);

    status_ = lv_label_create(content);
    lv_obj_set_width(status_, LV_PCT(100));
    lv_obj_set_pos(status_, 0, bar_y + kBarH + 1);
    lv_obj_set_style_pad_hor(status_, 6, 0);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(status_, f12, 0);
    lv_label_bind_text(status_, view_model().dl_status_subject(), nullptr);
    reactive::bind_theme(status_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    reactive::observe_obj(content, view_model().dl_rows_subject(), rows_cb, this);
    reactive::observe_obj(content, view_model().dl_selected_subject(), rows_cb, this);
    reactive::observe_obj(content, view_model().dark_mode_subject(), rows_cb, this);
    reactive::observe_obj(bar_, view_model().dl_progress_subject(), progress_cb, this);
    update_rows();
    update_progress();
}

void DownloadScreen::update_rows() {
    const std::string text = lv_subject_get_string(view_model().dl_rows_subject());
    const int selected = lv_subject_get_int(view_model().dl_selected_subject());
    const auto colors = view::palette(view_model().is_dark_mode());
    size_t start = 0;
    for (size_t i = 0; i < rows_.size(); ++i) {
        std::string line;
        if (start <= text.size()) {
            const auto end = text.find('\n', start);
            line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            start = end == std::string::npos ? text.size() + 1 : end + 1;
        }
        lv_label_set_text(rows_[i], line.c_str());
        const bool lit = static_cast<int>(i) == selected;
        lv_obj_set_style_bg_color(rows_[i], colors.primary, 0);
        lv_obj_set_style_bg_opa(rows_[i], lit ? LV_OPA_20 : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(rows_[i], lit ? colors.primary : colors.text, 0);
    }
}

void DownloadScreen::update_progress() {
    const int p = lv_subject_get_int(view_model().dl_progress_subject());
    if (p < 0) {
        lv_obj_add_flag(bar_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(bar_, LV_OBJ_FLAG_HIDDEN);
    lv_bar_set_value(bar_, p, LV_ANIM_OFF);
}

void DownloadScreen::rows_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);
    if (auto* self = static_cast<DownloadScreen*>(lv_observer_get_user_data(observer))) self->update_rows();
}

void DownloadScreen::progress_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);
    if (auto* self = static_cast<DownloadScreen*>(lv_observer_get_user_data(observer))) self->update_progress();
}

} // namespace screen
