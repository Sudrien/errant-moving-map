/*
 * settings_page.cpp -- see settings_page.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_page.h"

#include "application_config.h"
#include "logger.h"
#include "tr.h"

#include <array>
#include <string>

namespace app {
namespace {

/* src: chosen. Off, a quick restart, a stop, a longer one. */
constexpr std::array<int, 4> kLingers = {0, 60, 300, 900};

int next_linger(int seconds) {
    for (size_t i = 0; i < kLingers.size(); ++i) {
        if (seconds < kLingers[i]) {
            return kLingers[i];
        }
        if (seconds == kLingers[i]) {
            return kLingers[(i + 1) % kLingers.size()];
        }
    }
    return kLingers[0];     /* past the longest: back to off */
}

std::string linger_text(int seconds) {
    if (seconds <= 0) {
        return _("off");
    }
    if (seconds % 60 == 0) {
        return tr::format(_("%d min"), seconds / 60);
    }
    return tr::format(_("%d s"), seconds);
}

} // namespace

SettingsPage::SettingsPage(viewmodel::BaseViewModel& view_model, MapController& map, std::string config_path)
    : view_model_(view_model), map_(map), config_path_(std::move(config_path)) {
    page_observer_ = lv_subject_add_observer(view_model_.current_page_subject(), page_cb, this);
    key_observer_ = lv_subject_add_observer(view_model_.st_key_subject(), key_cb, this);
    /* The sun, L on the map, and full screen change rows from outside. */
    dark_observer_ = lv_subject_add_observer(view_model_.dark_mode_subject(), changed_cb, this);
    labels_observer_ = lv_subject_add_observer(view_model_.labels_subject(), changed_cb, this);
    publish();
}

SettingsPage::~SettingsPage() {
    for (auto* o : {page_observer_, key_observer_, dark_observer_, labels_observer_}) {
        if (o) {
            lv_observer_remove(o);
        }
    }
}

bool SettingsPage::handle_key(uint32_t key) {
    switch (key) {
        case LV_KEY_UP:
        case 'f':
        case 'F':
            selected_ = (selected_ + kRowCount - 1) % kRowCount;
            break;
        case LV_KEY_DOWN:
        case 'x':
        case 'X':
            selected_ = (selected_ + 1) % kRowCount;
            break;
        case LV_KEY_ENTER:
            change();
            break;
        case LV_KEY_ESC:
            return false;
        default:
            return true;    /* not a text field: swallowed */
    }
    note_.clear();
    publish();
    return true;
}

void SettingsPage::change() {
    switch (selected_) {
        case kTheme:
            /* auto -> day -> night -> auto */
            if (map_.auto_night()) {
                map_.set_auto_night(false);
                view_model_.set_dark_mode(false);
            } else if (!view_model_.is_dark_mode()) {
                view_model_.set_dark_mode(true);
            } else {
                map_.set_auto_night(true);
            }
            save("theme");
            break;
        case kFullscreen:
            view_model_.toggle_fullscreen();
            break;
        case kLabels:
            view_model_.toggle_labels();
            save("labels");
            break;
        case kLinger:
            map_.set_gnss_linger(next_linger(map_.gnss_linger()));
            save("gnss_linger");
            break;
        case kLicences:
            view_model_.show_licences_page();
            break;
        default:
            break;
    }
}

void SettingsPage::save(const char* what) {
    std::string error;
    const std::vector<ConfigValue> values = {
        {"map", "auto_night", map_.auto_night() ? "yes" : "no"},
        {"application", "dark_mode", view_model_.is_dark_mode() ? "yes" : "no"},
        {"map", "labels", view_model_.labels() ? "yes" : "no"},
        {"map", "gnss_linger", std::to_string(map_.gnss_linger())},
    };
    if (save_config_values(config_path_, values, error)) {
        LOG_INFO("settings: {} saved to {}", what, config_path_);
    } else {
        LOG_WARN("settings: {} not saved to {}: {}", what, config_path_, error);
        note_ = _("not saved: could not write the config");
    }
}

void SettingsPage::publish() {
    const char* theme = map_.auto_night() ? _("auto") : view_model_.is_dark_mode() ? _("night") : _("day");
    std::array<std::string, kRowCount> rows = {
        tr::format(_("Theme: %s"), theme),
        tr::format(_("Full screen: %s"), view_model_.fullscreen() ? _("on") : _("off")),
        tr::format(_("Labels: %s"), view_model_.labels() ? _("on") : _("off")),
        tr::format(_("GPS linger: %s"), linger_text(map_.gnss_linger()).c_str()),
        _("Licences"),
    };
    std::string text;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i) {
            text += '\n';
        }
        text += rows[i];
    }
    std::string status = note_;
    if (status.empty()) {
        switch (selected_) {
            case kTheme:
                status = map_.auto_night() ? _("Day and night follow the sun, with a fix.") : _("8 changes it.");
                break;
            case kFullscreen:
                status = _("This run only. 4 on the map as well; panning leaves it.");
                break;
            case kLabels:
                status = _("L on the map as well.");
                break;
            case kLinger:
                status = _("The Cap stays on this long after the map ends.");
                break;
            case kLicences:
                status = _("Map data, software and fonts, and their licences.");
                break;
            default:
                break;
        }
    }
    view_model_.set_settings(text.c_str(), selected_, status.c_str());
}

void SettingsPage::page_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<SettingsPage*>(lv_observer_get_user_data(observer));
    if (self && static_cast<model::AppPage>(lv_subject_get_int(subject)) == model::AppPage::Settings) {
        self->note_.clear();
        self->publish();
    }
}

void SettingsPage::changed_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);
    if (auto* self = static_cast<SettingsPage*>(lv_observer_get_user_data(observer))) {
        self->publish();
    }
}

void SettingsPage::key_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<SettingsPage*>(lv_observer_get_user_data(observer));
    if (!self) {
        return;
    }
    switch (static_cast<viewmodel::SettingsKey>(lv_subject_get_int(subject))) {
        case viewmodel::SettingsKey::Back:
            self->view_model_.show_map_page();
            return;
        case viewmodel::SettingsKey::Change:
            self->handle_key(LV_KEY_ENTER);
            return;
        default:
            return;
    }
}

} // namespace app
