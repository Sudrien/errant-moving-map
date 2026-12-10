/*
 * map_controller.h -- the moving map's running part: the GNSS receiver
 * read, the map engine fed the position and the view model's choices,
 * and the view model fed the status line and the receiver page. The map
 * screen draws through it (view::MapSource).
 *
 * Also what main/errant.c does around the map on the Tab5: the last good
 * fix kept and shown before the first fix (main/lastfix.c's format), and
 * the palette by the sun (main/sun.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "application_config.h"
#include "base_viewmodel.h"
#include "gnss_receiver.h"
#include "map_engine.h"
#include "map_source.h"
#include "saved_points.h"

#include <ctime>
#include <memory>
#include <string>

namespace app {

class MapController : public view::MapSource {
public:
    /* `state_dir` holds lastfix.dat and waypoints.dat. */
    MapController(viewmodel::BaseViewModel& view_model, const ApplicationConfig& config,
                  const std::string& state_dir);
    ~MapController() override;

    MapController(const MapController&) = delete;
    MapController& operator=(const MapController&) = delete;

    void compose(uint16_t* px, int w, int h, int top) override;
    bool take_dirty() override;

    /* Where a download "around here" is centred: the fix, else the view.
     * False with neither. */
    bool here(double& lat, double& lon) const;

    /* A downloaded archive opened on the running map; with no fix, the
     * map goes to (lat, lon), the middle of what was downloaded. */
    void add_archive(const std::string& path, double lat, double lon);

    /* The saved points (the points page changes them) and what they are
     * measured from: the receiver's latest. */
    SavedPoints& points() { return points_; }
    const gnss_fix_t& fix() const { return fix_; }
    /* Seconds since 1970 for a point's name: the fix's own date and
     * time, else the system clock if it looks set, else 0. */
    int64_t utc_now() const;

    /* The settings page's: the palette following the sun or not (on,
     * it is set from the sun at the next tick), and the Cap's linger. */
    bool auto_night() const { return auto_night_; }
    void set_auto_night(bool on);
    int gnss_linger() const { return gnss_linger_; }
    void set_gnss_linger(int seconds);

private:
    void open_gnss();
    void tick();
    void apply_pan();
    void update_text(const gnss_fix_t& fix);
    void check_sun(const gnss_fix_t& fix);
    void save_lastfix(double lat, double lon);
    bool load_lastfix(double& lat, double& lon);

    static void tick_cb(lv_timer_t* timer);
    static void dark_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void labels_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void pan_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    errant::MapEngine engine_;
    std::unique_ptr<platform::GnssReceiver> gnss_;
    std::string gnss_note_;
    std::string gnss_device_, gnss_power_;
    int gnss_linger_{0};
    int gnss_baud_{115200};
    platform::GnssOpenStatus gnss_status_{platform::GnssOpenStatus::UNSUPPORTED};
    uint32_t gnss_opened_ms_{0};
    platform::GnssCounts counts_{};
    std::string lastfix_path_;
    std::string linger_pidfile_;    /* state_dir/gnss-linger.pid */
    SavedPoints points_;
    uint32_t points_drawn_{0};      /* points_.serial() last composed */
    bool auto_night_;

    gnss_fix_t fix_{};
    errant::Marker marker_{};
    bool marker_moved_{false};
    lv_timer_t* timer_{nullptr};
    lv_observer_t* observers_[3]{};

    std::time_t last_save_{0};
    bool saved_once_{false};
    std::time_t last_sun_{0};
    int sun_up_{-1};                /* -1 unknown; the palette changes on a crossing */
};

} // namespace app
