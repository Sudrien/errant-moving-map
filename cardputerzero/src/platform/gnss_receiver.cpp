/*
 * gnss_receiver.cpp -- see gnss_receiver.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "gnss_receiver.h"

#include <chrono>
#include <cstring>
#include <fstream>

#if !defined(_WIN32)
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace platform {

const char* describe(GnssOpenStatus status) {
    switch (status) {
        case GnssOpenStatus::OK: return "ok";
        case GnssOpenStatus::OCCUPIED_BY_CONSOLE: return "port is the serial console";
        case GnssOpenStatus::OPEN_FAILED: return "could not open the port";
        case GnssOpenStatus::UNSUPPORTED: return "no receiver";
    }
    return "?";
}

uint32_t GnssReceiver::now_ms() {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

gnss_fix_t GnssReceiver::snapshot() {
    std::lock_guard<std::mutex> g(lock_);
    return fix_;
}

#if defined(_WIN32)

std::unique_ptr<GnssReceiver> GnssReceiver::open(const std::string&, int, GnssOpenStatus& status,
                                                 std::string& error) {
    status = GnssOpenStatus::UNSUPPORTED;
    error = "serial ports are not read on Windows";
    return nullptr;
}

GnssReceiver::~GnssReceiver() = default;
void GnssReceiver::read_loop() {}

#else

namespace {

/* Whether the kernel's console is on this port: /proc/cmdline's
 * console=ttyAMA0,115200 or console=serial0,... (the Pi's default image
 * has one). Taking it would fight getty for every byte. */
bool is_console(const std::string& path) {
    std::ifstream in("/proc/cmdline");
    std::string cmdline;
    std::getline(in, cmdline);
    char real[PATH_MAX];
    const std::string resolved = realpath(path.c_str(), real) ? real : path;
    size_t pos = 0;
    while ((pos = cmdline.find("console=", pos)) != std::string::npos) {
        pos += 8;
        const auto end = cmdline.find_first_of(", ", pos);
        const std::string dev = "/dev/" + cmdline.substr(pos, end - pos);
        char r2[PATH_MAX];
        const std::string dev_real = realpath(dev.c_str(), r2) ? r2 : dev;
        if (dev == path || dev_real == resolved) return true;
    }
    return false;
}

speed_t to_speed(int baud) {
    switch (baud) {
        case 9600: return B9600;
        case 38400: return B38400;
        case 57600: return B57600;
        case 230400: return B230400;
        case 460800: return B460800;
        default: return B115200;
    }
}

} // namespace

std::unique_ptr<GnssReceiver> GnssReceiver::open(const std::string& path, int baud,
                                                 GnssOpenStatus& status, std::string& error) {
    error.clear();
    if (path.empty()) {
        status = GnssOpenStatus::UNSUPPORTED;
        error = "no GNSS port configured";
        return nullptr;
    }
    if (is_console(path)) {
        status = GnssOpenStatus::OCCUPIED_BY_CONSOLE;
        error = path + " is the kernel console (console= in cmdline.txt)";
        return nullptr;
    }
    const int fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        status = GnssOpenStatus::OPEN_FAILED;
        error = path + ": " + std::strerror(errno);
        return nullptr;
    }
    termios t{};
    if (tcgetattr(fd, &t) == 0) {
        cfmakeraw(&t);
        cfsetispeed(&t, to_speed(baud));
        cfsetospeed(&t, to_speed(baud));
        t.c_cflag |= CLOCAL | CREAD;
        t.c_cflag &= ~(CRTSCTS | CSTOPB | PARENB);
        tcsetattr(fd, TCSANOW, &t);
    }
    tcflush(fd, TCIFLUSH);

    std::unique_ptr<GnssReceiver> r(new GnssReceiver());
    r->fd_ = fd;
    gnss_fix_init(&r->fix_);
    r->worker_ = std::thread([p = r.get()] { p->read_loop(); });
    status = GnssOpenStatus::OK;
    return r;
}

GnssReceiver::~GnssReceiver() {
    quit_ = true;
    if (worker_.joinable()) worker_.join();
    if (fd_ >= 0) ::close(fd_);
}

void GnssReceiver::read_loop() {
    char line[128];
    size_t len = 0;
    char buf[512];
    while (!quit_) {
        pollfd pf{fd_, POLLIN, 0};
        if (poll(&pf, 1, 200) <= 0) continue;
        const ssize_t n = ::read(fd_, buf, sizeof(buf));
        if (n <= 0) continue;
        for (ssize_t i = 0; i < n; ++i) {
            const char c = buf[i];
            if (c == '$') len = 0;
            if (c == '\r' || c == '\n') {
                if (len) {
                    line[len] = 0;
                    std::lock_guard<std::mutex> g(lock_);
                    nmea_parse(line, &fix_, now_ms());
                }
                len = 0;
            } else if (len < sizeof(line) - 1) {
                line[len++] = c;
            } else {
                len = 0;        /* no sentence is this long: noise */
            }
        }
    }
}

#endif

} // namespace platform
