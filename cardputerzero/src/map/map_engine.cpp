/*
 * map_engine.cpp -- see map_engine.h.
 *
 * The render loop is main/errant.c's render_task() for the card alone:
 * the palette between tiles, the overview first, then the nearest tile,
 * each taken and committed under the lock and drawn outside it.
 *
 * SPDX-License-Identifier: MIT
 */
#include "map_engine.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "draw.h"
#include "font5x7.h"
#include "mapview.h"
#include "mercator.h"
#include "style.h"

namespace errant {
namespace {

/* src: original/mapconfig.h Z_FLOOR, as main/errant.c VIEW_ZOOM. */
constexpr uint8_t kViewZoom = Z_FLOOR;

/* src: original/mapengine.cpp draw_marker() and main/errant.c, scaled to
 * a 170 px screen: the Tab5's 12 px dot is 1/60 of its 720 px height, so
 * 5 px here; the course needle's 17 px past the ring in the same
 * proportion, 7. Above 3 km/h, as there. */
constexpr int    kMarkerR    = 5;
constexpr int    kNeedlePast = 7;
constexpr double kNeedleKmh  = 3.0;
const uint16_t kColFine   = RGB(30, 120, 230);
const uint16_t kColCoarse = RGB(130, 130, 130);
const uint16_t kColRing   = RGB(255, 255, 255);

/* src: main/errant.c draw_pins_on_map()'s COL_PIN and COL_PIN_TARGET,
 * and its pin -- a stem whose foot is the point, a head above it, the
 * target ringed -- at the marker's scale: the Tab5's 8 px head over a
 * 16 px stem is 3 over 6 here. The guide arrow is main/errant.c
 * draw_guide()'s, GUIDE_R scaled to 28 px. */
const uint16_t kColPin       = RGB(200, 40, 140);
const uint16_t kColPinTarget = RGB(230, 80, 40);
constexpr int    kPinStem   = 6;
constexpr int    kPinHead   = 3;
constexpr double kGuideLen  = 28.0;

/* One archive: the file, read by the render thread alone once open. */
struct Archive {
    std::ifstream file;
    maparchive_t  arc{};
};

int archive_read(void* ctx, uint64_t off, uint32_t len, uint8_t* dst) {
    auto* in = static_cast<std::ifstream*>(ctx);
    in->clear();
    in->seekg(static_cast<std::streamoff>(off));
    in->read(reinterpret_cast<char*>(dst), len);
    return in->gcount() == static_cast<std::streamsize>(len) ? 0 : -1;
}

void* big(size_t n) { return std::malloc(n); }
const maptile_alloc_t kMem = { big, nullptr, std::free };

/* mapgrid.h's io: ctx is the folders pieces were found in, vol an index. */
void* grid_open(void* ctx, uint8_t vol, const char* path) {
    auto* dirs = static_cast<std::vector<std::string>*>(ctx);
    if (vol >= dirs->size()) return nullptr;
    auto* f = new std::ifstream((std::filesystem::path((*dirs)[vol]) / path).string(), std::ios::binary);
    if (!*f) {
        delete f;
        return nullptr;
    }
    return f;
}

void grid_close(void*, void* file) { delete static_cast<std::ifstream*>(file); }

int label_width(const char* s, int scale) {
    (void)scale;
    return text_w(s, 1);
}

} // namespace

struct MapEngine::Impl {
    std::vector<std::unique_ptr<Archive>> archives;
    std::vector<std::string> grid_dirs;     /* mapgrid's volumes */
    std::unique_ptr<mapgrid_t> grid;
    mapset_t        set{};
    maprender_t     render{};
    mapview_t       view{};
    uint16_t*       bufs[GRID_COUNT]{};
    maplabel_set_t* labels[GRID_COUNT]{};
    uint16_t*       coarse[2]{};
    bool            ready{false};

    std::mutex        lock;
    std::mutex        render_lock;  /* held around every read of the archives */
    std::thread       worker;
    std::atomic<bool> quit{false};
    std::atomic<bool> dirty{true};
    std::atomic<bool> want_dark{false};
    bool              dark{false};
    bool              labels_on{true};

    bool   have_base{false};
    double base_lat{0}, base_lon{0};
    int    pan_dx{0}, pan_dy{0};

    maplabel_placed_t placed[MAPLABEL_ON_SCREEN]{};
};

static tile_state_t engine_draw(void* ctx, tile_id_t id, uint16_t* px, int split) {
    auto* impl = static_cast<MapEngine::Impl*>(ctx);
    return mapset_render(&impl->set, &impl->render, id, px, split);
}

MapEngine::MapEngine() : impl_(std::make_unique<Impl>()) {
    auto& m = *impl_;
    /* The map's memory: GRID_COUNT subtiles and two overviews, heap. */
    const int scratch = SUBTILE_PX > COARSE_PX ? SUBTILE_PX : COARSE_PX;
    if (maprender_init(&m.render, scratch, &kMem) != 0) {
        std::fprintf(stderr, "map: out of memory for the render scratch\n");
        return;
    }
    style_init(SUBTILE_PX, 0);
    for (int i = 0; i < GRID_COUNT; ++i) {
        m.bufs[i] = static_cast<uint16_t*>(std::malloc(sizeof(uint16_t) * SUBTILE_PX * SUBTILE_PX));
        m.labels[i] = static_cast<maplabel_set_t*>(std::malloc(sizeof(maplabel_set_t)));
        if (!m.bufs[i] || !m.labels[i]) {
            std::fprintf(stderr, "map: out of memory for the grid\n");
            return;
        }
    }
    for (auto& c : m.coarse) {
        c = static_cast<uint16_t*>(std::malloc(sizeof(uint16_t) * COARSE_PX * COARSE_PX));
        if (!c) return;
    }
    m.grid = std::make_unique<mapgrid_t>();
    const mapgrid_io_t io = { grid_open, grid_close, archive_read, kMem, &m.grid_dirs };
    mapgrid_init(m.grid.get(), &io);
    m.set.grid = m.grid.get();
    mapview_init(&m.view, engine_draw, &m, m.bufs, kViewZoom, style_background());
    mapview_set_labels(&m.view, m.labels);
    mapview_set_coarse(&m.view, m.coarse[0], m.coarse[1]);
    m.ready = true;
}

MapEngine::~MapEngine() {
    stop();
    auto& m = *impl_;
    for (auto& a : m.archives) maparchive_close(&a->arc);
    if (m.grid) mapgrid_reset(m.grid.get());
    maprender_free(&m.render);
    for (int i = 0; i < GRID_COUNT; ++i) {
        std::free(m.bufs[i]);
        std::free(m.labels[i]);
    }
    for (auto* c : m.coarse) std::free(c);
}

int MapEngine::add_path(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        std::vector<fs::path> files;
        /* Grid pieces, in 8/<x>/ (mapgrid.h). */
        for (const auto& col : fs::directory_iterator(fs::path(path) / std::to_string(MAPGRID_Z), ec)) {
            std::error_code e2;
            if (!col.is_directory(e2)) continue;
            for (const auto& e : fs::directory_iterator(col.path(), e2))
                if (e.path().extension() == ".pmtiles") files.push_back(e.path());
        }
        ec.clear();
        for (const auto& e : fs::directory_iterator(path, ec)) {
            const auto name = e.path().filename().string();
            if (e.path().extension() == ".pmtiles" && !name.empty() && name[0] != '.')
                files.push_back(e.path());
        }
        int n = 0;
        for (const auto& f : files) n += add_path(f.string());
        return n;
    }

    auto& m = *impl_;
    if (!m.ready) return 0;
    {
        /* A grid piece (0075): listed by its name, opened when drawn. */
        const auto name = fs::path(path).filename().string();
        uint32_t x, y, zooms, date;
        const auto col = fs::absolute(fs::path(path), ec).parent_path();
        if (m.grid && mapgrid_parse_name(name.c_str(), &x, &y, &zooms, &date)) {
            /* In its folder, <maps>/8/<x>/, or flat beside other maps. */
            const bool flat = !(col.filename() == std::to_string(x) &&
                                col.parent_path().filename() == std::to_string(MAPGRID_Z));
            const auto dir = flat ? col.string() : col.parent_path().parent_path().string();
            std::lock_guard<std::mutex> r(m.render_lock);
            std::lock_guard<std::mutex> g(m.lock);
            size_t vol = 0;
            while (vol < m.grid_dirs.size() && m.grid_dirs[vol] != dir) ++vol;
            if (vol == m.grid_dirs.size()) {
                if (vol > 255) return 0;
                m.grid_dirs.push_back(dir);
            }
            mapgrid_add_name(m.grid.get(), static_cast<uint8_t>(vol), name.c_str(), flat);
            if (m.view.placed) mapview_redo(&m.view, true);
            m.dirty = true;
            return 1;
        }
    }
    if (m.set.n >= MAPSET_MAX) {
        std::fprintf(stderr, "map: %s left out, %d already open\n", path.c_str(), MAPSET_MAX);
        return 0;
    }
    auto a = std::make_unique<Archive>();
    a->file.open(path, std::ios::binary);
    if (!a->file || maparchive_open(&a->arc, archive_read, &a->file, &kMem) != PMT_OK) {
        std::fprintf(stderr, "map: %s is not a PMTiles archive this reads\n", path.c_str());
        return 0;
    }
    const auto name = fs::path(path).filename().string();
    {
        std::lock_guard<std::mutex> r(m.render_lock);
        std::lock_guard<std::mutex> g(m.lock);
        mapset_add_dated(&m.set, &a->arc, mapset_name_date(name.c_str()));
        m.archives.push_back(std::move(a));
        if (m.view.placed) mapview_redo(&m.view, true);
        m.dirty = true;
    }
    std::fprintf(stderr, "map: %s\n", path.c_str());
    return 1;
}

int MapEngine::archive_count() const {
    return mapset_count(&impl_->set);
}

bool MapEngine::archives_centre(double& lat, double& lon) const {
    return mapset_centre(&impl_->set, &lat, &lon);
}

void MapEngine::start() {
    if (!impl_->ready || impl_->worker.joinable()) return;
    impl_->quit = false;
    impl_->worker = std::thread([this] { render_loop(); });
}

void MapEngine::stop() {
    impl_->quit = true;
    if (impl_->worker.joinable()) impl_->worker.join();
}

/* Under the lock: the view where the base position and the pan put it. */
void MapEngine::recentre_locked() {
    auto& m = *impl_;
    if (!m.have_base) return;
    const merc_pt_t p = merc_from_ll(m.base_lat, m.base_lon, kViewZoom);
    if (m.pan_dx == 0 && m.pan_dy == 0) {
        mapview_centre(&m.view, m.base_lat, m.base_lon);
    } else {
        mapview_centre_tiles(&m.view, p.x + static_cast<double>(m.pan_dx) / SUBTILE_PX,
                             p.y + static_cast<double>(m.pan_dy) / SUBTILE_PX);
    }
    m.dirty = true;
}

void MapEngine::follow(double lat, double lon) {
    if (!impl_->ready) return;
    std::lock_guard<std::mutex> g(impl_->lock);
    impl_->have_base = true;
    impl_->base_lat = lat;
    impl_->base_lon = lon;
    recentre_locked();
}

void MapEngine::set_pan_px(int dx, int dy) {
    if (!impl_->ready) return;
    std::lock_guard<std::mutex> g(impl_->lock);
    if (impl_->pan_dx == dx && impl_->pan_dy == dy) return;
    impl_->pan_dx = dx;
    impl_->pan_dy = dy;
    recentre_locked();
}

bool MapEngine::placed() const {
    std::lock_guard<std::mutex> g(impl_->lock);
    return impl_->view.placed;
}

bool MapEngine::centre(double& lat, double& lon) const {
    std::lock_guard<std::mutex> g(impl_->lock);
    if (!impl_->ready || !impl_->view.placed) return false;
    const double n = std::ldexp(1.0, kViewZoom);
    lon = impl_->view.fx / n * 360.0 - 180.0;
    lat = std::atan(std::sinh(M_PI * (1 - 2 * impl_->view.fy / n))) * 180.0 / M_PI;
    return true;
}

void MapEngine::set_dark(bool dark) {
    impl_->want_dark = dark;
}

void MapEngine::set_labels(bool on) {
    std::lock_guard<std::mutex> g(impl_->lock);
    if (impl_->labels_on != on) impl_->dirty = true;
    impl_->labels_on = on;
}

bool MapEngine::take_dirty() {
    return impl_->dirty.exchange(false);
}

int MapEngine::pending() {
    std::lock_guard<std::mutex> g(impl_->lock);
    return impl_->ready ? mapview_pending(&impl_->view) : 0;
}

void MapEngine::render_loop() {
    auto& m = *impl_;
    while (!m.quit) {
        /* The palette, between tiles, so no tile is drawn half in each. */
        if (m.want_dark != m.dark) {
            m.dark = m.want_dark;
            style_init(SUBTILE_PX, m.dark ? 1 : 0);
            std::lock_guard<std::mutex> g(m.lock);
            mapview_restyle(&m.view, style_background());
            m.dirty = true;
        }

        render_job_t job{};
        uint16_t* px = nullptr;
        tile_id_t cz_id{};
        uint16_t* cz_px = nullptr;
        bool cz_took, took;
        {
            std::lock_guard<std::mutex> g(m.lock);
            cz_took = mapview_coarse_take(&m.view, &cz_id, &cz_px);
            took = !cz_took && mapview_take(&m.view, &job, &px);
            /* The names go with the pixels, for a grid tile only. Always
             * collected: turning labels off only stops drawing them. */
            m.render.labels = took ? mapview_labels_for(&m.view, px) : nullptr;
        }

        if (cz_took) {
            tile_state_t t;
            {
                std::lock_guard<std::mutex> r(m.render_lock);
                maprender_resize(&m.render, COARSE_PX);
                t = mapset_render(&m.set, &m.render, cz_id, cz_px, 0);
                maprender_resize(&m.render, SUBTILE_PX);
            }
            std::lock_guard<std::mutex> g(m.lock);
            mapview_coarse_commit(&m.view, cz_id, t);
            m.dirty = true;
            continue;
        }
        if (!took) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        const auto t0 = std::chrono::steady_clock::now();
        tile_state_t t;
        {
            std::lock_guard<std::mutex> r(m.render_lock);
            t = mapset_render(&m.set, &m.render, job.id, px, SUBTILE_SPLIT);
        }
        m.render.labels = nullptr;
        {
            std::lock_guard<std::mutex> g(m.lock);
            mapview_commit(&m.view, &job, t);
            m.dirty = true;
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        std::fprintf(stderr, "map: tile %u/%u/%u in %lld ms: %s\n", job.id.z,
                     static_cast<unsigned>(job.id.x), static_cast<unsigned>(job.id.y),
                     static_cast<long long>(ms),
                     t == TILE_READY ? "drawn" : t == TILE_NODATA ? "no data" : "FAILED");
    }
}

void MapEngine::render_all() {
    auto& m = *impl_;
    if (!m.ready) return;
    if (m.want_dark != m.dark) {
        m.dark = m.want_dark;
        style_init(SUBTILE_PX, m.dark ? 1 : 0);
        mapview_restyle(&m.view, style_background());
    }
    for (;;) {
        tile_id_t id;
        uint16_t* px;
        if (mapview_coarse_take(&m.view, &id, &px)) {
            maprender_resize(&m.render, COARSE_PX);
            const tile_state_t t = mapset_render(&m.set, &m.render, id, px, 0);
            maprender_resize(&m.render, SUBTILE_PX);
            mapview_coarse_commit(&m.view, id, t);
            continue;
        }
        render_job_t job;
        if (!mapview_take(&m.view, &job, &px)) break;
        m.render.labels = mapview_labels_for(&m.view, px);
        const tile_state_t t = mapset_render(&m.set, &m.render, job.id, px, SUBTILE_SPLIT);
        m.render.labels = nullptr;
        mapview_commit(&m.view, &job, t);
    }
    m.dirty = true;
}

void MapEngine::compose(uint16_t* px, int w, int h, int top, const Marker& marker,
                        const std::vector<Pin>& pins) {
    auto& m = *impl_;
    canvas_t c{px, w, h};
    int nl = 0;
    double vx = 0, vy = 0;
    bool dark;
    {
        std::lock_guard<std::mutex> g(m.lock);
        dark = m.dark;
        const bool pic = m.ready && mapview_has_picture(&m.view);
        if (pic) mapview_compose(&m.view, px, w, h, w);
        else     draw_rect(&c, 0, 0, w, h, style_background());
        if (pic && m.labels_on) {
            maplabel_src_t src[GRID_COUNT];
            const int n = mapview_label_srcs(&m.view, w, h, src);
            /* glyph_h is half a line: maplabel_scale() is 2 or 3, sized
             * for Ark12 on the Tab5; here every label is one 5 x 7 line,
             * and a place's scale 3 only keeps it a little more room. */
            nl = maplabel_layout(src, n, SUBTILE_PX, w, top, h, FONT_LINE / 2,
                                 label_width, m.placed, MAPLABEL_ON_SCREEN);
        }
        vx = m.view.fx;
        vy = m.view.fy;
    }

    /* src: main/errant.c draw_labels(): ink from the style table, halo
     * the palette's opposite; the POI dot at a third of its size. */
    const uint16_t halo = dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
    for (int i = 0; i < nl; ++i) {
        const maplabel_placed_t* p = &m.placed[i];
        const uint16_t ink = STYLES[p->style].fill;
        if (p->style == S_POI) {
            draw_disc(&c, p->ax, p->ay, 2, halo);
            draw_disc(&c, p->ax, p->ay, 1, ink);
        }
        const int th = FONT_LINE / 2 * p->scale;
        draw_text_halo(&c, p->tx, p->ty + (th - FONT_H) / 2, p->text, 1, ink, halo);
    }

    auto to_screen = [&](double lat, double lon, double& sx, double& sy) {
        const merc_pt_t q = merc_from_ll(lat, lon, kViewZoom);
        sx = w / 2.0 + (q.x - vx) * SUBTILE_PX;
        sy = h / 2.0 + (q.y - vy) * SUBTILE_PX;
    };

    /* The saved points, under the marker: the position is the one thing
     * that must always be findable (main/errant.c draw_pins_on_map()).
     * The target last, so a neighbour's name cannot cover it. */
    const Pin* target = nullptr;
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& pin : pins) {
            if (pin.target != (pass == 1)) continue;
            if (pin.target) target = &pin;
            double fx, fy;
            to_screen(pin.lat, pin.lon, fx, fy);
            const int sx = static_cast<int>(std::lround(fx)), sy = static_cast<int>(std::lround(fy));
            if (sx < -40 || sx > w + 40 || sy < top || sy > h + kPinStem + kPinHead * 2) continue;
            const uint16_t ink = pin.target ? kColPinTarget : kColPin;
            const int hy = sy - kPinStem - kPinHead;
            draw_rect(&c, sx - 1, sy - kPinStem, 3, kPinStem + 1, halo);
            if (pin.target) draw_disc(&c, sx, hy, kPinHead + 3, ink);
            draw_disc(&c, sx, hy, kPinHead + 1, halo);
            draw_disc(&c, sx, hy, kPinHead, ink);
            draw_rect(&c, sx, sy - kPinStem + 1, 1, kPinStem - 1, ink);
            if (!pin.name.empty()) {
                const int tw = text_w(pin.name.c_str(), 1);
                draw_text_halo(&c, sx - tw / 2, hy - kPinHead - 4 - FONT_H, pin.name.c_str(), 1, ink, halo);
            }
        }
    }

    /* The marker where the fix is; off the window not drawn. None without
     * a fix -- a remembered position is a claim, not a placeholder
     * (original/mapengine.cpp). */
    if (!marker.show) return;
    double sx, sy;
    to_screen(marker.lat, marker.lon, sx, sy);

    /* A fixed-length arrow from the marker toward the target, wherever it
     * is, on screen or not (main/errant.c draw_guide()). Nothing when it
     * is under the marker: a bearing from receiver noise spins. */
    if (target) {
        double tx, ty;
        to_screen(target->lat, target->lon, tx, ty);
        double dx = tx - sx, dy = ty - sy;
        const double len = std::sqrt(dx * dx + dy * dy);
        if (len >= kGuideLen * 0.5) {
            dx /= len;
            dy /= len;
            const double r0 = kMarkerR + 3, r1 = kGuideLen - 6;
            const double x0 = sx + dx * r0, y0 = sy + dy * r0;
            const double x1 = sx + dx * r1, y1 = sy + dy * r1;
            const double hx = sx + dx * kGuideLen, hy = sy + dy * kGuideLen;
            const double px = -dy, py = dx;
            draw_line(&c, x0, y0, x1, y1, 2.0, halo);
            draw_line(&c, x0, y0, x1, y1, 1.0, kColPinTarget);
            /* The head as three strokes from the tip: draw.h has no
             * polygon fill, and at 5 px a stroked head is solid. */
            for (int pass = 0; pass < 2; ++pass) {
                const double half = pass ? 1.0 : 2.0;
                const uint16_t col = pass ? kColPinTarget : halo;
                draw_line(&c, hx, hy, x1 + px * 5, y1 + py * 5, half, col);
                draw_line(&c, hx, hy, x1 - px * 5, y1 - py * 5, half, col);
                draw_line(&c, hx, hy, x1, y1, half + 1.0, col);
            }
        }
    }

    if (sx < -kMarkerR || sx > w + kMarkerR || sy < -kMarkerR || sy > h + kMarkerR) return;
    const uint16_t col = marker.fine ? kColFine : kColCoarse;
    if (marker.speed_kmh > kNeedleKmh) {
        const double a = marker.course * M_PI / 180.0, len = kMarkerR + 1 + kNeedlePast;
        const double ex = sx + len * std::sin(a), ey = sy - len * std::cos(a);
        draw_line(&c, sx, sy, ex, ey, 1.6, kColRing);
        draw_line(&c, sx, sy, ex, ey, 0.8, col);
    }
    draw_disc(&c, static_cast<int>(std::lround(sx)), static_cast<int>(std::lround(sy)), kMarkerR + 1, kColRing);
    draw_disc(&c, static_cast<int>(std::lround(sx)), static_cast<int>(std::lround(sy)), kMarkerR, col);
}

} // namespace errant
