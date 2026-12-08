/*
 * gnss_receiver.cpp -- see gnss_receiver.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "gnss_receiver.h"

extern "C" {
#include "i18n.h"     /* N_(): the power notes are translated where they are shown */
}

#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

#if !defined(_WIN32)
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace platform {

const char* describe(GnssOpenStatus status) {
    switch (status) {
        case GnssOpenStatus::OK: return "ok";
        case GnssOpenStatus::OCCUPIED_BY_CONSOLE: return "port is the serial console";
        case GnssOpenStatus::POWER_FAILED: return "could not power the Cap";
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

GnssCounts GnssReceiver::counts() {
    std::lock_guard<std::mutex> g(lock_);
    return counts_;
}

#if defined(_WIN32)

std::unique_ptr<GnssReceiver> GnssReceiver::open(const std::string&, int, const std::string&,
                                                 GnssOpenStatus& status, std::string& error) {
    status = GnssOpenStatus::UNSUPPORTED;
    error = "serial ports are not read on Windows";
    return nullptr;
}

GnssReceiver::~GnssReceiver() = default;
void GnssReceiver::read_loop() {}

#else

namespace {

/* src: CardputerZero/Cap-LoRa-1262-GPS linux_serial_backend.cpp: the
 * sleep between powering the Cap and opening its port. */
constexpr int kPowerSettleMs = 150;

std::string read_text(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string base_name(const std::string& path) {
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string resolved(const std::string& path) {
    char real[PATH_MAX];
    return realpath(path.c_str(), real) ? real : path;
}

/* Whether the kernel console is on this port: console= in /proc/cmdline
 * (by its name, its real name, or serial0), or the port among
 * /proc/consoles -- as the GPS app checks. Taking it would fight getty
 * for every byte. */
bool is_console(const std::string& path) {
    const std::string name = base_name(path), real = base_name(resolved(path));
    const std::string cmdline = read_text("/proc/cmdline");
    size_t pos = 0;
    while ((pos = cmdline.find("console=", pos)) != std::string::npos) {
        pos += 8;
        const auto end = cmdline.find_first_of(", \n", pos);
        const std::string dev = cmdline.substr(pos, end - pos);
        if (dev == name || dev == real || base_name(resolved("/dev/" + dev)) == real) return true;
    }
    std::istringstream consoles(read_text("/proc/consoles"));
    std::string line;
    while (std::getline(consoles, line)) {
        const std::string first = line.substr(0, line.find(' '));
        if (first == name || first == real) return true;
    }
    return false;
}

bool read_int(const std::string& path, int& v, std::string& err) {
    std::ifstream in(path);
    if (!in) {
        err = path + ": " + std::strerror(errno);
        return false;
    }
    if (!(in >> v)) {
        err = path + ": not a number";
        return false;
    }
    return true;
}

bool write_int(const std::string& path, int v, std::string& err) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        err = path + ": " + std::strerror(errno);
        return false;
    }
    const std::string text = std::to_string(v) + "\n";
    const ssize_t n = ::write(fd, text.data(), text.size());
    const int e = errno;
    ::close(fd);
    if (n != static_cast<ssize_t>(text.size())) {
        err = path + ": " + std::strerror(e);
        return false;
    }
    return true;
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

std::unique_ptr<GnssReceiver> GnssReceiver::open(const std::string& path, int baud, const std::string& power_path,
                                                 GnssOpenStatus& status, std::string& error) {
    error.clear();
    if (path.empty()) {
        status = GnssOpenStatus::UNSUPPORTED;
        error = "no GNSS port configured";
        return nullptr;
    }
    if (is_console(path)) {
        status = GnssOpenStatus::OCCUPIED_BY_CONSOLE;
        error = path + " is the serial console: turn serial login off (raspi-config)";
        return nullptr;
    }

    std::unique_ptr<GnssReceiver> r(new GnssReceiver());
    r->device_ = path;
    gnss_fix_init(&r->fix_);

    // The Cap's power: on if it was off, put back as it was on close. An
    // EXT5V already on is the system's, and left on.
    if (!power_path.empty()) {
        std::string err;
        int now = 0;
        if (!read_int(power_path, now, err)) {
            status = GnssOpenStatus::POWER_FAILED;
            error = "no Cap power switch (" + err + ")";
            return nullptr;
        }
        if (now <= 0) {
            if (!write_int(power_path, 1, err)) {
                status = GnssOpenStatus::POWER_FAILED;
                error = "cannot switch the Cap on (" + err +
                        "): reinstall the package, or log in again for the gpio group";
                return nullptr;
            }
            r->power_path_ = power_path;
            r->power_previous_ = now;
            r->power_restore_ = true;
            r->power_note_ = N_("switched on");
        } else {
            r->power_note_ = N_("already on");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kPowerSettleMs));
    } else {
        r->power_note_ = N_("not managed");
    }

    const int fd = ::open(path.c_str(), O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        status = GnssOpenStatus::OPEN_FAILED;
        error = path + ": " + std::strerror(errno);
        return nullptr;     /* ~GnssReceiver puts the power back */
    }
    r->fd_ = fd;
    // One reader: another program on the port (the GPS app, gpsd) would
    // take half the bytes each.
    if (::flock(fd, LOCK_EX | LOCK_NB) < 0 || ::ioctl(fd, TIOCEXCL) < 0) {
        status = GnssOpenStatus::OPEN_FAILED;
        error = path + " is in use by another program (" + std::strerror(errno) + ")";
        return nullptr;
    }
    termios t{};
    if (tcgetattr(fd, &t) == 0) {
        cfmakeraw(&t);
        cfsetispeed(&t, to_speed(baud));
        cfsetospeed(&t, to_speed(baud));
        t.c_cflag |= CLOCAL | CREAD | CS8;
        t.c_cflag &= ~(CRTSCTS | CSTOPB | PARENB);
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(fd, TCSANOW, &t);
    }
    tcflush(fd, TCIFLUSH);

    r->worker_ = std::thread([p = r.get()] { p->read_loop(); });
    status = GnssOpenStatus::OK;
    return r;
}

GnssReceiver::~GnssReceiver() {
    quit_ = true;
    if (worker_.joinable()) worker_.join();
    if (fd_ >= 0) {
        ::flock(fd_, LOCK_UN);
        ::close(fd_);
    }
    if (power_restore_) {
        std::string err;
        write_int(power_path_, power_previous_, err);
    }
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
        std::lock_guard<std::mutex> g(lock_);
        counts_.bytes += static_cast<uint64_t>(n);
        for (ssize_t i = 0; i < n; ++i) {
            const char c = buf[i];
            if (c == '$') len = 0;
            if (c == '\r' || c == '\n') {
                if (len) {
                    line[len] = 0;
                    if (nmea_parse(line, &fix_, now_ms())) ++counts_.sentences;
                    else ++counts_.rejected;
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
