/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "navbar.h"

#include "asset_manager.h"
#include "bindings.h"
#include "linux_input.h"
#include "theme.h"
#include "tr.h"
#include "ui_const.h"

namespace view::widgets {
namespace {

struct IconSpec {
    const char* text;
    lv_event_cb_t click_cb;
};

/* Each button over its key, 4 to 8. src: the template's offsets for its
 * 32 px icons put their centres at 54, 109, 162, 213 and 266 px; these
 * put a 58 px word's centre in the same places, the row being spaced
 * between 8 px margins. */
constexpr int32_t kNavButtonW = 58;
/* Key 4's is wider, for "ESC" and a word; the flex row's gaps shrink by a
 * quarter of that each, and these keep every centre where it was. */
constexpr int32_t kEscButtonW = 80;
constexpr std::array<int32_t, 5> kNavButtonXOffsets = {6, -6, -9, -15, -17};

} // namespace

NavBar::NavBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

NavBar::~NavBar() {
    for (size_t i = 0; i < icon_buttons_.size(); ++i) {
        if (icon_buttons_[i]) {
            platform::unregister_nav_button(i, icon_buttons_[i]->root());
        }
    }

    if (page_observer_) {
        lv_observer_remove(page_observer_);
        page_observer_ = nullptr;
    }
    if (theme_observer_) {
        lv_observer_remove(theme_observer_);
        theme_observer_ = nullptr;
    }
}

void NavBar::build() {
    if (core_obj_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, LV_PCT(100), kNavBarHeight);
    lv_obj_align(core_obj_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(core_obj_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(core_obj_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(core_obj_, 8, 0);
    lv_obj_set_style_pad_right(core_obj_, 8, 0);
    reactive::bind_theme(core_obj_, view_model_.dark_mode_subject(), reactive::ThemeRole::Bar);

    create_icon_buttons();
    page_observer_ = reactive::observe_obj(core_obj_, view_model_.current_page_subject(), update_icons_cb, this);
    theme_observer_ = reactive::observe_obj(core_obj_, view_model_.dark_mode_subject(), update_icons_cb, this);
    update_icon_buttons();
}

void NavBar::create_icon_buttons() {
    const auto light_color = view::palette(false).text;
    const auto dark_color = view::palette(true).text;
    /* Short words, in the screen's language, not icons. */
    icon_font_ = assets_.load_standard_font(12, app::StandardFontWeight::Regular);

    for (size_t i = 0; i < icon_buttons_.size(); ++i) {
        icon_buttons_[i] = std::make_unique<IconButton>(core_obj_,
                                                        view_model_,
                                                        i == 0 ? kEscButtonW : kNavButtonW,
                                                        24,
                                                        "",
                                                        icon_font_ ? icon_font_ : &lv_font_montserrat_12,
                                                        light_color,
                                                        dark_color,
                                                        nullptr,
                                                        &view_model_,
                                                        true);
        icon_buttons_[i]->build();
        icon_buttons_[i]->fit_label();
        lv_obj_set_style_translate_x(icon_buttons_[i]->root(), kNavButtonXOffsets[i], 0);
        platform::register_nav_button(i, icon_buttons_[i]->root());
    }
}

/* Every page: a word over each of keys 4 to 8, in the screen's
 * language. Only ESC is named, in the key colour, on the key 4 slot that
 * does what ESC does; everything else is its number key. */
void NavBar::update_icon_buttons() {
    const auto page = view_model_.current_page();
    const bool is_dark_mode = view_model_.is_dark_mode();
    const auto colors = view::palette(is_dark_mode);
    /* 6 names what it switches to, as the sun and moon icons did. */
    const char* theme_word = is_dark_mode ? _("day") : _("night");
    const std::array<IconSpec, 5> map_keys = {{
        {_("exit"), request_quit_cb},
        {_("recentre"), recentre_cb},
        {theme_word, toggle_theme_cb},
        {_("full screen"), toggle_fullscreen_cb},
        {_("receiver"), toggle_page_cb},
    }};
    const std::array<IconSpec, 5> info_keys = {{
        {_("map"), show_map_cb},
        {_("up"), scroll_up_cb},
        {_("down"), scroll_down_cb},
        {"", nullptr},
        {_("get maps"), show_download_cb},
    }};
    const std::array<IconSpec, 5> download_keys = {{
        {_("back"), download_back_cb},
        {_("up"), download_up_cb},
        {_("down"), download_down_cb},
        {_("size"), download_size_cb},
        {_("go"), download_go_cb},
    }};
    const auto& keys = page == model::AppPage::Info       ? info_keys
                       : page == model::AppPage::Download ? download_keys
                                                          : map_keys;

    platform::set_nav_shortcut_mode(false);
    char esc[96];
    lv_snprintf(esc, sizeof(esc), "#%06x ESC# %s", static_cast<unsigned>(lv_color_to_u32(colors.primary) & 0xffffff),
                keys[0].text);

    static const lv_event_cb_t kAll[] = {toggle_theme_cb,   toggle_page_cb,   recentre_cb,       toggle_fullscreen_cb,
                                         request_quit_cb,   show_map_cb,      scroll_up_cb,      scroll_down_cb,
                                         show_download_cb,  download_back_cb, download_up_cb,    download_down_cb,
                                         download_size_cb,  download_go_cb};
    for (size_t i = 0; i < icon_buttons_.size(); ++i) {
        auto& button = icon_buttons_[i];
        if (!button || !button->root()) {
            continue;
        }
        button->set_text(i == 0 ? esc : keys[i].text);
        for (auto cb : kAll) {
            lv_obj_remove_event_cb(button->root(), cb);
        }
        if (keys[i].click_cb) {
            lv_obj_remove_flag(button->root(), LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(button->root(), keys[i].click_cb, LV_EVENT_CLICKED, &view_model_);
            button->set_enabled(true);
        } else {
            lv_obj_add_flag(button->root(), LV_OBJ_FLAG_HIDDEN);
            button->set_enabled(false);
        }
    }
}

void NavBar::toggle_theme_cb(lv_event_t* event) {
    auto* view_model = static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
    if (view_model) {
        view_model->toggle_dark_mode();
    }
}

void NavBar::toggle_page_cb(lv_event_t* event) {
    auto* view_model = static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
    if (view_model) {
        view_model->toggle_page();
    }
}

void NavBar::recentre_cb(lv_event_t* event) {
    auto* view_model = static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
    if (view_model) {
        view_model->recentre();
    }
}

void NavBar::toggle_fullscreen_cb(lv_event_t* event) {
    auto* view_model = static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
    if (view_model) {
        view_model->toggle_fullscreen();
    }
}

void NavBar::request_quit_cb(lv_event_t* event) {
    auto* view_model = static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
    if (view_model) {
        view_model->request_quit();
    }
}

namespace {
viewmodel::BaseViewModel* vm_of(lv_event_t* event) {
    return static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event));
}
} // namespace

void NavBar::show_map_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->show_map_page();
}

void NavBar::show_download_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->show_download_page();
}

void NavBar::scroll_up_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->scroll_info(-1);
}

void NavBar::scroll_down_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->scroll_info(1);
}

void NavBar::download_back_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Back);
}

void NavBar::download_up_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Up);
}

void NavBar::download_down_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Down);
}

void NavBar::download_size_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Size);
}

void NavBar::download_go_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Go);
}

void NavBar::update_icons_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);

    auto* nav_bar = static_cast<NavBar*>(lv_observer_get_user_data(observer));
    if (nav_bar) {
        nav_bar->update_icon_buttons();
    }
}

} // namespace view::widgets
