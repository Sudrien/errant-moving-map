/*
 * exit_card.cpp -- see exit_card.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "exit_card.h"

#include "asset_manager.h"

#include <utility>

namespace view::widgets {
namespace {

// src: the launcher's render_exit_hint(), by way of Defeatist's shell.cpp:
// the delay, the card's size and its colours.
constexpr uint32_t kHintMs = 500;
constexpr uint32_t kTickMs = 50;
constexpr int32_t kCardWidth = 252;
constexpr int32_t kCardHeight = 54;
constexpr int32_t kWordsWidth = 224;
constexpr uint32_t kCardColor = 0x18181C;
constexpr uint32_t kBorderColor = 0x3C3C40;

} // namespace

ExitCard::ExitCard(lv_obj_t* parent, app::AssetManager& assets, std::function<std::string()> words)
    : BaseWidgets(parent), assets_(assets), words_(std::move(words)) {
}

ExitCard::~ExitCard() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
}

void ExitCard::build() {
    if (core_obj_ || !parent_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_80, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    auto* card = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, kCardWidth, kCardHeight);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, lv_color_hex(kCardColor), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(kBorderColor), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_radius(card, 10, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    label_ = lv_label_create(card);
    const lv_font_t* font = assets_.load_standard_font(14, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(label_, font ? font : &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(label_, lv_color_white(), 0);
    lv_obj_set_style_text_align(label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(label_, kWordsWidth);
    lv_label_set_text(label_, "");
    lv_obj_center(label_);

    timer_ = lv_timer_create(
        [](lv_timer_t* timer) { static_cast<ExitCard*>(lv_timer_get_user_data(timer))->tick(); },
        kTickMs,
        this);
    hide();
}

bool ExitCard::press(uint32_t key) {
    const bool told = visible();
    if (told) {
        hide();
    }
    down_ = key == LV_KEY_ESC;
    if (down_) {
        closed_ = told;
        down_at_ = lv_tick_get();
    }
    return down_ || told;
}

bool ExitCard::release() {
    if (!down_) {
        return false;
    }
    down_ = false;
    if (visible()) {
        hide();
        return false;
    }
    return !closed_;
}

void ExitCard::tell() {
    show();
}

bool ExitCard::visible() const {
    return core_obj_ && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void ExitCard::show() {
    if (!core_obj_) {
        return;
    }
    const auto words = words_();
    if (words != shown_) {
        shown_ = words;
        lv_label_set_text(label_, shown_.c_str());
    }
    if (!visible()) {
        lv_obj_move_foreground(core_obj_); // over help and toasts
        lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ExitCard::hide() {
    if (core_obj_) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ExitCard::tick() {
    if (visible() || (down_ && lv_tick_elaps(down_at_) >= kHintMs)) {
        show();
    }
}

} // namespace view::widgets
