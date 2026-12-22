/*
 * input_check.cpp -- linux_input.cpp as the board has it: which devices are taken,
 * that they come and go, and what goes on while held. Defeatist Music
 * Player's: the devices are pipes in a folder; what they say of themselves by
 * ioctl, and that one has been unplugged, is made up here.
 *
 * SPDX-License-Identifier: MIT
 */
#include "linux_input.h"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/input.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "lvgl.h"

namespace fs = std::filesystem;

namespace {

struct Fake {
    uint16_t bus;
    std::vector<int> keys;
    bool unplugged = false;
    int fd = -1;
};
std::map<std::string, Fake> fakes;
const fs::path dir = APP_KEY_INPUT_DIR;
std::vector<std::pair<uint32_t, bool>> seen;      /* the key, down */
int failed;
bool going_on = true;

#define CHECK(x, what) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, what); failed++; } } while (0)

Fake* fake_of(int fd) {
    char path[512];
    const ssize_t n = readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), path, sizeof(path));
    if (n <= 0) return nullptr;
    const auto it = fakes.find(fs::path(std::string(path, static_cast<size_t>(n))).filename().string());
    return it == fakes.end() ? nullptr : &it->second;
}

void plug(const std::string& name, uint16_t bus, std::vector<int> keys) {
    fakes[name] = {bus, std::move(keys)};
    mkfifo((dir / name).c_str(), 0600);
    fakes[name].fd = open((dir / name).c_str(), O_RDWR | O_NONBLOCK);
}

void run(uint32_t ms) {
    for (const uint32_t t = lv_tick_get(); lv_tick_elaps(t) < ms; usleep(2000)) lv_timer_handler();
}

void send(const std::string& name, int code, int value) {
    input_event e{};
    e.type = EV_KEY;
    e.code = static_cast<uint16_t>(code);
    e.value = value;
    if (write(fakes[name].fd, &e, sizeof(e)) != sizeof(e)) failed++;
}

/* Down and up at once, before a look at either; the key it came as. */
uint32_t press(const std::string& name, int code) {
    seen.clear();
    send(name, code, 1);
    send(name, code, 0);
    run(100);
    if (seen.empty()) return 0;
    CHECK(seen.size() == 2 && seen[0].second && !seen[1].second && seen[0].first == seen[1].first, "not one press and its release");
    return seen[0].first;
}

int keypads() {
    int n = 0;
    for (auto* i = lv_indev_get_next(nullptr); i; i = lv_indev_get_next(i)) n++;
    return n;
}

/* Down for that long; how often it was pressed. */
int hold(const std::string& name, int code, uint32_t ms) {
    seen.clear();
    send(name, code, 1);
    run(ms);
    send(name, code, 0);
    run(100);
    CHECK(!seen.empty() && !seen.back().second, "its release");
    return static_cast<int>(seen.size()) - 1;
}

} // namespace

extern "C" {
ssize_t __real_read(int fd, void* p, size_t n);
int __wrap_ioctl(int fd, unsigned long request, ...) {
    va_list a;
    va_start(a, request);
    void* out = va_arg(a, void*);
    va_end(a);
    const Fake* f = fake_of(fd);
    if (!f) return errno = ENOTTY, -1;
    if (request == EVIOCGID) {
        static_cast<input_id*>(out)->bustype = f->bus;
        return 0;
    }
    for (const int k : f->keys) static_cast<unsigned long*>(out)[k / (8 * sizeof(long))] |= 1UL << (k % (8 * sizeof(long)));
    return 0;
}
ssize_t __wrap_read(int fd, void* p, size_t n) {
    const Fake* f = fake_of(fd);
    if (f && f->unplugged) return errno = ENODEV, -1;
    return __real_read(fd, p, n);
}
}

int main() {
    fs::remove_all(dir);
    fs::create_directories(dir);
    lv_init();
    lv_tick_set_cb([]() -> uint32_t {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC, &t);
        return static_cast<uint32_t>(t.tv_sec * 1000 + t.tv_nsec / 1000000);
    });
    platform::set_global_key_listener([](uint32_t k, const char*, bool held, void*) {
        if (!held) seen.emplace_back(k, true);
        return true;
    }, nullptr);
    platform::set_key_release_listener([](uint32_t k, const char*, void*) { seen.emplace_back(k, false); }, nullptr);
    platform::set_repeat_filter([](uint32_t k, void*) { return going_on && k == LV_KEY_DOWN; }, nullptr);

    plug("event0", BUS_I2C, {KEY_ESC, KEY_Z, KEY_DOWN});
    plug("event1", BUS_HOST, {KEY_POWER});
    static uint8_t pixels[320 * 4 * 10];
    lv_display_t* d = lv_display_create(320, 170);      /* nothing is read without one */
    lv_display_set_buffers(d, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, [](lv_display_t* of, const lv_area_t*, uint8_t*) { lv_display_flush_ready(of); });
    platform::init_key_input(d);
    CHECK(keypads() == 1, "the board's keyboard alone is for us");
    CHECK(press("event0", KEY_Z) == 'z', "a letter");

    /* Held: the board sends a press and a release, and nothing between. */
    CHECK(hold("event0", KEY_DOWN, 300) == 1, "a tap is one step");
    const int steps = hold("event0", KEY_DOWN, 1100);
    CHECK(steps >= 6 && steps <= 14, "held, it goes on");
    const int bright = hold("event0", KEY_BRIGHTNESSUP, 1100);
    CHECK(bright >= 6 && bright <= 14, "the brightness goes on");
    CHECK(hold("event0", KEY_Z, 1100) == 1, "what the page does not name does not");
    going_on = false;
    CHECK(hold("event0", KEY_DOWN, 1100) == 1, "nor what it says no to");
    going_on = true;
    seen.clear();
    send("event0", KEY_DOWN, 1);
    run(100);
    going_on = false;                                   /* the page changes under the key */
    run(900);
    going_on = true;
    run(300);
    send("event0", KEY_DOWN, 0);
    run(100);
    CHECK(seen.size() == 2, "a page changed under a key ends it");

    /* Plugged in later. */
    plug("event3", BUS_USB, {KEY_ESC, KEY_Z, KEY_DOWN});
    plug("event4", BUS_USB, {BTN_LEFT, BTN_RIGHT});
    run(400);
    CHECK(keypads() == 2, "a USB keyboard is taken, a mouse is not");
    CHECK(press("event3", KEY_Z) == 'z', "its letter");
    seen.clear();                                       /* it repeats by itself: not twice over */
    send("event3", KEY_DOWN, 1);
    for (int i = 0; i < 20; i++) {
        run(20);
        send("event3", KEY_DOWN, 2);
    }
    send("event3", KEY_DOWN, 0);
    run(100);
    CHECK(seen.size() == 2, "a keyboard's own repeats are left out");

    /* Shift let go of first: the key lets go as what it was. */
    seen.clear();
    send("event0", KEY_LEFTSHIFT, 1);
    send("event0", KEY_Z, 1);
    run(100);
    send("event0", KEY_LEFTSHIFT, 0);
    send("event0", KEY_Z, 0);
    run(100);
    CHECK(seen.size() == 2 && seen[0].first == 'Z' && seen[1].first == 'Z' && !seen[1].second, "Shift let go of first");

    /* Unplugged with a key down: released, once. */
    seen.clear();
    send("event3", KEY_Z, 1);
    run(100);
    fakes["event3"].unplugged = true;
    run(400);
    CHECK(keypads() == 1, "an unplugged keyboard is let go");
    CHECK(seen.size() == 2 && !seen[1].second && seen[1].first == 'z', "its key is released");
    close(fakes["event3"].fd);
    fs::remove(dir / "event3");
    CHECK(press("event0", KEY_Z) == 'z', "the board's after that");

    /* Another by the same name. */
    plug("event3", BUS_USB, {KEY_ESC, KEY_Z});
    run(400);
    CHECK(keypads() == 2 && press("event3", KEY_Z) == 'z', "plugged in again");

    /* udev's leave to read comes after the device. */
    if (geteuid() != 0) {
        mode_t mask = umask(0);
        fakes["event5"] = {BUS_USB, {KEY_ESC, KEY_Z}};
        mkfifo((dir / "event5").c_str(), 0);
        run(400);
        CHECK(keypads() == 2, "one that may not be read");
        chmod((dir / "event5").c_str(), 0600);
        run(400);
        CHECK(keypads() == 3, "one that may be, now");
        umask(mask);
    }
    fs::remove_all(dir);
    std::printf(failed ? "input: %d failed\n" : "input: ok\n", failed);
    return failed ? 1 : 0;
}
