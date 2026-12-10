/*
 * gnss_receiver.h -- the Cap LoRa-1262's GNSS receiver, an ATGM336H
 * (AT6668) speaking NMEA at 115200 8N1 (M5Stack's Cap LoRa-1262 page).
 *
 * Found and opened as M5Stack's own GPS app does it
 * (CardputerZero/Cap-LoRa-1262-GPS, src/gps/linux_serial_backend.cpp and
 * src/hal/ext5v_power.cpp, 0.1.x):
 *   1. a port the kernel console is on (/proc/cmdline or /proc/consoles)
 *      is reported and left alone;
 *   2. the Cap is powered: the board's external 5 V output, the LED-class
 *      /sys/class/leds/ext_5v_out, set to 1 if it was 0 -- without it the
 *      receiver is dark and the port silent -- and put back on close;
 *   3. 150 ms for the receiver to start;
 *   4. /dev/ttyS0 opened read-only, flock()ed and TIOCEXCL, 115200 8N1 raw;
 *   5. whether a receiver is there is then told by what arrives: no bytes,
 *      bytes but no valid sentence, sentences.
 *
 * LINGER. With linger seconds set, the map does not switch the Cap off
 * as it ends but leaves that to a small process forked for it, which
 * waits that long and then writes 0 -- so a map started again meanwhile
 * finds the receiver still running and fixes in seconds, not a cold
 * start's half minute. That map finds the process by its pid file,
 * cancels it (SIGUSR1) and takes the power over as its own. Any other
 * signal to it -- a systemd stop, a logout -- switches the Cap off at
 * once rather than leave it on. Only after a receiver that opened: a
 * failed open puts the power back at once, as before.
 *
 * Unlike that app this does not run as root: the package's udev rule lets
 * the gpio group write ext_5v_out (packaging/60-errant-map-ext5v.rules),
 * and the port is the dialout group's.
 *
 * Sentences are parsed by m5tab5/main/nmea.h, the Tab5's parser.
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

#include "nmea.h"

namespace platform {

enum class GnssOpenStatus { OK, OCCUPIED_BY_CONSOLE, POWER_FAILED, OPEN_FAILED, UNSUPPORTED };

/* What has come from the port, for telling "no receiver" from "no fix". */
struct GnssCounts {
    uint64_t bytes{0};
    uint64_t sentences{0};      /* nmea_parse() took it: checksum good, a type it reads */
    uint64_t rejected{0};       /* a line that was not */
};

/* How long the Cap stays powered after the map ends (above). */
struct GnssLinger {
    int seconds{0};             /* 0: switched off as the map ends */
    std::string pidfile;        /* the waiting process's pid; empty: no linger */
};

class GnssReceiver {
public:
    /* Powers the Cap through `power_path` (empty: leave the power alone),
     * then opens `path` and starts reading. An empty path is UNSUPPORTED:
     * the desktop simulator has no receiver unless one is configured. */
    static std::unique_ptr<GnssReceiver> open(const std::string& path, int baud, const std::string& power_path,
                                              GnssOpenStatus& status, std::string& error,
                                              const GnssLinger& linger = {});
    ~GnssReceiver();

    GnssReceiver(const GnssReceiver&) = delete;
    GnssReceiver& operator=(const GnssReceiver&) = delete;

    /* The fix as last parsed. last_sentence_ms is on now_ms()'s clock. */
    gnss_fix_t snapshot();
    GnssCounts counts();
    static uint32_t now_ms();

    /* The port's own name and the power's state, for the receiver page. */
    const std::string& device() const { return device_; }
    const std::string& power_note() const { return power_note_; }

    /* The linger as the settings page changes it: read as the map ends. */
    void set_linger_seconds(int seconds) { linger_.seconds = seconds > 0 ? seconds : 0; }

private:
    GnssReceiver() = default;
    void read_loop();

    int fd_{-1};
    std::string device_;
    std::string power_path_;
    int power_previous_{0};
    bool power_restore_{false};
    GnssLinger linger_;
    bool running_{false};       /* opened and read: what linger needs */
    std::string power_note_;
    std::mutex lock_;
    gnss_fix_t fix_{};
    GnssCounts counts_{};
    std::thread worker_;
    std::atomic<bool> quit_{false};
};

const char* describe(GnssOpenStatus status);

} // namespace platform
