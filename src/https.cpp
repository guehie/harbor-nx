#include <sys/socket.h>
#include "https.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <string_view>

namespace {
using std::string;
using View = std::string_view;
std::atomic<unsigned> cancellations{0};
Mutex lock{};
bool socketOwner = false;
unsigned users = 0;

bool number(View s, int64_t& n, int base = 10) {
    if (s.empty() || s.front() == '-')
        return false;
    auto r = std::from_chars(s.data(), s.data() + s.size(), n, base);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}
struct Address {
    string authority, host, port, path;
    bool parse(View url) {
        if (url.size() > 16384 || url.substr(0, 8) != "https://")
            return false;
        for (unsigned char c : url)
            if (c <= 32 || c >= 127 || c == '#' || c == '\\')
                return false;
        url.remove_prefix(8);
        auto sep = url.find_first_of("/?");
        authority = url.substr(0, sep);
        auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (host.empty() || host.size() > 253 || host.find('.') == string::npos)
            return false;
        for (View name = host;;) {
            auto dot = name.find('.');
            auto part = name.substr(0, dot);
            if (part.empty() || part.size() > 63 || part.front() == '-' || part.back() == '-' ||
                part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
                    View::npos)
                return false;
            if (dot == View::npos)
                break;
            name.remove_prefix(dot + 1);
        }
        port = colon == string::npos ? "443" : authority.substr(colon + 1);
        int64_t value;
        if (port.size() > 5 || !number(port, value) || !value || value > 65535)
            return false;
        path = sep == View::npos ? "/" : string(url.substr(sep));
        if (path.front() == '?')
            path.insert(0, 1, '/');
        return true;
    }
    string redirect(const string& to) const {
        if (to.rfind("//", 0) == 0)
            return "https:" + to;
        if (to.find(':') < to.find_first_of("/?"))
            return to; // parse() checks scheme again
        string base = "https://" + authority;
        if (to.front() == '/')
            return base + to;
        auto file = path.substr(0, path.find('?'));
        return base + (to.front() == '?' ? file : file.substr(0, file.rfind('/') + 1)) + to;
    }
};

// Check the actual address used by connect(), including every redirect target.
bool publicHost(const sockaddr* a) {
    auto ip = ntohl(reinterpret_cast<const sockaddr_in*>(a)->sin_addr.s_addr);
    return (ip >> 24) != 0 && (ip >> 24) != 10 && (ip >> 24) != 127 && (ip >> 22) != 0x191 &&
           (ip >> 16) != 0xa9fe && (ip >> 20) != 0xac1 && (ip >> 16) != 0xc0a8 && (ip >> 15) != 0x18c24 &&
           (ip >> 24) < 224;
}
u64 deadline(unsigned seconds) {
    return armGetSystemTick() + armNsToTicks(seconds * 1000000000ULL);
}

// getaddrinfo itself is blocking. Waiting on its worker keeps cancel and timeout effective.
struct Lookup {
    const Address& server;
    std::atomic<u32> handle{0};
    addrinfo* list = nullptr;
    static void resolve(void* arg) {
        auto& self = *static_cast<Lookup*>(arg);
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        self.handle = resolverGetCancelHandle();
        getaddrinfo(self.server.host.c_str(), self.server.port.c_str(), &hints, &self.list);
        self.handle = 0;
    }
    ~Lookup() {
        if (list)
            freeaddrinfo(list);
    }
};

struct Connection {
    unsigned token = 0;
    u64 expires = 0;
    bool acquired = false;
    int fd = -1, duplicate = -1;
    SslContext context{};
    SslConnection conn{};
    string buffered;
    int64_t length = -1, first = -1, last = -1, total = -1;
    bool chunked = false;

    bool acquire() {
        mutexLock(&lock);
        if (!users) {
            auto rc = socketInitializeDefault();
            socketOwner = R_SUCCEEDED(rc);
            if (socketOwner || R_VALUE(rc) == MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)) {
                if (R_SUCCEEDED(sslInitialize(1)))
                    acquired = true;
                else if (socketOwner)
                    socketExit();
            }
        } else
            acquired = true;
        if (acquired)
            ++users;
        mutexUnlock(&lock);
        return acquired;
    }
    void disconnect() {
        if (duplicate >= 0)
            ::close(duplicate);
        if (serviceIsActive(&conn.s))
            sslConnectionClose(&conn);
        if (serviceIsActive(&context.s))
            sslContextClose(&context);
        if (fd >= 0)
            ::close(fd);
        fd = duplicate = -1;
        buffered.clear();
        length = first = last = total = -1;
        chunked = false;
    }
    void release() {
        disconnect();
        if (!acquired)
            return;
        mutexLock(&lock);
        if (!--users) {
            sslExit();
            if (socketOwner)
                socketExit();
        }
        acquired = false;
        mutexUnlock(&lock);
    }
    ~Connection() {
        release();
    }
    bool running() const {
        return token == cancellations.load() && armGetSystemTick() < expires;
    }
    bool dial(addrinfo& a) {
        if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
            return false;
        if (connect(fd, a.ai_addr, a.ai_addrlen) == 0)
            return true;
        if (errno != EINPROGRESS && errno != EWOULDBLOCK)
            return false;
        pollfd p{fd, POLLOUT, 0};
        auto until = deadline(3);
        while (running() && armGetSystemTick() < until) {
            int rc = poll(&p, 1, 50);
            if (rc < 0 && errno != EINTR)
                break;
            if (rc > 0) {
                int err = 0;
                socklen_t len = sizeof(err);
                return (p.revents & POLLOUT) && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) && !err;
            }
        }
        return false;
    }
    template <class Op> bool perform(Op op) {
        auto until = deadline(5);
        while (running() && armGetSystemTick() < until) {
            auto rc = op();
            if (R_VALUE(rc) != MAKERESULT(123, 204))
                return R_SUCCEEDED(rc); // ssl::ResultIoWouldBlock
            svcSleepThread(3000000);
        }
        return false;
    }
    const char* establish(const Address& server) {
        Lookup dns{server};
        Thread worker{};
        if (R_FAILED(threadCreate(&worker, Lookup::resolve, &dns, nullptr, 0x10000, 0x30, -2)))
            return "无法准备域名查询。";
        if (R_FAILED(threadStart(&worker))) {
            threadClose(&worker);
            return "无法启动域名查询。";
        }
        auto until = deadline(5);
        while (R_FAILED(waitSingle(waiterForThread(&worker), 50000000))) {
            if (!running() || armGetSystemTick() >= until) {
                if (auto h = dns.handle.load())
                    resolverCancel(h);
            }
        }
        threadWaitForExit(&worker);
        threadClose(&worker);
        if (!dns.list)
            return "域名解析失败，请检查网络。";
        for (auto* a = dns.list; a && running(); a = a->ai_next) {
            if (a->ai_family != AF_INET || !publicHost(a->ai_addr))
                continue;
            fd = socket(AF_INET, SOCK_STREAM, 0);
            if (fd < 0)
                continue;
            if (dial(*a))
                break;
            ::close(fd);
            fd = -1;
        }
        if (fd < 0)
            return "无法连接到公网媒体服务器。";
        u32 versions = SslVersion_TlsV12;
        if (hosversionAtLeast(11, 0, 0))
            versions |= SslVersion_TlsV13;
        if (R_FAILED(sslCreateContext(&context, versions)) ||
            R_FAILED(sslContextCreateConnection(&context, &conn)) ||
            R_FAILED(sslConnectionSetOption(&conn, SslOptionType_DoNotCloseSocket, true)))
            return "无法初始化 TLS。";
        errno = 0;
        duplicate = socketSslConnectionSetSocketDescriptor(&conn, fd);
        constexpr u32 required =
            SslVerifyOption_PeerCa | SslVerifyOption_HostName | SslVerifyOption_DateCheck;
        u32 actual = 0;
        if ((duplicate < 0 && errno != ENOENT) ||
            R_FAILED(sslConnectionSetHostName(&conn, server.host.c_str(), server.host.size())) ||
            R_FAILED(sslConnectionSetVerifyOption(&conn, required)) ||
            R_FAILED(sslConnectionGetVerifyOption(&conn, &actual)) || (actual & required) != required ||
            R_FAILED(sslConnectionSetIoMode(&conn, SslIoMode_NonBlocking)) ||
            !perform([&] { return sslConnectionDoHandshake(&conn, nullptr, nullptr, nullptr, 0); }))
            return "HTTPS 握手或证书校验失败，请检查网络与主机日期。";
        return nullptr;
    }
    int receive(void* data, int n) {
        u32 got = 0;
        if (!perform([&] { return sslConnectionRead(&conn, data, n, &got); }) || got > u32(n))
            return -1;
        return int(got);
    }
    int read(void* data, int n) {
        if (buffered.empty())
            return receive(data, n);
        n = std::min(n, int(buffered.size()));
        std::memcpy(data, buffered.data(), n);
        buffered.erase(0, n);
        return n;
    }
    bool line(string& out, size_t& budget) {
        for (;;) {
            auto n = buffered.find("\r\n");
            if (n != string::npos) {
                if (n + 2 > budget)
                    return false;
                budget -= n + 2;
                out.assign(buffered, 0, n);
                buffered.erase(0, n + 2);
                return true;
            }
            if (buffered.size() >= budget)
                return false;
            char buf[4096];
            int got = receive(buf, sizeof(buf));
            if (got <= 0)
                return false;
            buffered.append(buf, got);
        }
    }
    string headers(int64_t start, string& location) {
        constexpr auto invalid = "HTTPS 响应头无效或超过 32 KiB。";
        size_t budget = 32768;
        string s;
        int64_t code;
        if (!line(s, budget) || s.size() < 12 ||
            (s.compare(0, 9, "HTTP/1.0 ") && s.compare(0, 9, "HTTP/1.1 ")) ||
            (s.size() > 12 && s[12] != ' ') || !number(View(s).substr(9, 3), code))
            return invalid;
        bool redirect = code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
        if (!redirect && code != (start < 0 ? 200 : 206)) {
            if (code == 200 && start >= 0)
                return "视频服务器不支持 Range 分段读取。";
            return "媒体服务器返回 HTTP " + std::to_string(code) + "。";
        }
        for (;;) {
            if (!line(s, budget))
                return invalid;
            if (s.empty())
                break;
            auto colon = s.find(':');
            if (!colon || colon == string::npos)
                return invalid;
            for (unsigned char c : s)
                if ((c < 32 && c != '\t') || c == 127)
                    return invalid;
            for (size_t i = 0; i < colon; ++i) {
                char& c = s[i];
                if (c <= 32 || c == 127)
                    return invalid;
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            }
            View name = View(s).substr(0, colon), v = View(s).substr(colon + 1);
            while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
                v.remove_prefix(1);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t'))
                v.remove_suffix(1);
            if (redirect) {
                if (name == "location") {
                    if (!location.empty() || v.empty())
                        return invalid;
                    location = v;
                }
                continue;
            }
            if (name == "content-length") {
                if (length >= 0 || !number(v, length))
                    return invalid;
            } else if (name == "content-range") {
                auto dash = v.find('-'), slash = v.find('/');
                if (start < 0 || first >= 0 || v.substr(0, 6) != "bytes " || dash == View::npos || dash < 7 ||
                    slash == View::npos || slash <= dash || !number(v.substr(6, dash - 6), first) ||
                    !number(v.substr(dash + 1, slash - dash - 1), last) ||
                    !number(v.substr(slash + 1), total))
                    return invalid;
            } else if (name == "transfer-encoding") {
                if (chunked || v != "chunked" || start >= 0)
                    return invalid;
                chunked = true;
            } else if (name == "content-encoding" && v != "identity")
                return "不支持压缩响应。";
        }
        if (redirect)
            return location.empty() ? invalid : "";
        if (length >= 0 && (chunked || int64_t(buffered.size()) > length))
            return invalid;
        if (start >= 0 && (first != start || last < first || last >= total || length != last - first + 1))
            return "远端视频分段范围不正确。";
        return {};
    }
    // start == -1 requests a whole response. All other offsets require 206.
    string request(string& url, const string& referer, int64_t start) {
        if (!acquired)
            token = cancellations.load(); // Keep cancellation across Range retries.
        expires = deadline(12);
        if (!referer.empty() && !https::valid(referer))
            return "来源地址无效。";
        if (!acquired && !acquire())
            return "无法启动网络服务。";
        for (int hop = 0; hop <= 4 && running(); ++hop) {
            disconnect();
            Address server;
            if (!server.parse(url))
                return "仅支持不含账号密码的 HTTPS 直链。";
            if (auto error = establish(server))
                return error;
            string query = "GET " + server.path + " HTTP/1.1\r\nHost: " + server.authority +
                           "\r\nUser-Agent: HarborVideo/1.0 (Nintendo Switch)\r\nAccept: */*\r\n"
                           "Accept-Encoding: identity\r\nConnection: close\r\n";
            if (!referer.empty())
                query += "Referer: " + referer + "\r\n";
            if (start >= 0)
                query += "Range: bytes=" + std::to_string(start) + "-\r\n";
            query += "\r\n";
            for (size_t sent = 0; sent < query.size();) {
                u32 n = 0;
                if (!perform([&] {
                        return sslConnectionWrite(&conn, query.data() + sent, query.size() - sent, &n);
                    }) ||
                    !n || n > query.size() - sent)
                    return "发送 HTTPS 请求失败。";
                sent += n;
            }
            string location;
            auto err = headers(start, location);
            if (!err.empty() || location.empty())
                return err;
            url = server.redirect(location);
        }
        return running() ? "HTTPS 重定向次数过多。" : "HTTPS 请求超时或已取消。";
    }
    const char* body(string& out, size_t limit) {
        constexpr auto tooLarge = "网络响应超过允许大小。";
        constexpr auto interrupted = "读取超时或网络连接中断。";
        constexpr auto malformed = "HTTPS 分块响应异常。";
        if (length >= 0 && uint64_t(length) > limit)
            return tooLarge;
        if (length > 0)
            out.reserve(size_t(length));
        expires = deadline(24);
        size_t overhead = 256 * 1024;
        char buf[16384];
        do {
            int64_t left = length;
            string s;
            if (chunked) {
                if (!line(s, overhead) || !number(View(s).substr(0, s.find(';')), left, 16))
                    return malformed;
                if (!left) {
                    do {
                        if (!line(s, overhead))
                            return malformed;
                    } while (!s.empty());
                    return nullptr;
                }
                if (uint64_t(left) > limit - out.size())
                    return tooLarge;
            }
            while (left) {
                int n = read(buf, left < 0 ? sizeof(buf) : std::min<int64_t>(sizeof(buf), left));
                if (!n && left < 0)
                    return nullptr;
                if (n <= 0)
                    return interrupted;
                if (size_t(n) > limit - out.size())
                    return tooLarge;
                out.append(buf, n);
                if (left > 0)
                    left -= n;
            }
            if (chunked && (!line(s, overhead) || !s.empty()))
                return malformed;
        } while (chunked);
        return nullptr;
    }
};
} // namespace

namespace https {
bool valid(const string& url) {
    Address address;
    return address.parse(url);
}
void cancel() {
    ++cancellations;
}
bool get(const string& url, string& body, string& error, size_t maxBytes, const string& referer,
         string* finalUrl) {
    string target = url;
    body.clear();
    Connection conn;
    error = conn.request(target, referer, -1);
    if (error.empty()) {
        if (auto err = conn.body(body, maxBytes)) {
            error = err;
            body.clear();
        }
    }
    if (finalUrl)
        *finalUrl = error.empty() ? target : string{};
    return error.empty();
}
} // namespace https

namespace remote {
namespace {
Connection conn;
string target, ref, failure;
int64_t position = 0, total = -1;
bool range(int64_t pos, string& error) {
    error = conn.request(target, ref, pos);
    if (error.empty() && total >= 0 && total != conn.total)
        error = "远端视频大小已改变，请重新打开。";
    if (!error.empty()) {
        conn.disconnect();
        return false;
    }
    position = pos;
    total = conn.total;
    return true;
}
} // namespace
void close() {
    conn.release();
    target.clear();
    ref.clear();
    failure.clear();
    position = 0;
    total = -1;
}
bool open(const string& url, const string& referer, string& error) {
    close();
    target = url;
    ref = referer;
    if (range(0, error))
        return true;
    close();
    return false;
}
int64_t size() {
    return total;
}
string problem() {
    return failure;
}
bool seek(int64_t absolute) {
    failure.clear();
    if (absolute < 0 || absolute > total) {
        failure = "跳转位置超出视频范围。";
        return false;
    }
    if (absolute == total) {
        conn.disconnect();
        position = total;
        return true;
    }
    if (absolute == position && conn.fd >= 0)
        return true;
    return range(absolute, failure);
}
int read(uint8_t* data, int n) {
    if (total < 0 || n < 0 || (!data && n))
        return -1;
    if (!n || position == total) {
        failure.clear();
        return 0;
    }
    if (conn.fd < 0)
        return -1;
    if (position > conn.last && !range(position, failure))
        return -1;
    auto receive = [&] {
        conn.expires = deadline(5);
        return conn.read(data, int(std::min<int64_t>(n, conn.last - position + 1)));
    };
    int got = receive();
    // A paused CDN stream may have expired. Resume once at the first unread byte.
    if (got <= 0 && conn.token == cancellations.load()) {
        if (!range(position, failure))
            return -1;
        got = receive();
    }
    if (got <= 0) {
        failure =
            conn.token != cancellations.load() ? "已取消播放。" : "视频连接中断，重新连接后仍无法读取。";
        conn.disconnect();
        return -1;
    }
    failure.clear();
    position += got;
    if (position == total)
        conn.disconnect();
    return got;
}
} // namespace remote
