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
      status_subject_("NO GNSS DATA"),
      fix_state_subject_(static_cast<int>(FixState::NoData)),
      info_subject_(""),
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

void BaseViewModel::toggle_page() {
    model_.toggle_page();
    publish_all();
}

bool BaseViewModel::labels() const {
    return model_.labels();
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
