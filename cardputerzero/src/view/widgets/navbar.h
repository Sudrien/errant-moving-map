/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_widget.h"
#include "base_viewmodel.h"
#include "icon_button.h"

#include <array>
#include <memory>

namespace app {
class AssetManager;
}

namespace view::widgets {

class NavBar : public BaseWidgets {
public:
    NavBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~NavBar() override;

    void build() override;

private:
    void create_icon_buttons();
    void update_icon_buttons();

    static void toggle_theme_cb(lv_event_t* event);
    static void toggle_page_cb(lv_event_t* event);
    static void recentre_cb(lv_event_t* event);
    static void toggle_fullscreen_cb(lv_event_t* event);
    static void show_map_cb(lv_event_t* event);
    static void show_download_cb(lv_event_t* event);
    static void scroll_up_cb(lv_event_t* event);
    static void scroll_down_cb(lv_event_t* event);
    static void download_back_cb(lv_event_t* event);
    static void download_up_cb(lv_event_t* event);
    static void download_down_cb(lv_event_t* event);
    static void download_go_cb(lv_event_t* event);
    static void request_quit_cb(lv_event_t* event);
    static void show_points_cb(lv_event_t* event);
    static void points_save_cb(lv_event_t* event);
    static void points_guide_cb(lv_event_t* event);
    static void points_up_cb(lv_event_t* event);
    static void points_down_cb(lv_event_t* event);
    static void points_back_cb(lv_event_t* event);
    static void points_rename_cb(lv_event_t* event);
    static void show_settings_cb(lv_event_t* event);
    static void settings_back_cb(lv_event_t* event);
    static void settings_change_cb(lv_event_t* event);
    static void licences_back_cb(lv_event_t* event);
    static void update_icons_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    std::array<std::unique_ptr<IconButton>, 5> icon_buttons_;
    lv_font_t* icon_font_{nullptr};
    lv_observer_t* page_observer_{nullptr};
    lv_observer_t* theme_observer_{nullptr};
    lv_observer_t* pan_observer_{nullptr};     /* centre / centred */
    lv_observer_t* editing_observer_{nullptr}; /* a point's name being typed */
};

} // namespace view::widgets
