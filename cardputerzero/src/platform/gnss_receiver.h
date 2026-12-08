/*
 * gnss_receiver.h -- the Cap LoRa-1262's GNSS receiver, an ATGM336H
 * (AT6668) speaking NMEA at 115200 8N1 (M5Stack's Cap LoRa-1262 page) on
 * GPIO14/15, the CM0's primary UART: /dev/serial0.
 *
 * The template's UART pattern (.agents/skills/cardputerzero-peripherals,
 * hardware-io-and-system.md): a non-copyable session, a console on the
 * port reported and left alone rather than taken, reads polled off the
 * LVGL thread, closed in teardown. Plain termios rather than
 * libserialport: one fixed port at one speed, and no library the BSP
 * sysroot may not carry.
 *
 * Sentences are parsed by m5tab5/main/nmea.h, the Tab5's parser.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "nmea.h"

namespace platform {

enum class GnssOpenStatus { OK, OCCUPIED_BY_CONSOLE, OPEN_FAILED, UNSUPPORTED };

class GnssReceiver {
public:
    /* Opens `path` and starts reading. An empty path is UNSUPPORTED: the
     * desktop simulator has no receiver unless one is configured. */
    static std::unique_ptr<GnssReceiver> open(const std::string& path, int baud,
                                              GnssOpenStatus& status, std::string& error);
    ~GnssReceiver();

    GnssReceiver(const GnssReceiver&) = delete;
    GnssReceiver& operator=(const GnssReceiver&) = delete;

    /* The fix as last parsed. last_sentence_ms is on now_ms()'s clock. */
    gnss_fix_t snapshot();
    static uint32_t now_ms();

private:
    GnssReceiver() = default;
    void read_loop();

    int fd_{-1};
    std::mutex lock_;
    gnss_fix_t fix_{};
    std::thread worker_;
    std::atomic<bool> quit_{false};
};

const char* describe(GnssOpenStatus status);

} // namespace platform
