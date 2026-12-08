/*
 * http_client.h -- the map downloads' HTTP, over libcurl: a GET for the
 * region list and outlines, and range reads of a Protomaps build, retried
 * as the maps page retries (web/index.html HttpSource, 0056): a 429 or
 * 503 waits for its Retry-After, other failures 1, 2, 4 s, three tries.
 *
 * libcurl is in the CardputerZero BSP sysroot and in Raspberry Pi OS
 * (libcurl4); on a PC it is the system's, or vcpkg's on Windows.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "map_fetch.h"

#include <atomic>
#include <memory>
#include <string>

namespace net {

class CurlHttp : public errant::fetch::Http {
public:
    /* `cancel`, when set, stops any transfer or wait within a second. */
    explicit CurlHttp(const std::atomic<bool>* cancel = nullptr);

    bool get(const std::string& url, std::string& body, std::string& err) override;
    std::unique_ptr<errant::extract::Source> open(const std::string& url) override;

    /* While waiting to retry: how long, in ms. Called on the worker. */
    std::function<void(int64_t)> on_wait;

private:
    const std::atomic<bool>* cancel_;
};

} // namespace net
