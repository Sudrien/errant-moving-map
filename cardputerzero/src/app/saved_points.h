/*
 * saved_points.h -- the Tab5's saved points (m5tab5/main/waypoints.c,
 * built unchanged) kept in a file: the list, one target at a time, and
 * the file read at start and written whole on every change.
 *
 * THE FILE is the Tab5's .aimless.waypoints.dat byte for byte (the
 * original's /waypoints.bin; waypoints.h has its layout), so the same
 * points can be copied from a Tab5's card to here and back:
 *
 *     $XDG_STATE_HOME/errant-map/waypoints.dat
 *     (~/.local/state/errant-map/waypoints.dat), beside lastfix.dat
 *
 * Written to waypoints.dat.new and renamed over the old one, as
 * lastfix.dat is, so a power cut mid-write leaves the old list. The
 * target is not in the file, as on the Tab5: guidance ends with the app.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "waypoints.h"

#include <cstdint>
#include <string>

namespace app {

class SavedPoints {
public:
    /* `state_dir` holds waypoints.dat; read now. */
    explicit SavedPoints(const std::string& state_dir);

    const wp_list_t& list() const { return list_; }
    int count() const { return list_.n; }
    bool full() const { return list_.n >= WP_MAX; }
    int target() const { return wp_target(&list_); }
    const wp_point_t& at(int i) const { return list_.p[i]; }

    /* A point at (lat, lon), named as wp_add() names it; written. The
     * new index, or -1 when the list is full. */
    int add(double lat, double lon, int64_t utc);
    /* Point i removed, the target kept on the same point; written. */
    bool remove(int i);
    /* Point i named `name`, cut to WP_NAME_MAX - 1 bytes; written. False
     * for no such point or an empty name, or when it could not be
     * written (kept for this run, as written() says). */
    bool rename(int i, const std::string& name);
    /* i, or -1 for none; out of range is none. Not written. */
    void set_target(int i);

    /* False when the last change could not be written: kept for this
     * run, gone at the next start -- worth saying on screen. */
    bool written() const { return written_; }

    /* Bumped on every change, for whoever draws the list. */
    uint32_t serial() const { return serial_; }

private:
    void read();
    bool write();

    std::string path_;
    wp_list_t list_{};
    uint32_t serial_{0};
    bool written_{true};
};

} // namespace app
