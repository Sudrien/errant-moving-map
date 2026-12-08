/*
 * map_screen.cpp -- see map_screen.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "map_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "theme.h"

#include "src/misc/cache/instance/lv_image_cache.h"

namespace screen {
namespace {

/* src: chosen. The map is recomposed when the controller says it has
 * changed, checked this often -- tiles land, the fix moves once a second
 * at most (the AT6668's default rate). */
constexpr uint32_t kRefreshMs = 50;

/* The status strip: one 12 px line over the map's top edge. */
constexpr int kStatusH = 14;

} // namespace

MapScreen::MapScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets, view::MapSource& source)
    : BaseScreen(view_model, assets), source_(source) {
    /* Room for the full-screen window; the image shows the top-left w x h
     * of it at its current size. */
    pixels_.assign(static_cast<size_t>(view::kScreenWidth) * view::kScreenHeight, 0);
    init();
}

MapScreen::~MapScreen() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    lv_image_cache_drop(&dsc_);
}

void MapScreen::build_content(lv_obj_t* content) {
    image_ = lv_image_create(content);
    lv_obj_set_pos(image_, 0, 0);

    status_ = lv_label_create(content);
    lv_obj_set_size(status_, LV_PCT(100), kStatusH);
    lv_obj_align(status_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_bg_color(status_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(status_, LV_OPA_70, 0);
    lv_obj_set_style_pad_left(status_, 3, 0);
    auto* font = assets().load_standard_font(12, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(status_, font ? font : &lv_font_montserrat_12, 0);
    lv_label_bind_text(status_, view_model().status_subject(), nullptr);

    reactive::observe_obj(status_, view_model().fix_state_subject(), fix_state_cb, this);
    reactive::observe_obj(image_, view_model().fullscreen_subject(), fullscreen_cb, this);
    timer_ = lv_timer_create(refresh_timer_cb, kRefreshMs, this);
    refresh(true);
}

void MapScreen::refresh(bool force) {
    const int w = view::kScreenWidth;
    const int h = view_model().fullscreen() ? view::kScreenHeight
                                            : view::kScreenHeight - view::kTitleBarHeight - view::kNavBarHeight;
    if (!force && w == w_ && h == h_ && !source_.take_dirty()) {
        return;
    }
    w_ = w;
    h_ = h;
    source_.compose(pixels_.data(), w, h, kStatusH);

    lv_image_cache_drop(&dsc_);
    dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    dsc_.header.w = static_cast<uint32_t>(w);
    dsc_.header.h = static_cast<uint32_t>(h);
    dsc_.header.stride = static_cast<uint32_t>(w * 2);
    dsc_.data_size = static_cast<uint32_t>(w * h * 2);
    dsc_.data = reinterpret_cast<const uint8_t*>(pixels_.data());
    lv_image_set_src(image_, &dsc_);
    lv_obj_invalidate(image_);
}

void MapScreen::apply_status_colour() {
    const auto colors = view::palette(true);
    lv_color_t c = lv_color_white();
    switch (static_cast<viewmodel::FixState>(lv_subject_get_int(view_model().fix_state_subject()))) {
        case viewmodel::FixState::NoData:
        case viewmodel::FixState::Waiting:
            c = colors.warning;
            break;
        default:
            break;
    }
    lv_obj_set_style_text_color(status_, c, 0);
}

void MapScreen::refresh_timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<MapScreen*>(lv_timer_get_user_data(timer));
    if (self) {
        self->refresh(false);
    }
}

void MapScreen::fullscreen_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<MapScreen*>(lv_observer_get_user_data(observer));
    if (self) {
        self->set_chrome_visible(lv_subject_get_int(subject) == 0);
        self->refresh(true);
    }
}

void MapScreen::fix_state_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);
    auto* self = static_cast<MapScreen*>(lv_observer_get_user_data(observer));
    if (self) {
        self->apply_status_colour();
    }
}

} // namespace screen
