/*
 * points_page.cpp -- see points_page.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "points_page.h"

#include "tr.h"

#include <cstdio>
#include <string>

namespace app {
namespace {

/* src: view/screens/points_screen.cpp's rows, five in the 110 px
 * between the bars over its status line. */
constexpr int kRows = 5;

/* src: chosen. Distances follow the fix about as often as the status
 * line does. */
constexpr uint32_t kTickMs = 500;

/* src: chosen. Long enough to read a line of the page's own words. */
constexpr uint32_t kNoteMs = 4000;

/* main/waypoints.c's words, which it looks up through the tr passed to
 * wp_target_text_tr(): named here so i18n.py extracts them into this
 * app's table, where the map's status line finds them. */
[[maybe_unused]] const char* const kWaypointsWords[] = {
    N_("%s: here (%d m)"),
    N_("%s: %d m %s"),
    N_("%s: %.1f km %s"),
};

} // namespace

PointsPage::PointsPage(viewmodel::BaseViewModel& view_model, MapController& map)
    : view_model_(view_model), map_(map) {
    page_observer_ = lv_subject_add_observer(view_model_.current_page_subject(), page_cb, this);
    key_observer_ = lv_subject_add_observer(view_model_.pt_key_subject(), key_cb, this);
    timer_ = lv_timer_create(timer_cb, kTickMs, this);
    publish();
}

PointsPage::~PointsPage() {
    if (timer_) {
        lv_timer_delete(timer_);
    }
    if (key_observer_) {
        lv_observer_remove(key_observer_);
    }
    if (page_observer_) {
        lv_observer_remove(page_observer_);
    }
}

bool PointsPage::handle_key(uint32_t key) {
    if (editing_) {
        return edit_key(key);
    }
    /* Anything but a second Backspace disarms the delete. */
    const bool is_delete = key == LV_KEY_BACKSPACE || key == LV_KEY_DEL;
    if (!is_delete && delete_armed_ >= 0) {
        delete_armed_ = -1;
        note_.clear();
    }
    switch (key) {
        case LV_KEY_UP:
        case 'f':
        case 'F':
            move(-1);
            break;
        case LV_KEY_DOWN:
        case 'x':
        case 'X':
            move(1);
            break;
        case LV_KEY_ENTER:
            guide();
            break;
        case LV_KEY_BACKSPACE:
        case LV_KEY_DEL:
            remove_armed();
            break;
        case LV_KEY_ESC:
            return false;
        default:
            return true;    /* the page is not a text field: swallowed */
    }
    publish();
    return true;
}

void PointsPage::move(int step) {
    const int n = map_.points().count();
    if (n == 0) {
        return;
    }
    selected_ = (selected_ + step + n) % n;
}

void PointsPage::save_here() {
    const auto& fix = map_.fix();
    auto& points = map_.points();
    if (!gnss_coarse(&fix)) {
        note(_("no fix"));
        return;
    }
    if (points.full()) {
        note(_("list full"));
        return;
    }
    const int i = points.add(fix.lat, fix.lon, map_.utc_now());
    if (i < 0) {
        return;
    }
    selected_ = i;
    note(points.written() ? tr::format(_("saved %s"), points.at(i).name)
                          : tr::format(_("%s kept until exit: could not write the file"), points.at(i).name));
}

/* main/errant.c pins_tap()'s UI_PINS_PICK: the row is its own toggle,
 * and choosing a point goes back to the map, where the arrow is. */
void PointsPage::guide() {
    auto& points = map_.points();
    if (selected_ < 0 || selected_ >= points.count()) {
        return;
    }
    if (selected_ == points.target()) {
        points.set_target(-1);
        note(_("guidance off"));
        return;
    }
    points.set_target(selected_);
    view_model_.show_map_page();
}

/* src: chosen. The file's names are WP_NAME_MAX bytes with the NUL;
 * printable ASCII, which both devices' fonts draw. */
void PointsPage::start_rename() {
    auto& points = map_.points();
    if (selected_ < 0 || selected_ >= points.count()) {
        return;
    }
    delete_armed_ = -1;
    draft_ = points.at(selected_).name;
    editing_ = true;
    note_.clear();
    view_model_.set_points_editing(true);
    publish();
}

bool PointsPage::edit_key(uint32_t key) {
    auto& points = map_.points();
    if (key == LV_KEY_ESC) {
        stop_editing();
        note(_("name kept"));
    } else if (key == LV_KEY_ENTER) {
        const std::string old = selected_ < points.count() ? points.at(selected_).name : "";
        if (draft_.empty()) {
            note(_("a name needs a letter"));
            publish();
            return true;
        }
        const bool ok = points.rename(selected_, draft_);
        stop_editing();
        note(ok ? tr::format(_("%s is now %s"), old.c_str(), points.at(selected_).name)
                : tr::format(_("%s renamed until exit: could not write the file"), points.at(selected_).name));
    } else if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL) {
        if (!draft_.empty()) {
            draft_.pop_back();
        }
    } else if (key >= 0x20 && key < 0x7f && draft_.size() < WP_NAME_MAX - 1) {
        draft_ += static_cast<char>(key);
    }
    publish();
    return true;    /* every key is the name's while typing */
}

void PointsPage::stop_editing() {
    editing_ = false;
    draft_.clear();
    view_model_.set_points_editing(false);
}

void PointsPage::remove_armed() {
    auto& points = map_.points();
    if (selected_ < 0 || selected_ >= points.count()) {
        return;
    }
    if (delete_armed_ != selected_) {
        delete_armed_ = selected_;
        note(tr::format(_("Backspace again removes %s"), points.at(selected_).name));
        return;
    }
    const std::string name = points.at(selected_).name;
    points.remove(selected_);
    delete_armed_ = -1;
    if (selected_ >= points.count()) {
        selected_ = points.count() - 1;
    }
    if (selected_ < 0) {
        selected_ = 0;
    }
    note(points.written() ? tr::format(_("removed %s"), name.c_str())
                          : tr::format(_("%s removed until exit: could not write the file"), name.c_str()));
}

void PointsPage::note(const std::string& text) {
    note_ = text;
    note_until_ = lv_tick_get() + kNoteMs;
}

void PointsPage::publish() {
    const auto& points = map_.points();
    const auto& fix = map_.fix();
    const int n = points.count();
    if (selected_ >= n) {
        selected_ = n > 0 ? n - 1 : 0;
    }
    if (selected_ < top_) {
        top_ = selected_;
    }
    if (selected_ >= top_ + kRows) {
        top_ = selected_ - kRows + 1;
    }
    if (top_ > 0 && top_ + kRows > n) {
        top_ = n > kRows ? n - kRows : 0;
    }

    std::string rows;
    const bool coarse = gnss_coarse(&fix);
    const int target = points.target();
    for (int r = 0; r < kRows && top_ + r < n; ++r) {
        const int i = top_ + r;
        const wp_point_t& w = points.at(i);
        /* src: main/errant.c draw_pins_panel()'s rows: how far and which
         * way with a fix, where it is without one. The target marked, as
         * its row is lit orange there. */
        char line[160];
        if (coarse) {
            const double m = wp_distance_m(fix.lat, fix.lon, w.lat, w.lon);
            const int b = static_cast<int>(wp_bearing_deg(fix.lat, fix.lon, w.lat, w.lon));
            if (m < 1000.0) {
                std::snprintf(line, sizeof(line), _("%s   %d m   %03d deg"), w.name, static_cast<int>(m), b);
            } else {
                std::snprintf(line, sizeof(line), _("%s   %.1f km   %03d deg"), w.name, m / 1000.0, b);
            }
        } else {
            std::snprintf(line, sizeof(line), "%s   %.5f %.5f", w.name, w.lat, w.lon);
        }
        if (r) {
            rows += '\n';
        }
        rows += i == target ? "> " : "   ";
        if (editing_ && i == selected_) {
            rows += draft_ + "_";
        } else {
            rows += line;
        }
    }
    if (n == 0) {
        rows = _("none yet - save here drops one");
    }

    std::string status;
    if (editing_) {
        status = tr::format(_("New name (%d left). Enter keeps it, ESC cancels."),
                            static_cast<int>(WP_NAME_MAX - 1 - draft_.size()));
    } else if (!note_.empty() && static_cast<int32_t>(note_until_ - lv_tick_get()) > 0) {
        status = note_;
    } else {
        note_.clear();
        delete_armed_ = -1;
        if (target >= 0 && coarse) {
            char nav[96];
            wp_target_text_tr(&points.list(), fix.lat, fix.lon, i18n_get, nav, sizeof(nav));
            status = nav;
        } else if (target >= 0) {
            status = tr::format(_("to %s"), points.at(target).name);
        } else {
            status = tr::format(_("points (%d)"), n);
            status += "  ";
            status += !coarse ? _("no fix") : points.full() ? _("list full") : _("7 saves here");
        }
    }
    view_model_.set_points(rows.c_str(), n ? selected_ - top_ : -1, status.c_str());
}

void PointsPage::timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<PointsPage*>(lv_timer_get_user_data(timer));
    if (self && self->view_model_.current_page() == model::AppPage::Points) {
        self->publish();
    }
}

void PointsPage::page_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<PointsPage*>(lv_observer_get_user_data(observer));
    if (self && self->editing_ &&
        static_cast<model::AppPage>(lv_subject_get_int(subject)) != model::AppPage::Points) {
        self->stop_editing();     /* left mid-name: nothing renamed */
    }
    if (self && static_cast<model::AppPage>(lv_subject_get_int(subject)) == model::AppPage::Points) {
        /* Opened on the target if there is one: the row to stop. */
        if (self->map_.points().target() >= 0) {
            self->selected_ = self->map_.points().target();
        }
        self->delete_armed_ = -1;
        self->note_.clear();
        self->publish();
    }
}

void PointsPage::key_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<PointsPage*>(lv_observer_get_user_data(observer));
    if (!self) {
        return;
    }
    switch (static_cast<viewmodel::PointsKey>(lv_subject_get_int(subject))) {
        case viewmodel::PointsKey::Back:
            self->view_model_.show_map_page();
            return;
        case viewmodel::PointsKey::Up:
            self->handle_key(LV_KEY_UP);
            return;
        case viewmodel::PointsKey::Down:
            self->handle_key(LV_KEY_DOWN);
            return;
        case viewmodel::PointsKey::Rename:
            self->start_rename();
            return;
        case viewmodel::PointsKey::Save:
            self->delete_armed_ = -1;
            self->save_here();
            self->publish();
            return;
        case viewmodel::PointsKey::Guide:
            self->handle_key(LV_KEY_ENTER);
            return;
        default:
            return;
    }
}

} // namespace app
