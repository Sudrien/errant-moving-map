/*
 * errant_map_fetch.cpp -- a map downloaded from a shell, with the same
 * code as the app's download page: on the CardputerZero over ssh, or on
 * a PC to fill a card.
 *
 *   errant_map_fetch --list QUERY
 *   errant_map_fetch --region QUERY        the first match, as --list shows
 *   errant_map_fetch --around LAT,LON[,KM]   a square, KM across (25)
 *
 *   --out DIR       where the .pmtiles goes (~/maps)
 *   --source URL    the Protomaps build (the Source Cooperative mirror)
 *   --regions URL   the maps page's regions/ (the published page's)
 *   --cache DIR     the region list's cache (~/.cache/errant-map/regions)
 *   --mainland      a country's main part and what is near it, no more
 *
 * SPDX-License-Identifier: MIT
 */
#include "http_client.h"
#include "map_fetch.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

std::atomic<bool> g_cancel{false};

void on_signal(int) {
    g_cancel = true;
}

std::string home_path(const char* rest) {
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + rest;
}

int usage() {
    std::fprintf(stderr,
                 "usage: errant_map_fetch (--list QUERY | --region QUERY | --around LAT,LON[,KM])\n"
                 "                        [--out DIR] [--source URL] [--regions URL] [--cache DIR] [--mainland]\n");
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::string list, region, around_arg;
    std::string out = home_path("/maps");
    std::string source = errant::fetch::kDefaultSource;
    std::string regions = errant::fetch::kDefaultRegions;
    std::string cache = home_path("/.cache/errant-map/regions");
    bool keep_mainland = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](std::string& v) {
            if (i + 1 >= argc) return false;
            v = argv[++i];
            return true;
        };
        bool ok = true;
        if (a == "--list") ok = next(list);
        else if (a == "--region") ok = next(region);
        else if (a == "--around") ok = next(around_arg);
        else if (a == "--out") ok = next(out);
        else if (a == "--source") ok = next(source);
        else if (a == "--regions") ok = next(regions);
        else if (a == "--cache") ok = next(cache);
        else if (a == "--mainland") keep_mainland = true;
        else ok = false;
        if (!ok) return usage();
    }
    if ((list.empty() + region.empty() + around_arg.empty()) != 2) return usage();

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    net::CurlHttp http(&g_cancel);
    http.on_wait = [](int64_t ms) {
        std::fprintf(stderr, "\nthe source asked to wait; trying again in %lld s\n", static_cast<long long>(ms / 1000));
    };
    std::string err;
    errant::fetch::Job job;

    if (!list.empty() || !region.empty()) {
        errant::fetch::RegionIndex index;
        if (!index.load(http, regions, cache, err)) {
            std::fprintf(stderr, "the region list: %s\n", err.c_str());
            return 1;
        }
        const auto hits = index.search(list.empty() ? region : list);
        if (hits.empty()) {
            std::fprintf(stderr, "no country or state matches \"%s\"\n", (list.empty() ? region : list).c_str());
            return 1;
        }
        if (!list.empty()) {
            for (const auto* r : hits) std::printf("%-8s %s\n", r->code.c_str(), r->label().c_str());
            return 0;
        }
        const auto* r = hits[0];
        std::fprintf(stderr, "%s (%s)\n", r->label().c_str(), r->code.c_str());
        if (!errant::fetch::load_outline(http, regions, cache, *r, job.polys, err)) {
            std::fprintf(stderr, "its outline: %s\n", err.c_str());
            return 1;
        }
        job.name = r->label();
        job.code = r->code;
        job.stem = errant::extract::slug(r->code.empty() ? r->name : r->code);
        if (keep_mainland && job.polys.size() > 1) job.polys = errant::extract::mainland(job.polys);
    } else {
        double lat, lon, km = 25;
        const int n = std::sscanf(around_arg.c_str(), "%lf,%lf,%lf", &lat, &lon, &km);
        if (n < 2 || km <= 0 || km > 500 || lat < -85 || lat > 85 || lon < -180 || lon > 180) return usage();
        job.polys = errant::fetch::around(lat, lon, km);
        char name[96];
        std::snprintf(name, sizeof(name), "%.0f km around %.4f, %.4f", km, lat, lon);
        job.name = name;
        std::snprintf(name, sizeof(name), "around_%.3f_%.3f_%.0fkm", lat, lon, km);
        job.stem = errant::extract::slug(name);
    }

    errant::fetch::Fetch fetch;
    errant::fetch::PlanInfo info;
    std::fprintf(stderr, "reading the build's directories...\n");
    auto dirs = [](uint64_t bytes, uint64_t tiles) {
        std::fprintf(stderr, "\r  %s of directories, %llu tiles found   ", errant::fetch::fmt_bytes(bytes).c_str(),
                     static_cast<unsigned long long>(tiles));
        return !g_cancel.load();
    };
    if (!fetch.plan(http, source, job, info, dirs, err)) {
        std::fprintf(stderr, "\n%s\n", err.c_str());
        return 1;
    }
    std::fprintf(stderr, "\n%zu pieces from %s: %zu tiles, about %s\n", info.pieces, info.file_name.c_str(),
                 info.tiles, errant::fetch::fmt_bytes(info.bytes).c_str());
    size_t skipped = 0, saved = 0;
    auto bytes = [](uint64_t done, uint64_t total) {
        std::fprintf(stderr, "\r  %s of %s   ", errant::fetch::fmt_bytes(done).c_str(),
                     errant::fetch::fmt_bytes(total).c_str());
        return !g_cancel.load();
    };
    auto landed = [&saved](const std::string& path) {
        std::fprintf(stderr, "\n%s\n", path.c_str());
        ++saved;
    };
    if (!fetch.download(out, bytes, landed, skipped, err)) {
        std::fprintf(stderr, "\n%s\n", err.c_str());
        return 1;
    }
    std::fprintf(stderr, "%zu files, %zu of them already there\n", saved, skipped);
    return 0;
}
