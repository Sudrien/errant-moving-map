/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

#include <cstring>

namespace viewmodel {
namespace {

int page_to_int(model::AppPage page) {
    return static_cast<int>(page);
}

} // namespace

BaseViewModel::BaseViewModel()
    : title_subject_(model_.app_title()),
      dark_mode_subject_(model_.dark_mode()),
      current_page_subject_(page_to_int(model_.current_page())),
      labels_subject_(model_.labels()),
      fullscreen_subject_(model_.fullscreen()),
      pan_subject_(0),
      status_subject_(""),
      fix_state_subject_(static_cast<int>(FixState::NoData)),
      info_subject_(""),
      info_scroll_subject_(0),
      dl_query_subject_(""),
      dl_rows_subject_(""),
      dl_selected_subject_(-1),
      dl_status_subject_(""),
      dl_progress_subject_(-1),
      dl_key_subject_(0),
      pt_rows_subject_(""),
      pt_selected_subject_(-1),
      pt_status_subject_(""),
      pt_key_subject_(0),
      pt_editing_subject_(false),
      st_rows_subject_(""),
      st_selected_subject_(-1),
      st_status_subject_(""),
      st_key_subject_(0),
      licences_subject_(""),
      quit_requested_subject_(false) {}

BaseViewModel::~BaseViewModel() = default;

lv_subject_t* BaseViewModel::title_subject() { return title_subject_.native(); }
lv_subject_t* BaseViewModel::dark_mode_subject() { return dark_mode_subject_.native(); }
lv_subject_t* BaseViewModel::current_page_subject() { return current_page_subject_.native(); }
lv_subject_t* BaseViewModel::labels_subject() { return labels_subject_.native(); }
lv_subject_t* BaseViewModel::fullscreen_subject() { return fullscreen_subject_.native(); }
lv_subject_t* BaseViewModel::pan_subject() { return pan_subject_.native(); }
lv_subject_t* BaseViewModel::status_subject() { return status_subject_.native(); }
lv_subject_t* BaseViewModel::fix_state_subject() { return fix_state_subject_.native(); }
lv_subject_t* BaseViewModel::info_subject() { return info_subject_.native(); }
lv_subject_t* BaseViewModel::info_scroll_subject() { return info_scroll_subject_.native(); }
lv_subject_t* BaseViewModel::dl_query_subject() { return dl_query_subject_.native(); }
lv_subject_t* BaseViewModel::dl_rows_subject() { return dl_rows_subject_.native(); }
lv_subject_t* BaseViewModel::dl_selected_subject() { return dl_selected_subject_.native(); }
lv_subject_t* BaseViewModel::dl_status_subject() { return dl_status_subject_.native(); }
lv_subject_t* BaseViewModel::dl_progress_subject() { return dl_progress_subject_.native(); }
lv_subject_t* BaseViewModel::dl_key_subject() { return dl_key_subject_.native(); }
lv_subject_t* BaseViewModel::pt_rows_subject() { return pt_rows_subject_.native(); }
lv_subject_t* BaseViewModel::pt_selected_subject() { return pt_selected_subject_.native(); }
lv_subject_t* BaseViewModel::pt_status_subject() { return pt_status_subject_.native(); }
lv_subject_t* BaseViewModel::pt_key_subject() { return pt_key_subject_.native(); }
lv_subject_t* BaseViewModel::st_rows_subject() { return st_rows_subject_.native(); }
lv_subject_t* BaseViewModel::st_selected_subject() { return st_selected_subject_.native(); }
lv_subject_t* BaseViewModel::st_status_subject() { return st_status_subject_.native(); }
lv_subject_t* BaseViewModel::st_key_subject() { return st_key_subject_.native(); }
lv_subject_t* BaseViewModel::licences_subject() { return licences_subject_.native(); }
lv_subject_t* BaseViewModel::pt_editing_subject() { return pt_editing_subject_.native(); }
lv_subject_t* BaseViewModel::quit_requested_subject() { return quit_requested_subject_.native(); }

bool BaseViewModel::is_dark_mode() const {
    return model_.dark_mode();
}

void BaseViewModel::set_dark_mode(bool enabled) {
    model_.set_dark_mode(enabled);
    publish_all();
}

void BaseViewModel::toggle_dark_mode() {
    model_.toggle_dark_mode();
    publish_all();
}

model::AppPage BaseViewModel::current_page() const {
    return model_.current_page();
}

void BaseViewModel::show_map_page() {
    model_.set_current_page(model::AppPage::Map);
    publish_all();
}

void BaseViewModel::show_info_page() {
    model_.set_current_page(model::AppPage::Info);
    publish_all();
}

void BaseViewModel::show_download_page() {
    model_.set_current_page(model::AppPage::Download);
    publish_all();
}

void BaseViewModel::show_points_page() {
    model_.set_current_page(model::AppPage::Points);
    publish_all();
}

void BaseViewModel::show_settings_page() {
    model_.set_current_page(model::AppPage::Settings);
    publish_all();
}

void BaseViewModel::show_licences_page() {
    model_.set_current_page(model::AppPage::Licences);
    publish_all();
}

void BaseViewModel::toggle_page() {
    model_.toggle_page();
    publish_all();
}

bool BaseViewModel::labels() const {
    return model_.labels();
}

void BaseViewModel::set_labels(bool on) {
    model_.set_labels(on);
    publish_all();
}

void BaseViewModel::toggle_labels() {
    model_.toggle_labels();
    publish_all();
}

bool BaseViewModel::fullscreen() const {
    return model_.fullscreen();
}

void BaseViewModel::toggle_fullscreen() {
    model_.toggle_fullscreen();
    pan_subject_.set(pan_subject_.value() + 1);     /* it may have recentred */
    publish_all();
}

int BaseViewModel::pan_x() const {
    return model_.pan_x();
}

int BaseViewModel::pan_y() const {
    return model_.pan_y();
}

bool BaseViewModel::panned() const {
    return model_.pan_x() != 0 || model_.pan_y() != 0;
}

void BaseViewModel::pan(int dx, int dy) {
    model_.pan(dx, dy);
    pan_subject_.set(pan_subject_.value() + 1);
    if (fullscreen_subject_.value() != model_.fullscreen()) {
        fullscreen_subject_.set(model_.fullscreen());   /* panning left it */
    }
}

/* The map's 4 and Enter: back to following when panned, else full
 * screen on or off -- the two are one or the other (base_model.cpp). */
void BaseViewModel::centre_or_fullscreen() {
    if (panned()) {
        recentre();
    } else {
        toggle_fullscreen();
    }
}

void BaseViewModel::recentre() {
    model_.recentre();
    pan_subject_.set(pan_subject_.value() + 1);
}

void BaseViewModel::set_status(const char* text, FixState state) {
    if (std::strcmp(status_subject_.value(), text) != 0) {
        status_subject_.set(text);
    }
    if (fix_state_subject_.value() != static_cast<int>(state)) {
        fix_state_subject_.set(static_cast<int>(state));
    }
}

void BaseViewModel::set_info(const char* text) {
    if (std::strcmp(info_subject_.value(), text) != 0) {
        info_subject_.set(text);
    }
}

void BaseViewModel::set_download(const char* query, const char* rows, int selected, const char* status,
                                 int progress) {
    if (std::strcmp(dl_query_subject_.value(), query) != 0) dl_query_subject_.set(query);
    if (std::strcmp(dl_rows_subject_.value(), rows) != 0) dl_rows_subject_.set(rows);
    if (dl_selected_subject_.value() != selected) dl_selected_subject_.set(selected);
    if (std::strcmp(dl_status_subject_.value(), status) != 0) dl_status_subject_.set(status);
    if (dl_progress_subject_.value() != progress) dl_progress_subject_.set(progress);
}

void BaseViewModel::scroll_info(int direction) {
    /* A step, then back to 0, so the same direction twice is two steps. */
    info_scroll_subject_.set(direction);
    info_scroll_subject_.set(0);
}

void BaseViewModel::download_key(DownloadKey key) {
    dl_key_subject_.set(static_cast<int>(key));
    dl_key_subject_.set(static_cast<int>(DownloadKey::None));
}

void BaseViewModel::set_points(const char* rows, int selected, const char* status) {
    if (std::strcmp(pt_rows_subject_.value(), rows) != 0) pt_rows_subject_.set(rows);
    if (pt_selected_subject_.value() != selected) pt_selected_subject_.set(selected);
    if (std::strcmp(pt_status_subject_.value(), status) != 0) pt_status_subject_.set(status);
}

void BaseViewModel::points_key(PointsKey key) {
    pt_key_subject_.set(static_cast<int>(key));
    pt_key_subject_.set(static_cast<int>(PointsKey::None));
}

void BaseViewModel::set_settings(const char* rows, int selected, const char* status) {
    if (std::strcmp(st_rows_subject_.value(), rows) != 0) st_rows_subject_.set(rows);
    if (st_selected_subject_.value() != selected) st_selected_subject_.set(selected);
    if (std::strcmp(st_status_subject_.value(), status) != 0) st_status_subject_.set(status);
}

void BaseViewModel::settings_key(SettingsKey key) {
    st_key_subject_.set(static_cast<int>(key));
    st_key_subject_.set(static_cast<int>(SettingsKey::None));
}

void BaseViewModel::set_licences(const char* text) {
    licences_subject_.set(text);
}

void BaseViewModel::set_points_editing(bool editing) {
    if (pt_editing_subject_.value() != editing) pt_editing_subject_.set(editing);
}

bool BaseViewModel::points_editing() const {
    return pt_editing_subject_.value();
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

void BaseViewModel::publish_all() {
    title_subject_.set(model_.app_title());
    dark_mode_subject_.set(model_.dark_mode());
    current_page_subject_.set(page_to_int(model_.current_page()));
    labels_subject_.set(model_.labels());
    fullscreen_subject_.set(model_.fullscreen());
}

} // namespace viewmodel
