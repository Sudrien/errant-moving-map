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

/* The download page's nav keys, 4 to 8, as intents for app/map_downloader. */
enum class DownloadKey {
    None = 0,
    Back = 1,       /* 4, as ESC: clear, cancel, or leave */
    Up = 2,         /* 5 */
    Down = 3,       /* 6 */
    Size = 4,       /* 7: the next size of the square around here */
    Go = 5,         /* 8, as Enter: plan, then download */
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
    lv_subject_t* info_scroll_subject();    /* +1 down, -1 up, set per key press */
    /* The download page (app/map_downloader.cpp fills them). */
    lv_subject_t* dl_query_subject();       /* what has been typed */
    lv_subject_t* dl_rows_subject();        /* the visible rows, '\n' between */
    lv_subject_t* dl_selected_subject();    /* the lit row among them, -1 none */
    lv_subject_t* dl_status_subject();      /* the line under them */
    lv_subject_t* dl_progress_subject();    /* 0..1000, -1 hidden */
    lv_subject_t* dl_key_subject();         /* DownloadKey, set per press, then None */
    lv_subject_t* quit_requested_subject();

    bool is_dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    model::AppPage current_page() const;
    void show_map_page();
    void show_info_page();
    void show_download_page();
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
    void scroll_info(int direction);
    void download_key(DownloadKey key);
    void set_download(const char* query, const char* rows, int selected, const char* status, int progress);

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
    reactive::StringSubject<192> status_subject_;
    reactive::IntSubject fix_state_subject_;
    reactive::StringSubject<1024> info_subject_;
    reactive::IntSubject info_scroll_subject_;
    reactive::StringSubject<128> dl_query_subject_;
    reactive::StringSubject<1024> dl_rows_subject_;
    reactive::IntSubject dl_selected_subject_;
    reactive::StringSubject<384> dl_status_subject_;
    reactive::IntSubject dl_progress_subject_;
    reactive::IntSubject dl_key_subject_;
    reactive::BoolSubject quit_requested_subject_;
};

} // namespace viewmodel
