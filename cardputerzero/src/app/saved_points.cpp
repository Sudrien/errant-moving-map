/*
 * saved_points.cpp -- see saved_points.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "saved_points.h"

#include "logger.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace app {

SavedPoints::SavedPoints(const std::string& state_dir)
    : path_((std::filesystem::path(state_dir) / "waypoints.dat").string()) {
    read();
}

void SavedPoints::read() {
    wp_init(&list_);
    std::ifstream in(path_, std::ios::binary);
    if (!in) {
        return;
    }
    uint8_t buf[WP_FILE_MAX];
    in.read(reinterpret_cast<char*>(buf), sizeof(buf));
    const int n = wp_load(&list_, buf, static_cast<size_t>(in.gcount()));
    LOG_INFO("saved points: {} from {}", n, path_);
}

bool SavedPoints::write() {
    uint8_t buf[WP_FILE_MAX];
    const size_t n = wp_save(&list_, buf, sizeof(buf));
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path_).parent_path(), ec);
    const std::string tmp = path_ + ".new";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(buf), static_cast<std::streamsize>(n));
        out.flush();
        if (!out) {
            LOG_WARN("saved points: cannot write {}", tmp);
            written_ = false;
            return false;
        }
    }
    std::filesystem::rename(tmp, path_, ec);
    if (ec) {
        LOG_WARN("saved points: cannot rename {} to {}: {}", tmp, path_, ec.message());
        written_ = false;
        return false;
    }
    LOG_INFO("saved points: wrote {}", list_.n);
    written_ = true;
    return true;
}

int SavedPoints::add(double lat, double lon, int64_t utc) {
    const int i = wp_add(&list_, lat, lon, nullptr, utc);
    if (i < 0) {
        return -1;
    }
    ++serial_;
    LOG_INFO("saved points: added {} at {:.5f},{:.5f}", list_.p[i].name, lat, lon);
    write();
    return i;
}

bool SavedPoints::remove(int i) {
    if (i < 0 || i >= list_.n) {
        return false;
    }
    LOG_INFO("saved points: removed {}", list_.p[i].name);
    wp_remove(&list_, i);
    ++serial_;
    return write();
}

bool SavedPoints::rename(int i, const std::string& name) {
    if (i < 0 || i >= list_.n || name.empty()) {
        return false;
    }
    LOG_INFO("saved points: {} renamed {}", list_.p[i].name, name);
    std::snprintf(list_.p[i].name, sizeof(list_.p[i].name), "%s", name.c_str());
    ++serial_;
    return write();
}

void SavedPoints::set_target(int i) {
    wp_set_target(&list_, i);
    ++serial_;
    const int t = wp_target(&list_);
    LOG_INFO("saved points: {}{}", t >= 0 ? "guiding to " : "guidance off", t >= 0 ? list_.p[t].name : "");
}

} // namespace app
