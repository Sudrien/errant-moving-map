/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "subjects.h"
#include "base_model.h"

#include "lvgl.h"

namespace viewmodel {

/* What the status line says about the receiver, for its colour. */
enum class FixState {
    NoData = 0,     /* nothing from the port: no cap, wrong port, console */
    Waiting = 1,    /* sentences, no position */
    Coarse = 2,     /* a position, not a good 3D one */
    Fine = 3,       /* 3D, HDOP under 2.5 (nmea.h gnss_fine()) */
};

class BaseViewModel {
public:
    BaseViewModel();
    ~BaseViewModel();

    BaseViewModel(const BaseViewModel&) = delete;
    BaseViewModel& operator=(const BaseViewModel&) = delete;

    lv_subject_t* title_subject();
    lv_subject_t* dark_mode_subject();
    lv_subject_t* current_page_subject();
    lv_subject_t* labels_subject();
    lv_subject_t* fullscreen_subject();
    lv_subject_t* pan_subject();            /* bumped on every pan or recentre */
    lv_subject_t* status_subject();         /* the map's one-line status */
    lv_subject_t* fix_state_subject();      /* FixState */
    lv_subject_t* info_subject();           /* the info page's lines */
    lv_subject_t* quit_requested_subject();

    bool is_dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    model::AppPage current_page() const;
    void show_map_page();
    void show_info_page();
    void toggle_page();

    bool labels() const;
    void toggle_labels();
    bool fullscreen() const;
    void toggle_fullscreen();

    int pan_x() const;
    int pan_y() const;
    bool panned() const;
    void pan(int dx, int dy);
    void recentre();

    /* From the map controller, which reads the receiver. */
    void set_status(const char* text, FixState state);
    void set_info(const char* text);

    void request_quit();

private:
    void publish_all();

    model::BaseModel model_;
    reactive::StringSubject<32> title_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::BoolSubject labels_subject_;
    reactive::BoolSubject fullscreen_subject_;
    reactive::IntSubject pan_subject_;
    reactive::StringSubject<96> status_subject_;
    reactive::IntSubject fix_state_subject_;
    reactive::StringSubject<512> info_subject_;
    reactive::BoolSubject quit_requested_subject_;
};

} // namespace viewmodel
