/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_model.h"

namespace model {

const char* BaseModel::app_title() const {
    return "Errant Map";
}

bool BaseModel::dark_mode() const {
    return dark_mode_;
}

void BaseModel::set_dark_mode(bool enabled) {
    dark_mode_ = enabled;
}

void BaseModel::toggle_dark_mode() {
    dark_mode_ = !dark_mode_;
}

AppPage BaseModel::current_page() const {
    return current_page_;
}

void BaseModel::set_current_page(AppPage page) {
    current_page_ = page;
}

/* The map and the GPS page; from any other page, the map. */
void BaseModel::toggle_page() {
    current_page_ = current_page_ == AppPage::Map ? AppPage::Info : AppPage::Map;
}

bool BaseModel::labels() const {
    return labels_;
}

void BaseModel::set_labels(bool on) {
    labels_ = on;
}

void BaseModel::toggle_labels() {
    labels_ = !labels_;
}

bool BaseModel::fullscreen() const {
    return fullscreen_;
}

/* Full screen and a manual pan are one or the other: full screen is the
 * map following you with nothing in the way, so going full screen
 * recentres, and panning (pan()) leaves it. */
void BaseModel::toggle_fullscreen() {
    fullscreen_ = !fullscreen_;
    if (fullscreen_) {
        recentre();
    }
}

int BaseModel::pan_x() const {
    return pan_x_;
}

int BaseModel::pan_y() const {
    return pan_y_;
}

void BaseModel::pan(int dx, int dy) {
    fullscreen_ = false;
    pan_x_ += dx;
    pan_y_ += dy;
}

void BaseModel::recentre() {
    pan_x_ = 0;
    pan_y_ = 0;
}

} // namespace model
