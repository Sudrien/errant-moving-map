/*
 * points_page.h -- the saved points page's running part: the Tab5's
 * saved points panel (main/errant.c draw_pins_panel() and pins_tap())
 * on keys. The list, nearest first in the order saved, each row its
 * name and how far and which way; a point saved where the fix is; one
 * chosen to be guided to, which the map then points at with an arrow
 * and names in its status line.
 *
 *   ESC            back to the map
 *   up / down, ; / .           choose a row
 *   6              rename the chosen point: type, Enter keeps it,
 *                  ESC cancels -- while typing every key is a letter,
 *                  digits and ; . included
 *   7              save a point here (none without a fix: saving 0,0
 *                  is the one failure that looks like success)
 *   8 / Enter      guide to the chosen point; on the target, stop
 *   Backspace, Del twice       remove the chosen point -- the first
 *                  press only says what the second will do, as a
 *                  stray key on a keyboard is not a deliberate tap
 *
 * The view model is fed from the LVGL thread on a timer, so the
 * distances follow the fix while the page is up.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_viewmodel.h"
#include "map_controller.h"

#include <cstdint>
#include <string>

namespace app {

class PointsPage {
public:
    PointsPage(viewmodel::BaseViewModel& view_model, MapController& map);
    ~PointsPage();

    PointsPage(const PointsPage&) = delete;
    PointsPage& operator=(const PointsPage&) = delete;

    /* A key while the points page is up. True if it was used; false
     * hands it on (ESC leaves the page). */
    bool handle_key(uint32_t key);
    /* A name being typed: every key is this page's, digits included. */
    bool editing() const { return editing_; }

private:
    void move(int step);
    void save_here();
    void guide();
    void remove_armed();
    void start_rename();
    bool edit_key(uint32_t key);
    void stop_editing();
    void note(const std::string& text);
    void publish();

    static void timer_cb(lv_timer_t* timer);
    static void page_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void key_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    MapController& map_;
    int selected_{0};
    int top_{0};
    int delete_armed_{-1};          /* the row a second Backspace removes */
    bool editing_{false};
    std::string draft_;             /* the name as typed so far */
    std::string note_;
    uint32_t note_until_{0};
    lv_timer_t* timer_{nullptr};
    lv_observer_t* page_observer_{nullptr};
    lv_observer_t* key_observer_{nullptr};
};

} // namespace app
