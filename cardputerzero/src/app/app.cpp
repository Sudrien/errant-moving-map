/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "backlight.h"
#include "exit_card.h"
#include "help_popup.h"
#include "map_controller.h"
#include "map_downloader.h"
#include "points_page.h"
#include "licences.h"
#include "settings_page.h"
#include "tr.h"
#include "logger.h"
#include "linux_input.h"
#include "screenshot_service.h"
#include "screen_manager.h"
#include "base_viewmodel.h"
#include "theme.h"
#include "toast.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

#if USE_DESKTOP
#include "desktop_simulator_frame.h"
#endif

#if !USE_DESKTOP
#if APP_USE_DRM
#include "src/drivers/display/drm/lv_linux_drm.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif
#endif

#ifndef APP_FRAMEBUFFER_DEVICE
#define APP_FRAMEBUFFER_DEVICE "/dev/fb0"
#endif

#ifndef APP_DRM_DEVICE
#define APP_DRM_DEVICE "/dev/dri/card0"
#endif

#ifndef APP_DRM_CONNECTOR_ID
#define APP_DRM_CONNECTOR_ID -1
#endif

#ifndef APP_CONFIG_FILE
#define APP_CONFIG_FILE "errant-map.conf"
#endif

namespace app {
namespace {

/* A translated "... %s ..." as the text before and after the %s, for a
 * toast that draws the middle highlighted: the word order is the
 * language's, not English's. */
std::pair<std::string, std::string> split_at_s(const char* text) {
    const std::string t = text;
    const auto at = t.find("%s");
    if (at == std::string::npos) {
        return {t, ""};
    }
    return {t.substr(0, at), t.substr(at + 2)};
}


void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

struct DarkModePersistence {
    std::string config_path;
    bool last_dark_mode;
};

std::string writable_config_path() {
#if USE_DESKTOP
    return APP_CONFIG_FILE;
#else
    if (const char* xdg_config_home = std::getenv("XDG_CONFIG_HOME")) {
        const std::filesystem::path root(xdg_config_home);
        if (!root.empty() && root.is_absolute()) {
            return (root / "errant-map" / "errant-map.conf").string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::filesystem::path root(home);
        if (!root.empty() && root.is_absolute()) {
            return (root / ".config" / "errant-map" / "errant-map.conf").string();
        }
    }
    return APP_CONFIG_FILE;
#endif
}

/* Where the last fix is kept: $XDG_STATE_HOME/errant-map, else
 * ~/.local/state/errant-map -- never the source tree, on desktop too. */
std::string state_directory() {
    if (const char* xdg_state_home = std::getenv("XDG_STATE_HOME")) {
        const std::filesystem::path root(xdg_state_home);
        if (!root.empty() && root.is_absolute()) {
            return (root / "errant-map").string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::filesystem::path root(home);
        if (!root.empty() && root.is_absolute()) {
            return (root / ".local" / "state" / "errant-map").string();
        }
    }
    return ".";
}

void persist_dark_mode_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* persistence = static_cast<DarkModePersistence*>(lv_observer_get_user_data(observer));
    if (!persistence) {
        return;
    }
    const bool dark_mode = lv_subject_get_int(subject) != 0;
    if (dark_mode == persistence->last_dark_mode) {
        return;
    }
    persistence->last_dark_mode = dark_mode;

    ApplicationConfig config;
    config.dark_mode = dark_mode;
    std::string error;
    if (save_application_config(persistence->config_path, config, error)) {
        LOG_INFO("saved config: {} (dark_mode={})",
                 persistence->config_path,
                 config.dark_mode ? "yes" : "no");
    } else {
        LOG_WARN("failed to save config {}: {}", persistence->config_path, error);
    }
}

class ShortcutController {
public:
    ShortcutController(viewmodel::BaseViewModel& view_model, AssetManager& assets, MapDownloader& downloader,
                       PointsPage& points, SettingsPage& settings)
        : view_model_(view_model),
          downloader_(downloader),
          points_(points),
          settings_(settings),
          toast_(std::make_unique<view::widgets::Toast>(lv_layer_top(), view_model, assets)),
          help_popup_(std::make_unique<view::widgets::HelpPopup>(lv_layer_top(), view_model, assets)),
          exit_card_(std::make_unique<view::widgets::ExitCard>(lv_layer_top(), assets, [] { return std::string(_("Hold ESC for 3s to exit.")); })) {
        toast_->build();
        help_popup_->build();
        exit_card_->build();
        platform::set_global_key_listener(global_key_listener, this);
        platform::set_key_release_listener(key_release_listener, this);
        platform::set_repeat_filter(repeat_filter, this);
    }

    /* A key as if pressed and let go: the simulator's ERRANT_KEYS. */
    void inject(uint32_t key) {
        if (!handle_key(key, false)) {
            platform::press_nav_key(key);
        }
        handle_release(key);
    }

    ~ShortcutController() {
        platform::set_repeat_filter(nullptr, nullptr);
        platform::clear_key_release_listener(key_release_listener, this);
        platform::clear_global_key_listener(global_key_listener, this);
    }

private:
    bool handle_key(uint32_t key, bool long_pressed) {
        // ESC is the card's, on every page: held 3 s it exits, and a tap is
        // escape()'s when it is let go.
        if (key == LV_KEY_ESC && long_pressed) {
            if (exit_card_->holding()) {
                view_model_.request_quit();
            }
            return true;
        }
        if (!long_pressed && key != platform::kKeyPrintScreen && exit_card_->press(key)) {
            return true;
        }

        if (key == platform::kKeyPrintScreen) {
            if (!long_pressed) {
                const auto result = platform::screenshot::capture_active_screen();
                if (result.success) {
                    LOG_INFO("screenshot saved: {}", result.path);
                    const auto parts = split_at_s(_("Saved to %s"));
                    toast_->show_highlighted(parts.first,
                                             result.path,
                                             parts.second,
                                             view::widgets::ToastTone::Success,
                                             5200,
                                             true);
                }
                else {
                    LOG_WARN("screenshot failed: {}", result.error);
                    toast_->show(tr::format(_("Screenshot failed: %s"), result.error.c_str()),
                                 view::widgets::ToastTone::Error,
                                 3200);
                }
            }
            return true;
        }

        /* The keyboard's brightness keys, on every page, help and a name
         * being typed included. */
        if (key == platform::kKeyBrightnessDown || key == platform::kKeyBrightnessUp) {
            if (!long_pressed) {
                std::string error;
                const int percent = platform::step_brightness(
                    platform::backlight_directory(), key == platform::kKeyBrightnessUp ? 1 : -1, error);
                if (percent >= 0) {
                    toast_->show(tr::format(_("Brightness %d%%"), percent),
                                 view::widgets::ToastTone::Default,
                                 1200);
                } else {
                    LOG_WARN("brightness: {}", error);
                    toast_->show(_("Cannot change the brightness"), view::widgets::ToastTone::Error);
                }
            }
            return true;
        }

        if (key == platform::kKeyHelp) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                else {
                    help_popup_->show(view_model_.current_page());
                }
            }
            return true;
        }

        if (help_popup_->visible()) {
            return true;
        }

        if (view_model_.current_page() == model::AppPage::Download) {
            if (key >= '4' && key <= '8') {
                return false;   /* the nav bar's, on every page */
            }
            if (!long_pressed) {
                downloader_.handle_key(key);
            }
            return true;
        }

        if (view_model_.current_page() == model::AppPage::Points) {
            if (points_.editing()) {
                /* A name being typed: every key is a letter of it, the
                 * nav bar's digits included. */
                if (!long_pressed) {
                    points_.handle_key(key);
                }
                return true;
            }
            if (key >= '4' && key <= '8') {
                return false;   /* the nav bar's, on every page */
            }
            if (!long_pressed) {
                points_.handle_key(key);
            }
            return true;
        }

        if (view_model_.current_page() == model::AppPage::Settings) {
            if (key >= '4' && key <= '8') {
                return false;   /* the nav bar's, on every page */
            }
            if (!long_pressed) {
                settings_.handle_key(key);
            }
            return true;
        }

        if (view_model_.current_page() == model::AppPage::Licences) {
            if (key >= '4' && key <= '8') {
                return false;   /* the nav bar's, on every page */
            }
            if (!long_pressed && (key == LV_KEY_UP || key == LV_KEY_DOWN || key == 'f' || key == 'F' || key == 'x' || key == 'X')) {
                view_model_.scroll_info(key == LV_KEY_DOWN || key == 'x' || key == 'X' ? 1 : -1);
            }
            return true;
        }

        if (!long_pressed && view_model_.current_page() == model::AppPage::Map && handle_map_key(key)) {
            return true;
        }

        if (!long_pressed && view_model_.current_page() == model::AppPage::Info &&
            (key == LV_KEY_UP || key == LV_KEY_DOWN || key == 'f' || key == 'F' || key == 'x' || key == 'X')) {
            view_model_.scroll_info(key == LV_KEY_DOWN || key == 'x' || key == 'X' ? 1 : -1);
            return true;
        }

        return false;
    }

    /* ESC tapped: out of help, or what the page does with it, or back. */
    void escape() {
        if (help_popup_->visible()) {
            help_popup_->hide();
            return;
        }
        switch (view_model_.current_page()) {
            case model::AppPage::Download:
                if (!downloader_.handle_key(LV_KEY_ESC)) {
                    view_model_.show_map_page();
                }
                break;
            case model::AppPage::Points:    /* a name being typed: cancel */
                if (!points_.handle_key(LV_KEY_ESC)) {
                    view_model_.show_map_page();
                }
                break;
            case model::AppPage::Settings:
                if (!settings_.handle_key(LV_KEY_ESC)) {
                    view_model_.show_map_page();
                }
                break;
            case model::AppPage::Licences: view_model_.show_settings_page(); break;
            case model::AppPage::Info: view_model_.show_map_page(); break;
            case model::AppPage::Map: exit_card_->tell(); break;    /* nowhere else to go */
        }
    }

    /* The map's keys beside the nav bar's 4 to 8: a third of the map per
     * press each way -- F X Z C up, down, left, right without Fn, or Fn's
     * arrows -- Enter as 4 (centre, or full screen), and L for labels. */
    bool handle_map_key(uint32_t key) {
        switch (key) {
            case LV_KEY_UP:
            case 'f':
            case 'F':
                view_model_.pan(0, -1);
                return true;
            case LV_KEY_DOWN:
            case 'x':
            case 'X':
                view_model_.pan(0, 1);
                return true;
            case LV_KEY_LEFT:
            case 'z':
            case 'Z':
                view_model_.pan(-1, 0);
                return true;
            case LV_KEY_RIGHT:
            case 'c':
            case 'C':
                view_model_.pan(1, 0);
                return true;
            case LV_KEY_ENTER:
                view_model_.centre_or_fullscreen();
                return true;
            case 'l':
            case 'L':
                view_model_.toggle_labels();
                return true;
            default:
                return false;
        }
    }

    void handle_release(uint32_t key) {
        if (key == LV_KEY_ESC && exit_card_->release()) {
            escape();
        }
    }

    /* What goes on while held: up and down, and Backspace where text is typed
     * -- on the points it deletes, the second one for good. Not the map's
     * arrows: a third of the map each. */
    bool repeats(uint32_t key) const {
        const auto page = view_model_.current_page();
        const bool typing = page == model::AppPage::Download ||
                            (page == model::AppPage::Points && points_.editing());
        if (page == model::AppPage::Map) {
            return false;
        }
        switch (key) {
            case LV_KEY_UP:
            case LV_KEY_DOWN:
                return true;
            case LV_KEY_BACKSPACE:
                return typing;
            case 'f':
            case 'F':
            case 'x':
            case 'X':
                return !typing;
            default:
                return false;
        }
    }

    static bool repeat_filter(uint32_t key, void* user_data) {
        const auto* controller = static_cast<const ShortcutController*>(user_data);
        return controller && controller->repeats(key);
    }

    static bool global_key_listener(uint32_t key,
                                    const char*,
                                    bool long_pressed,
                                    void* user_data) {
        auto* controller = static_cast<ShortcutController*>(user_data);
        return controller && controller->handle_key(key, long_pressed);
    }

    static void key_release_listener(uint32_t key, const char*, void* user_data) {
        auto* controller = static_cast<ShortcutController*>(user_data);
        if (controller) {
            controller->handle_release(key);
        }
    }

    viewmodel::BaseViewModel& view_model_;
    MapDownloader& downloader_;
    PointsPage& points_;
    SettingsPage& settings_;
    std::unique_ptr<view::widgets::Toast> toast_;
    std::unique_ptr<view::widgets::HelpPopup> help_popup_;
    std::unique_ptr<view::widgets::ExitCard> exit_card_;
};

#if !USE_DESKTOP
lv_display_t* init_device_display() {
#if APP_USE_DRM
    auto* display = lv_linux_drm_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_drm_set_file(display, APP_DRM_DEVICE, APP_DRM_CONNECTOR_ID) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#else
    auto* display = lv_linux_fbdev_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_fbdev_set_file(display, APP_FRAMEBUFFER_DEVICE) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#endif
}
#endif

} // namespace

int Application::run() {
    logger::Logger::init();
    logger::Logger::set_tag("errant");

    /* The screen's language: LANG as the app was started with it. */
    i18n_init();
    i18n_set_lang(tr::from_lang_env(std::getenv("LANG")));
    LOG_INFO("language: {} (LANG={})", i18n_lang_code(i18n_lang()),
             std::getenv("LANG") ? std::getenv("LANG") : "");

    lv_init();

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    viewmodel::BaseViewModel view_model;
    /* The installed file first, then the user's over it: the user's holds
     * only what was changed on the device (dark_mode), and read instead
     * of /etc it left the receiver unset -- "NO GNSS RECEIVER". */
    std::string base_config_path = APP_CONFIG_FILE;
    std::string user_config_path = writable_config_path();
#if USE_DESKTOP
    /* ERRANT_CONFIG (simulator only): this file instead of the
     * repository's, read and written -- so the screenshot script's runs
     * leave config/ as it is. */
    if (const char* c = std::getenv("ERRANT_CONFIG")) {
        base_config_path = user_config_path = c;
    }
#endif
    ApplicationConfig config;
    std::string config_error;
    if (load_application_config(base_config_path, config, config_error)) {
        LOG_INFO("loaded config: {}", base_config_path);
    } else {
        LOG_WARN("failed to load config {}: {}; using defaults", base_config_path, config_error);
    }
    if (user_config_path != base_config_path) {
        std::error_code filesystem_error;
        if (std::filesystem::is_regular_file(user_config_path, filesystem_error)) {
            if (load_application_config(user_config_path, config, config_error)) {
                LOG_INFO("loaded config: {} over it", user_config_path);
            } else {
                LOG_WARN("failed to load config {}: {}", user_config_path, config_error);
            }
        }
    }
    view_model.set_dark_mode(config.dark_mode);
    view_model.set_labels(config.labels);
    view_model.set_licences(licences_text().c_str());
    LOG_INFO("config: dark_mode={} gnss_device={} gnss_power={} gnss_linger={}s",
             config.dark_mode ? "yes" : "no",
             config.gnss_device.empty() ? "(none)" : config.gnss_device,
             config.gnss_power.empty() ? "(none)" : config.gnss_power, config.gnss_linger);

#if USE_DESKTOP
    DesktopSimulatorFrame simulator_frame(assets);
    auto* display = simulator_frame.display();
#else
    auto* display = init_device_display();
#endif
    if (!display) {
        LOG_ERROR("failed to initialize display");
        return 1;
    }

    auto* standard_font = assets.load_standard_font(14);
    view::apply_lvgl_theme(display,
                           view_model.is_dark_mode(),
                           standard_font ? standard_font : LV_FONT_DEFAULT);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.dark_mode_subject());
#endif

    /* Desktop overrides, for trying it with a USB receiver or other maps:
     * ERRANT_GNSS_DEVICE, ERRANT_GNSS_POWER (a file standing in for the
     * Cap's power switch) and ERRANT_MAPS (one path, added). */
    if (const char* dev = std::getenv("ERRANT_GNSS_DEVICE")) {
        config.gnss_device = dev;
    }
    if (const char* linger = std::getenv("ERRANT_GNSS_LINGER")) {
        config.gnss_linger = std::max(0, std::atoi(linger));
    }
    if (const char* power = std::getenv("ERRANT_GNSS_POWER")) {
        config.gnss_power = power;
    }
    if (const char* maps = std::getenv("ERRANT_MAPS")) {
        config.maps.push_back(maps);
    }
    MapController map(view_model, config, state_directory());

    MapDownloader downloader(view_model, map, config);
    PointsPage points(view_model, map);
    SettingsPage settings(view_model, map, user_config_path);

    ScreenManager screen_manager(view_model, assets, map);
    screen_manager.start();
    ShortcutController shortcuts(view_model, assets, downloader, points, settings);

    /* ERRANT_START_PAGE=info|download|points|settings|licences: start there -- for screenshots. */
    if (const char* page = std::getenv("ERRANT_START_PAGE")) {
        if (std::strcmp(page, "info") == 0) {
            view_model.show_info_page();
        } else if (std::strcmp(page, "download") == 0) {
            view_model.show_download_page();
        } else if (std::strcmp(page, "points") == 0) {
            view_model.show_points_page();
        } else if (std::strcmp(page, "settings") == 0) {
            view_model.show_settings_page();
        } else if (std::strcmp(page, "licences") == 0) {
            view_model.show_licences_page();
        }
    }

    DarkModePersistence dark_mode_persistence{user_config_path, view_model.is_dark_mode()};
    auto* dark_mode_observer = lv_subject_add_observer(view_model.dark_mode_subject(),
                                                        persist_dark_mode_observer,
                                                        &dark_mode_persistence);

#if USE_DESKTOP
    /* ERRANT_KEYS (simulator only): keys typed one every 400 ms from the
     * start, for screenshots of pages that need typing. Plain characters
     * as themselves; \n Enter, \e ESC, \u \d \l \r the arrows, \b
     * backspace, \h HELP, \+ \- the brightness keys, \w a pause. */
    std::string keys = std::getenv("ERRANT_KEYS") ? std::getenv("ERRANT_KEYS") : "";
    size_t key_at = 0;
    uint32_t next_key = lv_tick_get() + 1000;
#endif

    /* ERRANT_SCREENSHOT_AFTER_MS: a screenshot that long after start, then
     * quit -- for the store's 320 x 170 screenshots from the simulator. */
    const char* shot_after = std::getenv("ERRANT_SCREENSHOT_AFTER_MS");
    const uint32_t shot_at = shot_after ? static_cast<uint32_t>(std::strtoul(shot_after, nullptr, 10)) : 0;
    const uint32_t started = lv_tick_get();

    bool running = true;
    auto* quit_observer = lv_subject_add_observer(view_model.quit_requested_subject(),
                                                  quit_requested_observer,
                                                  &running);

    LOG_INFO("LVGL app started at {}x{}", lv_display_get_horizontal_resolution(display),
             lv_display_get_vertical_resolution(display));
    while (running
#if USE_DESKTOP
           && simulator_frame.process_events()
#endif
    ) {
        lv_timer_handler();
        lv_delay_ms(5);
#if USE_DESKTOP
        if (key_at < keys.size() && static_cast<int32_t>(lv_tick_get() - next_key) >= 0) {
            uint32_t k = static_cast<unsigned char>(keys[key_at++]);
            if (k == '\\' && key_at < keys.size()) {
                switch (keys[key_at++]) {
                    case 'n': k = LV_KEY_ENTER; break;
                    case 'e': k = LV_KEY_ESC; break;
                    case 'u': k = LV_KEY_UP; break;
                    case 'd': k = LV_KEY_DOWN; break;
                    case 'l': k = LV_KEY_LEFT; break;
                    case 'r': k = LV_KEY_RIGHT; break;
                    case 'b': k = LV_KEY_BACKSPACE; break;
                    case 'h': k = platform::kKeyHelp; break;
                    case '+': k = platform::kKeyBrightnessUp; break;
                    case '-': k = platform::kKeyBrightnessDown; break;
                    default: k = 0; break;
                }
            }
            if (k) {
                shortcuts.inject(k);
            }
            next_key = lv_tick_get() + 400;
        }
#endif
        if (shot_after && lv_tick_elaps(started) >= shot_at) {
            const auto shot = platform::screenshot::capture_active_screen();
            LOG_INFO("screenshot: {}", shot.success ? shot.path : shot.error);
            running = false;
        }
    }

    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }
    if (dark_mode_observer) {
        lv_observer_remove(dark_mode_observer);
    }

    return 0;
}

} // namespace app
