/*
 * http_client.cpp -- see http_client.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "http_client.h"

#include <chrono>
#include <ctime>
#include <mutex>
#include <thread>

#include <curl/curl.h>

namespace net {
namespace {

/* src: chosen. A region index is half a MB and an outline less; nothing
 * this reads whole is near this, so more is a wrong URL. */
constexpr size_t kMaxBody = 16u << 20;
/* src: chosen, not measured: a connection that stalls this long is
 * dropped and retried; an 8 MB range on a slow link still gets through. */
constexpr long kConnectTimeoutS = 20;
constexpr long kLowSpeedBytes = 1;
constexpr long kLowSpeedTimeS = 60;
/* src: web/index.html HttpSource: three retries after the first try. */
constexpr int kRetries = 3;

const char* kUserAgent = "errant-moving-map-cardputerzero";

void global_init() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct Sink {
    std::string* body{nullptr};
    std::string retry_after;
    bool too_big{false};
};

size_t on_body(char* p, size_t size, size_t n, void* user) {
    auto* s = static_cast<Sink*>(user);
    if (s->body->size() + size * n > kMaxBody) {
        s->too_big = true;
        return 0;
    }
    s->body->append(p, size * n);
    return size * n;
}

size_t on_header(char* p, size_t size, size_t n, void* user) {
    auto* s = static_cast<Sink*>(user);
    const std::string line(p, size * n);
    static const char kKey[] = "retry-after:";
    if (line.size() > sizeof(kKey) - 1) {
        std::string head = line.substr(0, sizeof(kKey) - 1);
        for (auto& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (head == kKey) {
            std::string v = line.substr(sizeof(kKey) - 1);
            while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
            s->retry_after = v;
        }
    }
    return size * n;
}

int on_progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto* cancel = static_cast<const std::atomic<bool>*>(user);
    return cancel && cancel->load() ? 1 : 0;
}

enum class Outcome { Ok, Retry, Fatal };

/* One request. range empty: a plain GET wanting 200; else wanting 206. */
Outcome request(const std::string& url, const std::string& range, std::string& body, std::string& retry_after,
                const std::atomic<bool>* cancel, std::string& err) {
    global_init();
    CURL* c = curl_easy_init();
    if (!c) {
        err = "could not start libcurl";
        return Outcome::Fatal;
    }
    Sink sink;
    sink.body = &body;
    body.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutS);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, kLowSpeedBytes);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, kLowSpeedTimeS);
    /* gzip for the JSON; a range is asked for as stored, since a range of
     * an encoded body is not a range of the file. */
    if (range.empty()) curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &sink);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(cancel));
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (!range.empty()) curl_easy_setopt(c, CURLOPT_RANGE, range.c_str());
    const CURLcode rc = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    retry_after = sink.retry_after;

    if (cancel && cancel->load()) {
        err = "cancelled";
        return Outcome::Fatal;
    }
    if (sink.too_big) {
        err = url + ": more than " + std::to_string(kMaxBody >> 20) + " MB";
        return Outcome::Fatal;
    }
    if (rc != CURLE_OK) {
        err = std::string("could not reach ") + url + ": " + curl_easy_strerror(rc);
        return Outcome::Retry;
    }
    if (!range.empty() && status == 200) {
        err = "the source ignored the byte range (HTTP 200), so it cannot be read in pieces";
        return Outcome::Fatal;
    }
    const long want = range.empty() ? 200 : 206;
    if (status != want) {
        err = url + " answered HTTP " + std::to_string(status);
        return status >= 500 || status == 429 ? Outcome::Retry : Outcome::Fatal;
    }
    return Outcome::Ok;
}

/* Waits `ms`, a second at a time so a cancel is seen. False if cancelled. */
bool wait(int64_t ms, const std::atomic<bool>* cancel) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) {
        if (cancel && cancel->load()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    return true;
}

bool with_retries(const std::string& url, const std::string& range, std::string& body,
                  const std::atomic<bool>* cancel, const std::function<void(int64_t)>& on_wait, std::string& err) {
    for (int attempt = 0;; ++attempt) {
        std::string retry_after;
        const Outcome o = request(url, range, body, retry_after, cancel, err);
        if (o == Outcome::Ok) return true;
        if (o == Outcome::Fatal || attempt >= kRetries) return false;
        const int64_t ms = errant::extract::retry_after_ms(retry_after, attempt, std::time(nullptr));
        if (on_wait) on_wait(ms);
        if (!wait(ms, cancel)) {
            err = "cancelled";
            return false;
        }
    }
}

class CurlSource : public errant::extract::Source {
public:
    CurlSource(std::string url, const std::atomic<bool>* cancel, std::function<void(int64_t)> on_wait)
        : url_(std::move(url)), cancel_(cancel), on_wait_(std::move(on_wait)) {}

    bool read(uint64_t off, uint64_t len, std::vector<uint8_t>& out, bool allow_short, std::string& err) override {
        std::string body;
        const std::string range = std::to_string(off) + "-" + std::to_string(off + len - 1);
        if (!with_retries(url_, range, body, cancel_, on_wait_, err)) return false;
        if (body.size() != len && !(allow_short && body.size() < len)) {
            err = "asked " + std::to_string(len) + " bytes at " + std::to_string(off) + ", got " +
                  std::to_string(body.size());
            return false;
        }
        out.assign(body.begin(), body.end());
        return true;
    }

    std::string url() const override { return url_; }

private:
    std::string url_;
    const std::atomic<bool>* cancel_;
    std::function<void(int64_t)> on_wait_;
};

} // namespace

CurlHttp::CurlHttp(const std::atomic<bool>* cancel) : cancel_(cancel) {}

bool CurlHttp::get(const std::string& url, std::string& body, std::string& err) {
    return with_retries(url, "", body, cancel_, on_wait, err);
}

std::unique_ptr<errant::extract::Source> CurlHttp::open(const std::string& url) {
    return std::make_unique<CurlSource>(url, cancel_, on_wait);
}

} // namespace net
