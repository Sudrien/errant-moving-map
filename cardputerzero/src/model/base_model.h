/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace model {

/* The map, the GPS detail, map downloads, the saved points, and the
 * settings -- each but the map one key from it. */
enum class AppPage {
    Map      = 0,
    Info     = 1,
    Download = 2,
    Points   = 3,
    Settings = 4,
    Licences = 5,   /* from settings, and back to it */
};

class BaseModel {
public:
    const char* app_title() const;

    bool dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    AppPage current_page() const;
    void set_current_page(AppPage page);
    void toggle_page();

    bool labels() const;
    void set_labels(bool on);
    void toggle_labels();

    /* The map over the whole screen, without the title and nav bars. */
    bool fullscreen() const;
    void toggle_fullscreen();

    /* How far the view is panned from the position, in thirds of the
     * map's width and height (the Tab5's edge taps pan a third). Both
     * zero: following. */
    int pan_x() const;
    int pan_y() const;
    void pan(int dx, int dy);
    void recentre();

private:
    bool dark_mode_ = false;
    AppPage current_page_ = AppPage::Map;
    bool labels_ = true;
    bool fullscreen_ = false;
    int pan_x_ = 0;
    int pan_y_ = 0;
};

} // namespace model
