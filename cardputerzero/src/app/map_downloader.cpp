/*
 * map_downloader.cpp -- see map_downloader.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "map_downloader.h"

#include "http_client.h"
#include "logger.h"
#include "tr.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace app {
namespace {

/* Rows of the list the page has room for at 320 x 170 between the bars,
 * under the search line, in the device's font (view/screens/download_screen). */
constexpr int kRows = 3;

/* The square "around here", in km across, chosen with left and right.
 * src: chosen: a town (10), a city and its edges (25), a county (50), a
 * day's drive (100); 25 at z6-14 is some tens of MB. */
constexpr double kSizesKm[] = {10, 25, 50, 100};
constexpr size_t kSizeCount = sizeof(kSizesKm) / sizeof(kSizesKm[0]);

constexpr uint32_t kTimerMs = 100;

/* Key 7's intent, below LVGL's key codes' range for printable text. */
constexpr uint32_t kKeySize = 0x7f000001;

std::string expand_home(const std::string& path) {
    if (!path.empty() && path[0] == '~') {
        if (const char* home = std::getenv("HOME")) return std::string(home) + path.substr(1);
    }
    return path;
}

std::string cache_directory() {
    if (const char* xdg = std::getenv("XDG_CACHE_HOME")) {
        if (xdg[0] == '/') return std::string(xdg) + "/errant-map/regions";
    }
    return expand_home("~/.cache/errant-map/regions");
}

/* One UTF-8 character off the end. */
void pop_utf8(std::string& s) {
    while (!s.empty()) {
        const auto c = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((c & 0xc0) != 0x80) break;
    }
}

/* Letters and the marks names use; not digits, which are the nav keys
 * (no country or state's name has one; codes are letters). */
bool typeable(uint32_t key) {
    return (key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') || key == ' ' || key == ',' || key == '-' ||
           key == '\'' || key == '.';
}

} // namespace

MapDownloader::MapDownloader(viewmodel::BaseViewModel& view_model, MapController& map,
                             const ApplicationConfig& config)
    : view_model_(view_model),
      map_(map),
      out_dir_(expand_home(config.download_dir)),
      source_(config.download_source.empty() ? errant::fetch::kDefaultSource : config.download_source),
      regions_url_(config.download_regions.empty() ? errant::fetch::kDefaultRegions : config.download_regions),
      cache_dir_(cache_directory()) {
    page_observer_ = lv_subject_add_observer(view_model_.current_page_subject(), page_cb, this);
    key_observer_ = lv_subject_add_observer(view_model_.dl_key_subject(), key_cb, this);
    timer_ = lv_timer_create(timer_cb, kTimerMs, this);
    refresh();
}

MapDownloader::~MapDownloader() {
    if (timer_) lv_timer_delete(timer_);
    if (page_observer_) lv_observer_remove(page_observer_);
    if (key_observer_) lv_observer_remove(key_observer_);
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
}

/* The region list, the first time the page opens: fetched, else cached. */
void MapDownloader::start_index() {
    if (index_started_ || worker_.joinable()) return;
    index_started_ = true;
    {
        std::lock_guard<std::mutex> g(lock_);
        status_ = _("Loading the list of countries and states...");
    }
    run([this] {
        net::CurlHttp http(&cancel_);
        errant::fetch::RegionIndex index;
        std::string err;
        const bool ok = index.load(http, regions_url_, cache_dir_, err);
        std::lock_guard<std::mutex> g(lock_);
        if (ok) {
            index_ = std::move(index);
            index_ready_ = true;
            status_ = tr::format(_p("%d countries and states. Type to search.", index_.size()), static_cast<int>(index_.size()));
        } else {
            status_ = tr::format(_("No region list (%s). Around here still works."), err.c_str());
            LOG_WARN("regions: {}", err);
        }
    });
}

/* Work on the worker; one at a time. */
void MapDownloader::run(std::function<void()> work) {
    if (worker_.joinable()) worker_.join();
    cancel_ = false;
    worker_ = std::thread(std::move(work));
}

void MapDownloader::choose() {
    errant::fetch::Job job;
    const errant::fetch::Region* region = nullptr;
    if (selected_ == 0) {
        double lat, lon;
        if (!map_.here(lat, lon)) {
            std::lock_guard<std::mutex> g(lock_);
            status_ = _("No position yet, and no map to centre on: search for a region instead.");
            return;
        }
        const double km = kSizesKm[size_ix_];
        job.polys = errant::fetch::around(lat, lon, km);
        char b[96];
        job.name = tr::format(_("%.0f km around %.4f, %.4f"), km, lat, lon);
        std::snprintf(b, sizeof(b), "around_%.3f_%.3f_%.0fkm", lat, lon, km);
        job.stem = errant::extract::slug(b);
    } else if (selected_ - 1 < static_cast<int>(hits_.size())) {
        region = hits_[static_cast<size_t>(selected_ - 1)];
        job.name = region->label();
        job.code = region->code;
        job.stem = errant::extract::slug(region->code.empty() ? region->name : region->code);
    } else {
        return;
    }
    {
        std::lock_guard<std::mutex> g(lock_);
        state_ = State::Planning;
        info_ = {job.name, _("Reading the build's directories...")};
        status_ = _("ESC cancels.");
        progress_ = -1;
    }
    const errant::fetch::Region region_copy = region ? *region : errant::fetch::Region{};
    run([this, job, region_copy, is_region = region != nullptr]() mutable {
        net::CurlHttp http(&cancel_);
        http.on_wait = [this](int64_t ms) {
            std::lock_guard<std::mutex> g(lock_);
            status_ = tr::format(_("The source asked to wait; trying again in %d s..."), static_cast<int>(ms / 1000));
        };
        std::string err;
        bool ok = true;
        if (is_region) {
            {
                std::lock_guard<std::mutex> g(lock_);
                info_ = {job.name, _("Fetching its outline...")};
            }
            ok = errant::fetch::load_outline(http, regions_url_, cache_dir_, region_copy, job.polys, err);
        }
        double b[4];
        if (ok && errant::extract::bounds_of(job.polys, b)) {
            std::lock_guard<std::mutex> g(lock_);
            centre_lat_ = (b[1] + b[3]) / 2;
            centre_lon_ = (b[0] + b[2]) / 2;
        }
        auto fetch = std::make_unique<errant::fetch::Fetch>();
        errant::fetch::PlanInfo info;
        if (ok) {
            ok = fetch->plan(http, source_, job, info,
                             [this, &job](uint64_t bytes, uint64_t tiles) {
                                 std::lock_guard<std::mutex> g(lock_);
                                 info_ = {job.name, tr::format(_p("Reading the build's directories: %s, %d tiles", tiles),
                                                               errant::fetch::fmt_bytes(bytes).c_str(), static_cast<int>(tiles))};
                                 return !cancel_.load();
                             },
                             err);
        }
        std::lock_guard<std::mutex> g(lock_);
        if (!ok) {
            state_ = cancel_ ? State::Browse : State::Error;
            info_ = cancel_ ? std::vector<std::string>{} : std::vector<std::string>{job.name, _("Could not plan it:")};
            status_ = cancel_ ? std::string(_("Cancelled.")) : err;
            return;
        }
        plan_ = info;
        fetch_ = std::move(fetch);
        state_ = State::Ready;
        std::error_code ec;
        std::filesystem::create_directories(out_dir_, ec);
        const auto space = std::filesystem::space(out_dir_, ec);
        info_ = {job.name, tr::format(_p("%d map pieces, from %s", info.pieces), static_cast<int>(info.pieces),
                                      info.file_name.c_str()),
                 tr::format(_p("%d tiles, about %s", info.tiles), static_cast<int>(info.tiles),
                            errant::fetch::fmt_bytes(info.bytes).c_str())};
        if (!ec && space.available < info.bytes) {
            info_.push_back(tr::format(_("Only %s free there!"), errant::fetch::fmt_bytes(space.available).c_str()));
        }
        status_ = tr::format(_("8 downloads to %s. ESC back."), out_dir_.c_str());
    });
}

void MapDownloader::start_download() {
    {
        std::lock_guard<std::mutex> g(lock_);
        if (!fetch_) return;
        state_ = State::Fetching;
        progress_ = 0;
        info_ = {plan_.file_name, _("Downloading...")};
        status_ = _("ESC cancels; finished pieces are kept.");
    }
    run([this] {
        net::CurlHttp http(&cancel_);
        std::string err;
        size_t skipped = 0, landed = 0;
        const bool ok = fetch_->download(
            out_dir_,
            [this](uint64_t done, uint64_t total) {
                std::lock_guard<std::mutex> g(lock_);
                progress_ = total ? static_cast<int>(done * 1000 / total) : 0;
                info_ = {plan_.file_name, tr::format(_("%s of %s"), errant::fetch::fmt_bytes(done).c_str(),
                                                     errant::fetch::fmt_bytes(total).c_str())};
                return !cancel_.load();
            },
            [this, &landed](const std::string& path) {
                /* each piece on the map as it lands */
                std::lock_guard<std::mutex> g(lock_);
                landed_paths_.push_back(path);
                plan_.file_name = std::filesystem::path(path).filename().string();
                ++landed;
            },
            skipped, err);
        std::lock_guard<std::mutex> g(lock_);
        progress_ = -1;
        fetch_.reset();
        if (!ok) {
            state_ = cancel_ ? State::Browse : State::Error;
            info_ = cancel_ ? std::vector<std::string>{} : std::vector<std::string>{plan_.file_name, _("Download failed:")};
            status_ = cancel_ ? tr::format(_p("Cancelled; %d finished piece kept.", landed), static_cast<int>(landed))
                              : err;
            return;
        }
        state_ = State::Done;
        info_ = {tr::format(_p("%d file saved", landed), static_cast<int>(landed)),
                 skipped == landed ? _("It was already there; nothing was downloaded.")
                                   : _("Saved, and on the map now.")};
        status_ = _("Any key: back to the list; then ESC for the map.");
    });
}

void MapDownloader::back_to_browse() {
    std::lock_guard<std::mutex> g(lock_);
    state_ = State::Browse;
    info_.clear();
    progress_ = -1;
    status_ = index_ready_ ? tr::format(_p("%d countries and states. Type to search.", index_.size()),
                                        static_cast<int>(index_.size()))
                           : std::string(_("Around here, or type to search once the list loads."));
}

bool MapDownloader::handle_key(uint32_t key) {
    /* 4 to 8 are the nav bar's: they come back as key_cb()'s intents. */
    if (key >= '4' && key <= '8') return false;
    State state;
    {
        std::lock_guard<std::mutex> g(lock_);
        state = state_;
    }
    switch (state) {
        case State::Planning:
        case State::Fetching:
            if (key == LV_KEY_ESC) cancel_ = true;
            return true;    /* nothing else while it works */
        case State::Ready:
            if (key == LV_KEY_ENTER) start_download();
            else if (key == LV_KEY_ESC) back_to_browse();
            return true;
        case State::Done:
        case State::Error:
            back_to_browse();
            return true;
        case State::Browse:
            break;
    }

    const int count = 1 + static_cast<int>(hits_.size());
    if (key == LV_KEY_ESC) {
        if (query_.empty()) return false;   /* leave the page */
        query_.clear();
    } else if (key == LV_KEY_BACKSPACE) {
        pop_utf8(query_);
    } else if (key == LV_KEY_UP) {
        selected_ = selected_ > 0 ? selected_ - 1 : 0;
    } else if (key == LV_KEY_DOWN) {
        selected_ = selected_ + 1 < count ? selected_ + 1 : selected_;
    } else if (selected_ == 0 && key == LV_KEY_LEFT) {
        size_ix_ = size_ix_ > 0 ? size_ix_ - 1 : 0;
    } else if (selected_ == 0 && key == LV_KEY_RIGHT) {
        size_ix_ = size_ix_ + 1 < kSizeCount ? size_ix_ + 1 : size_ix_;
    } else if (key == kKeySize) {
        size_ix_ = (size_ix_ + 1) % kSizeCount;     /* 7: round the sizes, on the square's row */
        selected_ = 0;
    } else if (key == LV_KEY_ENTER) {
        choose();
        refresh();
        return true;
    } else if (typeable(key) && query_.size() < 60) {
        query_ += static_cast<char>(key);
    } else {
        return true;    /* the page has every key while it is up */
    }
    refresh();
    return true;
}

/* The search, after a key: the hits, the lit row kept in range. */
void MapDownloader::refresh() {
    {
        std::lock_guard<std::mutex> g(lock_);
        hits_ = index_ready_ ? index_.search(query_) : std::vector<const errant::fetch::Region*>{};
    }
    const int count = 1 + static_cast<int>(hits_.size());
    if (selected_ >= count) selected_ = count - 1;
    if (selected_ < top_) top_ = selected_;
    if (selected_ >= top_ + kRows) top_ = selected_ - kRows + 1;
    publish();
}

void MapDownloader::publish() {
    std::string rows, status;
    int selected = -1, progress;
    std::vector<std::string> landed;
    double lat, lon;
    {
        std::lock_guard<std::mutex> g(lock_);
        if (state_ == State::Browse) {
            const int count = 1 + static_cast<int>(hits_.size());
            for (int i = top_; i < count && i < top_ + kRows; ++i) {
                if (!rows.empty()) rows += '\n';
                if (i == 0) {
                    rows += tr::format(_("Around here: %.0f km square (7)"), kSizesKm[size_ix_]);
                } else {
                    const auto* r = hits_[static_cast<size_t>(i - 1)];
                    rows += r->label() + (r->code.empty() ? "" : "  (" + r->code + ")");
                }
            }
            selected = selected_ - top_;
            if (query_.empty() && index_ready_ && count < kRows) rows += std::string("\n") + _("(type a country or state)");
        } else {
            for (const auto& line : info_) {
                if (!rows.empty()) rows += '\n';
                rows += line;
            }
        }
        status = status_;
        progress = progress_;
        landed.swap(landed_paths_);
        lat = centre_lat_;
        lon = centre_lon_;
    }
    for (size_t i = 0; i < landed.size(); ++i)
        map_.add_archive(landed[i], lat, lon);
    view_model_.set_download(query_.c_str(), rows.c_str(), selected, status.c_str(), progress);
}

void MapDownloader::timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<MapDownloader*>(lv_timer_get_user_data(timer));
    if (!self || self->view_model_.current_page() != model::AppPage::Download) return;
    /* the hits follow the index once it has loaded */
    bool index_now;
    {
        std::lock_guard<std::mutex> g(self->lock_);
        index_now = self->index_ready_;
    }
    if (index_now && self->hits_.empty() && !self->query_.empty()) self->refresh();
    else self->publish();
}

void MapDownloader::key_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<MapDownloader*>(lv_observer_get_user_data(observer));
    if (!self || self->view_model_.current_page() != model::AppPage::Download) return;
    uint32_t key = 0;
    switch (static_cast<viewmodel::DownloadKey>(lv_subject_get_int(subject))) {
        case viewmodel::DownloadKey::Back: key = LV_KEY_ESC; break;
        case viewmodel::DownloadKey::Up: key = LV_KEY_UP; break;
        case viewmodel::DownloadKey::Down: key = LV_KEY_DOWN; break;
        case viewmodel::DownloadKey::Size: key = kKeySize; break;
        case viewmodel::DownloadKey::Go: key = LV_KEY_ENTER; break;
        default: return;
    }
    if (!self->handle_key(key) && key == LV_KEY_ESC) self->view_model_.show_map_page();
}

void MapDownloader::page_cb(lv_observer_t* observer, lv_subject_t* subject) {
    auto* self = static_cast<MapDownloader*>(lv_observer_get_user_data(observer));
    if (self && static_cast<model::AppPage>(lv_subject_get_int(subject)) == model::AppPage::Download) {
        self->start_index();
        self->publish();
    }
}

} // namespace app
