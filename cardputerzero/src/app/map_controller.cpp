/*
 * map_controller.cpp -- see map_controller.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "map_controller.h"

#include "logger.h"
#include "theme.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "lastfix.h"
#include "sun.h"

namespace app {
namespace {

/* src: chosen. Often enough that a 1 Hz fix is followed within a frame
 * or two of the map screen's own refresh. */
constexpr uint32_t kTickMs = 200;

/* src: main/errant.c's half-hourly lastfix save, as the original's. */
constexpr std::time_t kLastfixEverySec = 30 * 60;

/* src: CardputerZero/Cap-LoRa-1262-GPS gps_model.cpp kStaleAfterMs: data
 * older than this is stale; and no bytes this long after opening is no
 * receiver. */
constexpr uint32_t kStaleMs = 3000;

/* src: chosen. A receiver that could not be opened -- the Cap's power
 * not yet writable, the port held by another program -- is tried again
 * this often (the GPS app retries on Enter). Not for a console port,
 * which needs a reboot to change. */
constexpr uint32_t kReopenMs = 10000;

std::string expand_home(const std::string& path) {
    if (path.size() >= 1 && path[0] == '~') {
        if (const char* home = std::getenv("HOME")) {
            return std::string(home) + path.substr(1);
        }
    }
    return path;
}

} // namespace

MapController::MapController(viewmodel::BaseViewModel& view_model, const ApplicationConfig& config,
                             const std::string& state_dir)
    : view_model_(view_model),
      lastfix_path_((std::filesystem::path(state_dir) / "lastfix.dat").string()),
      auto_night_(config.auto_night) {
    gnss_fix_init(&fix_);

    auto maps = config.maps;
    if (maps.empty()) {
        maps.push_back("~/maps");
    }
    for (const auto& m : maps) {
        const auto path = expand_home(m);
        const int n = engine_.add_path(path);
        LOG_INFO("maps: {} -> {} archive(s)", path, n);
    }

    /* Before the first fix: where the last good one was, else the middle
     * of the archives -- no marker either way. */
    double lat = 0, lon = 0;
    if (load_lastfix(lat, lon) || engine_.archives_centre(lat, lon)) {
        engine_.follow(lat, lon);
    }
    engine_.set_dark(view_model_.is_dark_mode());
    engine_.set_labels(view_model_.labels());
    engine_.start();

    gnss_device_ = config.gnss_device;
    gnss_baud_ = config.gnss_baud;
    gnss_power_ = config.gnss_power;
    open_gnss();

    observers_[0] = lv_subject_add_observer(view_model_.dark_mode_subject(), dark_cb, this);
    observers_[1] = lv_subject_add_observer(view_model_.labels_subject(), labels_cb, this);
    observers_[2] = lv_subject_add_observer(view_model_.pan_subject(), pan_cb, this);
    timer_ = lv_timer_create(tick_cb, kTickMs, this);
    tick();
}

MapController::~MapController() {
    if (timer_) {
        lv_timer_delete(timer_);
    }
    for (auto* o : observers_) {
        if (o) {
            lv_observer_remove(o);
        }
    }
    gnss_.reset();
    engine_.stop();
    if (gnss_coarse(&fix_)) {
        save_lastfix(fix_.lat, fix_.lon);
    }
}

void MapController::compose(uint16_t* px, int w, int h, int top) {
    /* The pan is in thirds of what is on screen, which full screen
     * changes: kept in step here, where the size is known. */
    const int dx = view_model_.pan_x() * w / 3, dy = view_model_.pan_y() * h / 3;
    engine_.set_pan_px(dx, dy);
    engine_.compose(px, w, h, top, marker_);
}

bool MapController::here(double& lat, double& lon) const {
    if (gnss_coarse(&fix_)) {
        lat = fix_.lat;
        lon = fix_.lon;
        return true;
    }
    return engine_.centre(lat, lon);
}

void MapController::add_archive(const std::string& path, double lat, double lon) {
    const int n = engine_.add_path(path);
    LOG_INFO("maps: {} downloaded, {} opened", path, n);
    if (n && !gnss_coarse(&fix_)) {
        view_model_.recentre();
        engine_.follow(lat, lon);
    }
    update_text(fix_);
}

bool MapController::take_dirty() {
    const bool moved = marker_moved_;
    marker_moved_ = false;
    return engine_.take_dirty() || moved;
}

void MapController::open_gnss() {
    std::string error;
    gnss_opened_ms_ = platform::GnssReceiver::now_ms();
    gnss_ = platform::GnssReceiver::open(gnss_device_, gnss_baud_, gnss_power_, gnss_status_, error);
    if (gnss_) {
        LOG_INFO("gnss: {} at {}, Cap power {}", gnss_device_, gnss_baud_, gnss_->power_note());
        gnss_note_ = gnss_device_ + ", power " + gnss_->power_note();
    } else {
        LOG_WARN("gnss: {} ({})", platform::describe(gnss_status_), error);
        gnss_note_ = error.empty() ? platform::describe(gnss_status_) : error;
    }
}

void MapController::tick() {
    if (gnss_) {
        fix_ = gnss_->snapshot();
        counts_ = gnss_->counts();
    } else if ((gnss_status_ == platform::GnssOpenStatus::POWER_FAILED ||
                gnss_status_ == platform::GnssOpenStatus::OPEN_FAILED) &&
               platform::GnssReceiver::now_ms() - gnss_opened_ms_ >= kReopenMs) {
        open_gnss();
    }
    const bool has = gnss_coarse(&fix_);
    errant::Marker m;
    m.show = has;
    m.fine = gnss_fine(&fix_);
    m.lat = fix_.lat;
    m.lon = fix_.lon;
    m.speed_kmh = fix_.speed_kmh;
    m.course = fix_.course;
    if (m.show != marker_.show || m.fine != marker_.fine || m.lat != marker_.lat ||
        m.lon != marker_.lon || m.course != marker_.course || m.speed_kmh != marker_.speed_kmh) {
        marker_ = m;
        marker_moved_ = true;
        if (has) {
            engine_.follow(fix_.lat, fix_.lon);
        }
    }

    const std::time_t now = std::time(nullptr);
    if (gnss_fine(&fix_) && (!saved_once_ || now - last_save_ >= kLastfixEverySec)) {
        save_lastfix(fix_.lat, fix_.lon);
        last_save_ = now;
        saved_once_ = true;
    }
    if (auto_night_ && now - last_sun_ >= 60) {
        check_sun(fix_);
        last_sun_ = now;
    }
    update_text(fix_);
}

void MapController::update_text(const gnss_fix_t& fix) {
    char line[96];
    viewmodel::FixState state;
    // Told apart as the GPS app tells them: no receiver opened; nothing
    // arriving ("No GPS data received"); bytes but no sentence it reads
    // ("Waiting for valid NMEA data"); sentences that stopped (stale).
    const uint32_t now = platform::GnssReceiver::now_ms();
    const char* trouble = nullptr;
    if (!gnss_) {
        switch (gnss_status_) {
            case platform::GnssOpenStatus::OCCUPIED_BY_CONSOLE: trouble = "NO GNSS: PORT IS THE CONSOLE"; break;
            case platform::GnssOpenStatus::POWER_FAILED: trouble = "NO GNSS: CAP NOT POWERED"; break;
            case platform::GnssOpenStatus::OPEN_FAILED: trouble = "NO GNSS: PORT NOT OPENED"; break;
            default: trouble = "NO GNSS RECEIVER"; break;
        }
    } else if (counts_.bytes == 0) {
        trouble = now - gnss_opened_ms_ > kStaleMs ? "NO GNSS DATA: IS THE CAP ON?" : "STARTING GNSS...";
    } else if (counts_.sentences == 0) {
        trouble = "GNSS: NO VALID NMEA YET";
    } else if (fix.last_sentence_ms == 0 || now - fix.last_sentence_ms > kStaleMs) {
        trouble = "GNSS DATA STALE";
    }
    if (trouble) {
        std::snprintf(line, sizeof(line), "%s%s", trouble, engine_.archive_count() ? "" : "  NO MAPS: M");
        state = viewmodel::FixState::NoData;
    } else if (!gnss_coarse(&fix)) {
        std::snprintf(line, sizeof(line), "WAITING FOR FIX  %d sat", fix.sats);
        state = viewmodel::FixState::Waiting;
    } else {
        const char* u = fix.utc;
        const size_t n = std::strlen(u);
        std::snprintf(line, sizeof(line), "%.5f %.5f  %d sat  %.1f  %.0f km/h  %.2s:%.2s:%.2sZ",
                      fix.lat, fix.lon, fix.sats, fix.hdop, fix.speed_kmh,
                      u, n >= 4 ? u + 2 : "", n >= 6 ? u + 4 : "");
        state = gnss_fine(&fix) ? viewmodel::FixState::Fine : viewmodel::FixState::Coarse;
    }
    if (view_model_.panned()) {
        std::strncat(line, "  PAN", sizeof(line) - std::strlen(line) - 1);
    }
    view_model_.set_status(line, state);

    char info[512];
    int len = std::snprintf(info, sizeof(info),
        "Receiver  %s   Maps  %d\n"
        "Data  %llu bytes, %llu sentences, %llu rejected\n"
        "Fix  %s, %s  HDOP %.2f\n"
        "Position  %.6f, %.6f  alt %.0f m\n"
        "Speed  %.1f km/h  course %.0f\n"
        "UTC  %s  %s\n",
        gnss_note_.c_str(), engine_.archive_count(),
        static_cast<unsigned long long>(counts_.bytes), static_cast<unsigned long long>(counts_.sentences),
        static_cast<unsigned long long>(counts_.rejected),
        fix.status == 'A' ? "valid" : "none",
        fix.mode == 3 ? "3D" : fix.mode == 2 ? "2D" : "no fix", fix.hdop,
        fix.lat, fix.lon, fix.altitude, fix.speed_kmh, fix.course,
        fix.utc[0] ? fix.utc : "-", fix.date[0] ? fix.date : "");
    for (const auto& c : fix.cons) {
        if (len < 0 || len >= static_cast<int>(sizeof(info))) {
            break;
        }
        len += std::snprintf(info + len, sizeof(info) - len, "%s %d in view, SNR %d-%d   ",
                             c.name ? c.name : "?", c.visible, c.worst_snr, c.best_snr);
    }
    view_model_.set_info(info);
}

/* main/errant.c's auto palette without its dimming: on a sunrise or a
 * sunset crossing, day or night; between crossings a choice made with
 * key 6 stands. */
void MapController::check_sun(const gnss_fix_t& fix) {
    if (!gnss_coarse(&fix)) {
        return;
    }
    int y, mo, d;
    double now_min;
    if (!sun_from_nmea(fix.date, fix.utc, &y, &mo, &d, &now_min)) {
        return;
    }
    sun_day_t sd;
    sun_day(fix.lat, fix.lon, y, mo, d, &sd);
    const int up = sun_up(&sd, now_min) ? 1 : 0;
    if (up != sun_up_) {
        sun_up_ = up;
        if (view_model_.is_dark_mode() == static_cast<bool>(up)) {
            LOG_INFO("palette: {} by the sun", up ? "day" : "night");
            view_model_.set_dark_mode(!up);
        }
    }
}

void MapController::save_lastfix(double lat, double lon) {
    uint8_t buf[LASTFIX_BYTES];
    lastfix_encode(lat, lon, static_cast<int64_t>(std::time(nullptr)), buf);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(lastfix_path_).parent_path(), ec);
    const std::string tmp = lastfix_path_ + ".new";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(buf), sizeof(buf));
        if (!out) {
            return;
        }
    }
    std::filesystem::rename(tmp, lastfix_path_, ec);
}

bool MapController::load_lastfix(double& lat, double& lon) {
    std::ifstream in(lastfix_path_, std::ios::binary);
    uint8_t buf[64];
    in.read(reinterpret_cast<char*>(buf), sizeof(buf));
    return lastfix_decode(buf, static_cast<size_t>(in.gcount()), &lat, &lon);
}

void MapController::apply_pan() {
    /* compose() puts the pan into the engine; a repaint is all it needs. */
    marker_moved_ = true;
    update_text(fix_);
}

void MapController::tick_cb(lv_timer_t* timer) {
    if (auto* self = static_cast<MapController*>(lv_timer_get_user_data(timer))) {
        self->tick();
    }
}

void MapController::dark_cb(lv_observer_t* observer, lv_subject_t* subject) {
    if (auto* self = static_cast<MapController*>(lv_observer_get_user_data(observer))) {
        self->engine_.set_dark(lv_subject_get_int(subject) != 0);
    }
}

void MapController::labels_cb(lv_observer_t* observer, lv_subject_t* subject) {
    if (auto* self = static_cast<MapController*>(lv_observer_get_user_data(observer))) {
        self->engine_.set_labels(lv_subject_get_int(subject) != 0);
    }
}

void MapController::pan_cb(lv_observer_t* observer, lv_subject_t* subject) {
    LV_UNUSED(subject);
    if (auto* self = static_cast<MapController*>(lv_observer_get_user_data(observer))) {
        self->apply_pan();
    }
}

} // namespace app
