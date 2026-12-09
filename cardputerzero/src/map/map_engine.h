/*
 * map_engine.h -- the Tab5's map pipeline behind one C++ class, for the
 * CardputerZero app: the archives, the grid around the position, a render
 * thread, and the window of it composed into an RGB565 buffer with the
 * labels and the marker drawn on.
 *
 * No LVGL here: the view puts the buffer in an lv_image, and
 * errant_map_check draws it to a file. The pipeline is m5tab5/'s, built
 * unchanged -- mapcore and main/'s maptile, maplabel, mapset and mapview,
 * which `make -C m5tab5/test` already builds on a PC.
 *
 * Thread use: everything here is called from the LVGL thread except the
 * render worker, which start() runs; one mutex is held around the view
 * by both, and the draw itself runs outside it (mapview_take()).
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace errant {

struct Marker {
    bool   show{false};
    bool   fine{false};         /* a good 3D fix: blue, else grey */
    double lat{0}, lon{0};
    double speed_kmh{0}, course{0};
};

/* A saved point on the map (m5tab5/main/waypoints.h): a pin with its
 * name over it, orange and ringed when it is the one being guided to. */
struct Pin {
    double      lat{0}, lon{0};
    std::string name;
    bool        target{false};
};

class MapEngine {
public:
    MapEngine();
    ~MapEngine();

    MapEngine(const MapEngine&) = delete;
    MapEngine& operator=(const MapEngine&) = delete;

    /* A .pmtiles file, or a directory of them. Returns how many opened.
     * Safe while the render thread runs (a download landing): the render
     * is held off the archives while one is added, and every tile with no
     * data is drawn again. */
    int  add_path(const std::string& path);
    int  archive_count() const;

    /* The middle of the archives' bounds, for a first view with no fix. */
    bool archives_centre(double& lat, double& lon) const;

    void start();
    void stop();

    /* Follow a position; the pan, in pixels, is added on top. */
    void follow(double lat, double lon);
    void set_pan_px(int dx, int dy);
    bool placed() const;
    /* Where the view is centred, pan included; false until placed. */
    bool centre(double& lat, double& lon) const;

    void set_dark(bool dark);   /* the palette changes between tiles */
    void set_labels(bool on);

    /* True once since the last call if anything on the map changed. */
    bool take_dirty();
    int  pending();

    /* The w x h window into px (stride w): map, labels clear of the top
     * `top` rows (a status strip over it), the saved points' pins, the
     * arrow to the target from the marker, then the marker. */
    void compose(uint16_t* px, int w, int h, int top, const Marker& marker,
                 const std::vector<Pin>& pins = {});

    /* Every queued tile drawn now, on this thread -- for the check tool,
     * with start() not called. */
    void render_all();

    struct Impl;                /* public only so the C draw callback can name it */

private:
    std::unique_ptr<Impl> impl_;
    void render_loop();
    void recentre_locked();
};

} // namespace errant
