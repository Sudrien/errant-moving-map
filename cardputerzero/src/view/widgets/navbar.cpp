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
    bool enabled = true;    /* shown dimmed when false: a state, not a key */
};

/* Each word centred over its key, 4 to 8: the keys' centres in screen
 * pixels (the template's, for its icons), placed absolutely, not by the
 * flex row, so a word's width cannot move it. */
constexpr int32_t kNavButtonW = 54;
constexpr std::array<int32_t, 5> kNavKeyCentreX = {54, 109, 162, 213, 266};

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
    if (pan_observer_) {
        lv_observer_remove(pan_observer_);
        pan_observer_ = nullptr;
    }
    if (editing_observer_) {
        lv_observer_remove(editing_observer_);
        editing_observer_ = nullptr;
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
    lv_obj_set_style_pad_left(core_obj_, 0, 0);
    lv_obj_set_style_pad_right(core_obj_, 0, 0);
    reactive::bind_theme(core_obj_, view_model_.dark_mode_subject(), reactive::ThemeRole::Bar);

    create_icon_buttons();
    page_observer_ = reactive::observe_obj(core_obj_, view_model_.current_page_subject(), update_icons_cb, this);
    theme_observer_ = reactive::observe_obj(core_obj_, view_model_.dark_mode_subject(), update_icons_cb, this);
    pan_observer_ = reactive::observe_obj(core_obj_, view_model_.pan_subject(), update_icons_cb, this);
    editing_observer_ = reactive::observe_obj(core_obj_, view_model_.pt_editing_subject(), update_icons_cb, this);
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
                                                        kNavButtonW,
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
        lv_obj_add_flag(icon_buttons_[i]->root(), LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(icon_buttons_[i]->root(), LV_ALIGN_LEFT_MID, kNavKeyCentreX[i] - kNavButtonW / 2, 0);
        /* Not in the simulator's key group: there ENTER, let go, would click
         * the focused one, after the page has already had the key. */
        lv_group_remove_obj(icon_buttons_[i]->root());
        platform::register_nav_button(i, icon_buttons_[i]->root());
    }
}

/* Every page: a word over each of keys 4 to 8, in the screen's
 * language; no key names. Going back is ESC's alone, with no number
 * or word for it on any page. On the map, 4 is centre while panned and full while
 * following: full screen and a pan are one or the other, so one key
 * does both, and works with the bars hidden. Each other page is one key
 * from the map. Theme on the settings page; labels there and on L. */
void NavBar::update_icon_buttons() {
    const auto page = view_model_.current_page();
    const bool panned = view_model_.panned();
    const std::array<IconSpec, 5> map_keys = {{
        {panned ? _("centre") : _("full"), recentre_cb},     /* ESC held 3 s exits */
        {_("points"), show_points_cb},
        {_("maps"), show_download_cb},
        {_("GPS"), toggle_page_cb},
        {_("settings"), show_settings_cb},
    }};
    const std::array<IconSpec, 5> info_keys = {{
        {"", nullptr},      /* ESC: no key or word of its own */
        {"", nullptr},      /* up and down: the arrows, in the title bar */
        {"", nullptr},
        {"", nullptr},
        {"", nullptr},
    }};
    const std::array<IconSpec, 5> licences_keys = {{
        {"", nullptr},      /* ESC: no key or word of its own */
        {"", nullptr},
        {"", nullptr},
        {"", nullptr},
        {"", nullptr},
    }};
    const std::array<IconSpec, 5> settings_keys = {{
        {"", nullptr},      /* ESC: no key or word of its own */
        {"", nullptr},
        {"", nullptr},
        {"", nullptr},
        {_("change"), settings_change_cb},
    }};
    const std::array<IconSpec, 5> download_keys = {{
        {"", nullptr},      /* ESC: no key or word of its own */
        {"", nullptr},      /* Fn + arrows choose: ; , . type here */
        {"", nullptr},
        {"", nullptr},
        {_("go"), download_go_cb},
    }};
    const std::array<IconSpec, 5> points_keys = {{
        {"", nullptr},      /* ESC: no key or word of its own */
        {"", nullptr},
        {_("rename"), points_rename_cb},
        {_("save"), points_save_cb},
        {_("guide"), points_guide_cb},
    }};
    /* Typing a point's name: the digits are letters, no word stands. */
    static const std::array<IconSpec, 5> no_keys = {{
        {"", nullptr}, {"", nullptr}, {"", nullptr}, {"", nullptr}, {"", nullptr},
    }};
    const bool typing = page == model::AppPage::Points && view_model_.points_editing();
    const auto& keys = typing ? no_keys
                       : page == model::AppPage::Info       ? info_keys
                       : page == model::AppPage::Download ? download_keys
                       : page == model::AppPage::Points   ? points_keys
                       : page == model::AppPage::Settings ? settings_keys
                       : page == model::AppPage::Licences ? licences_keys
                                                          : map_keys;

    platform::set_nav_shortcut_mode(false);

    static const lv_event_cb_t kAll[] = {toggle_theme_cb,   toggle_page_cb,   recentre_cb,       toggle_fullscreen_cb,
                                         request_quit_cb,   show_map_cb,      scroll_up_cb,      scroll_down_cb,
                                         show_download_cb,  download_back_cb, download_up_cb,    download_down_cb,
                                         download_go_cb,    show_points_cb,   points_save_cb,    points_guide_cb,
                                         points_up_cb,      points_down_cb,   points_back_cb,
                                         show_settings_cb,  settings_back_cb, settings_change_cb,
                                         licences_back_cb,  points_rename_cb};
    for (size_t i = 0; i < icon_buttons_.size(); ++i) {
        auto& button = icon_buttons_[i];
        if (!button || !button->root()) {
            continue;
        }
        button->set_text(keys[i].text);
        for (auto cb : kAll) {
            lv_obj_remove_event_cb(button->root(), cb);
        }
        if (keys[i].click_cb) {
            lv_obj_remove_flag(button->root(), LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(button->root(), keys[i].click_cb, LV_EVENT_CLICKED, &view_model_);
            button->set_enabled(keys[i].enabled);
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
        view_model->centre_or_fullscreen();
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

void NavBar::download_go_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->download_key(viewmodel::DownloadKey::Go);
}

void NavBar::show_points_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->show_points_page();
}

void NavBar::points_back_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Back);
}

void NavBar::points_up_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Up);
}

void NavBar::points_down_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Down);
}

void NavBar::points_save_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Save);
}

void NavBar::points_guide_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Guide);
}

void NavBar::show_settings_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->show_settings_page();
}

void NavBar::settings_back_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->settings_key(viewmodel::SettingsKey::Back);
}

void NavBar::settings_change_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->settings_key(viewmodel::SettingsKey::Change);
}

void NavBar::licences_back_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->show_settings_page();
}

void NavBar::points_rename_cb(lv_event_t* event) {
    if (auto* vm = vm_of(event)) vm->points_key(viewmodel::PointsKey::Rename);
}

void NavBar::update_icons_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);

    auto* nav_bar = static_cast<NavBar*>(lv_observer_get_user_data(observer));
    if (nav_bar) {
        nav_bar->update_icon_buttons();
    }
}

} // namespace view::widgets
