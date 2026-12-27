// Small sequential HLS reader for libavformat's MPEG-TS demuxer.
// Only clear, self-contained TS segments are passed to the decoder.
#include "hls.hpp"
#include "https.hpp"
#include <switch.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string_view>
#include <vector>

namespace hls {
namespace {
using std::string;
using View = std::string_view;
constexpr size_t maxItems = 8192, maxSegment = 8 * 1024 * 1024;
struct Playlist {
    string origin, base;
    std::vector<string> paths;
    uint64_t first = 0;
    unsigned target = 6;
    bool end = false;
};
Playlist list;
string referer, failure;
Thread thread{};
Mutex lock{};
CondVar room{};
bool active = false, finished = false;
std::atomic<bool> stopping{false}, realtime{false};
std::deque<string> queue;
size_t offset = 0;
uint64_t next = 0;

bool begins(View s, View prefix) {
    return s.substr(0, prefix.size()) == prefix;
}
template <class T> bool number(View v, T& n) {
    if (v.empty())
        return false;
    auto r = std::from_chars(v.data(), v.data() + v.size(), n);
    return r.ec == std::errc{} && r.ptr == v.data() + v.size();
}
// Master CODECS values are quoted and can contain commas.
View attr(View tags, View name) {
    while (!tags.empty()) {
        auto eq = tags.find('=');
        if (eq == View::npos)
            break;
        bool wanted = tags.substr(0, eq) == name;
        tags.remove_prefix(eq + 1);
        bool quoted = begins(tags, "\"");
        if (quoted)
            tags.remove_prefix(1);
        auto end = tags.find(quoted ? '"' : ',');
        if (wanted)
            return tags.substr(0, end);
        if (end == View::npos)
            break;
        tags.remove_prefix(end + 1);
        if (quoted && begins(tags, ","))
            tags.remove_prefix(1);
    }
    return {};
}
int score(View tags) {
    auto codecs = attr(tags, "CODECS");
    if ((!codecs.empty() && codecs.find("avc1") == View::npos && codecs.find("avc3") == View::npos) ||
        !attr(tags, "AUDIO").empty())
        return -1;
    auto res = attr(tags, "RESOLUTION");
    auto x = res.find('x');
    unsigned height = 0, bitrate = 0;
    if (x != View::npos && !number(res.substr(x + 1), height))
        return -1;
    if (height > 1080)
        return -1;
    number(attr(tags, "BANDWIDTH"), bitrate);
    int rate = int(std::min(10000000u, bitrate) / 10000);
    int cost = height ? std::abs(int(height) - 480) : 120 + std::abs(rate - 140);
    return cost + (height > 540 ? 100 : 0) + (codecs.empty() ? 80 : 0) + rate / 10;
}
string resolve(const string& base, View uri) {
    if (uri.empty() || uri.size() > 16384)
        return {};
    if (begins(uri, "https://"))
        return string(uri);
    if (begins(uri, "//"))
        return "https:" + string(uri);
    if (uri.find(':') < uri.find_first_of("/?"))
        return {};
    auto path = base.substr(0, base.find('?'));
    auto start = path.find('/', 8);
    if (start == string::npos) {
        start = path.size();
        path += '/';
    }
    if (uri.front() == '?')
        return path + string(uri);
    string out = uri.front() == '/' ? path.substr(0, start) : path.substr(0, path.rfind('/') + 1);
    if (uri.front() == '/') {
        out += '/';
        uri.remove_prefix(1);
    }
    for (;;) {
        auto sep = uri.find_first_of("/?");
        if (sep == View::npos || uri[sep] == '?')
            return out + string(uri);
        View piece = uri.substr(0, sep);
        if (piece == "..") {
            if (out.size() > start + 1)
                out.resize(out.rfind('/', out.size() - 2) + 1);
        } else if (piece != ".") {
            out += piece;
            out += '/';
        }
        uri.remove_prefix(sep + 1);
    }
}

string load(string url, Playlist& dst) {
    constexpr auto malformed = "HLS 清单格式不完整或超过限制。";
    for (int level = 0; level < 3 && !stopping; ++level) {
        string text, error;
        Playlist p;
        p.origin = url;
        if (!https::get(url, text, error, 1024 * 1024, referer, &p.base))
            return error;
        View lines = text;
        if (begins(lines, "\xef\xbb\xbf"))
            lines.remove_prefix(3);
        bool first = true, segment = false, master = false;
        string variant;
        int rank = -1, best = -1;
        while (!lines.empty()) {
            auto nl = lines.find('\n');
            auto s = lines.substr(0, nl);
            lines.remove_prefix(nl == View::npos ? lines.size() : nl + 1);
            if (!s.empty() && s.back() == '\r')
                s.remove_suffix(1);
            if (first) {
                if (s != "#EXTM3U")
                    return "此链接没有返回 HLS 清单。";
                first = false;
                continue;
            }
            if (s.empty())
                continue;
            if (s.size() > 16384)
                return malformed;
            auto colon = s.find(':');
            auto value = colon == View::npos ? View{} : s.substr(colon + 1);
            if (begins(s, "#EXT-X-STREAM-INF:")) {
                rank = score(value);
                master = true;
            } else if (begins(s, "#EXT-X-MEDIA-SEQUENCE:")) {
                if (!p.paths.empty() || !number(value, p.first) || p.first > UINT64_MAX - maxItems)
                    return malformed;
            } else if (begins(s, "#EXT-X-TARGETDURATION:")) {
                if (!number(value, p.target) || !p.target || p.target > 60)
                    return malformed;
            } else if (begins(s, "#EXT-X-SESSION-KEY:") ||
                       (begins(s, "#EXT-X-KEY:") && attr(value, "METHOD") != "NONE")) {
                return "仅支持未加密的 HLS 片源。";
            } else if (begins(s, "#EXT-X-MAP:") || begins(s, "#EXT-X-BYTERANGE:") ||
                       begins(s, "#EXT-X-SKIP:") || s == "#EXT-X-GAP" || s == "#EXT-X-I-FRAMES-ONLY" ||
                       (s == "#EXT-X-DISCONTINUITY" && !p.paths.empty())) {
                return "仅支持连续、完整的 MPEG-TS 分段，无法播放此清单。";
            } else if (s == "#EXT-X-ENDLIST")
                p.end = true;
            else if (begins(s, "#EXTINF:"))
                segment = true;
            else if (s.front() != '#') {
                if (master) {
                    if (segment || !p.paths.empty())
                        return malformed;
                    if (rank >= 0 && (best < 0 || rank < best)) {
                        best = rank;
                        variant = resolve(p.base, s);
                    }
                    rank = -1;
                } else {
                    if (!segment || p.paths.size() >= maxItems)
                        return malformed;
                    p.paths.emplace_back(s);
                    segment = false;
                }
            }
        }
        if (master) {
            if (variant.empty())
                return "没有合适的 H.264 音画合一清晰度。";
            url = std::move(variant);
        } else {
            if (p.paths.empty() || segment)
                return malformed;
            dst = std::move(p);
            return {};
        }
    }
    return "HLS 清单嵌套过多或已取消。";
}
string fetch() {
    if (next < list.first || next - list.first >= list.paths.size())
        return "已错过直播窗口，请重新打开频道。";
    const auto url = resolve(list.base, list.paths[next - list.first]);
    string bytes, error;
    if (!https::get(url, bytes, error, maxSegment, referer))
        return error;
    if (bytes.size() < 3 * 188 || bytes.size() % 188 || bytes[0] != 0x47 || bytes[188] != 0x47 ||
        bytes[376] != 0x47)
        return "片源没有返回有效的 MPEG-TS 分段。";
    mutexLock(&lock);
    queue.push_back(std::move(bytes));
    mutexUnlock(&lock);
    ++next;
    return {};
}

string preload() {
    u64 idle = 0;
    while (!stopping) {
        mutexLock(&lock);
        while (queue.size() >= 3 && !stopping)
            condvarWait(&room, &lock);
        mutexUnlock(&lock);
        if (stopping)
            break;
        if (next < list.first + list.paths.size()) {
            auto error = fetch();
            if (!error.empty())
                return error;
            idle = 0;
        } else {
            if (list.end)
                break;
            if (!idle)
                idle = armGetSystemTick();
            if (armTicksToNs(armGetSystemTick() - idle) > std::max(30u, list.target * 3) * 1000000000ULL)
                return "直播清单长时间没有新画面，请稍后再试。";
            // Unchanged live playlists are polled at half the target duration.
            for (unsigned i = 0; i < list.target * 10 && !stopping; ++i)
                svcSleepThread(50000000);
            if (stopping)
                break;
            auto error = load(list.origin, list);
            if (!error.empty())
                return error;
            realtime = !list.end;
        }
    }
    return {};
}
void worker(void*) {
    auto error = preload();
    mutexLock(&lock);
    finished = true;
    failure = std::move(error);
    mutexUnlock(&lock);
}
} // namespace

void close() {
    if (active) {
        stopping = true;
        mutexLock(&lock);
        condvarWakeAll(&room);
        mutexUnlock(&lock);
        do {
            https::cancel();
        } while (R_FAILED(waitSingle(waiterForThread(&thread), 50000000)));
        threadWaitForExit(&thread);
        threadClose(&thread);
    }
    active = finished = false;
    realtime = false;
    offset = 0;
    queue.clear();
    list = {};
    referer.clear();
    failure.clear();
}
bool open(const string& url, const string& ref, string& error) {
    close();
    referer = ref;
    stopping = false;
    error = load(url, list);
    if (error.empty()) {
        realtime = !list.end;
        next = list.first + (realtime && list.paths.size() > 3 ? list.paths.size() - 3 : 0);
        error = fetch();
    }
    if (error.empty()) {
        if (R_SUCCEEDED(threadCreate(&thread, worker, nullptr, nullptr, 0x20000, 0x30, -2))) {
            if (R_SUCCEEDED(threadStart(&thread))) {
                active = true;
                return true;
            }
            threadClose(&thread);
        }
        error = "无法启动视频预读线程。";
    }
    close();
    return false;
}
int read(uint8_t* dst, int size) {
    if (!active || size < 0 || (!dst && size))
        return -1;
    if (!size)
        return 0;
    mutexLock(&lock);
    if (queue.empty())
        size = !finished ? -2 : failure.empty() ? 0 : -1;
    else {
        auto& data = queue.front();
        size = std::min(size, int(data.size() - offset));
        std::memcpy(dst, data.data() + offset, size);
        offset += size;
        if (offset == data.size()) {
            queue.pop_front();
            offset = 0;
            condvarWakeOne(&room);
        }
    }
    mutexUnlock(&lock);
    return size;
}
bool waiting() {
    mutexLock(&lock);
    bool value = active && queue.empty() && !finished;
    mutexUnlock(&lock);
    return value;
}
bool live() {
    return realtime;
}
string problem() {
    mutexLock(&lock);
    string result = failure;
    mutexUnlock(&lock);
    return result;
}
} // namespace hls
