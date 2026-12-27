#include "stream.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <string_view>

namespace stream {
namespace {
using std::string;
using View = std::string_view;
struct Target {
    sockaddr_in address{};
    string host, path;
};
Target target;
int fd = -1;
bool owner = false;
int64_t total = -1, position = 0, endOffset = 0;
string buffered; // payload arriving in the same packet as the response headers

bool decimal(View s, int64_t& value) {
    if (s.empty() || s.front() < '0' || s.front() > '9')
        return false;
    auto r = std::from_chars(s.data(), s.data() + s.size(), value);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}
int nibble(unsigned char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
bool parse(View url, Target& t) {
    if (url.size() > 2048 || url.substr(0, 7) != "http://")
        return false;
    url.remove_prefix(7);
    auto slash = url.find('/');
    if (slash == View::npos || slash + 1 == url.size() || url[slash + 1] == '/')
        return false;
    auto host = url.substr(0, slash);
    auto colon = host.find(':');
    int64_t port = 80;
    if (colon != View::npos &&
        (host.size() - colon > 6 || !decimal(host.substr(colon + 1), port) || port < 1 || port > 65535))
        return false;
    auto addr = host.substr(0, colon);
    uint32_t ip = 0;
    for (int i = 0; i < 4; ++i) {
        auto dot = addr.find('.');
        if ((dot == View::npos) != (i == 3))
            return false;
        auto part = addr.substr(0, dot);
        int64_t octet;
        if (part.size() > 3 || (part.size() > 1 && part.front() == '0') || !decimal(part, octet) ||
            octet > 255)
            return false;
        ip = (ip << 8) | uint32_t(octet);
        if (i != 3)
            addr.remove_prefix(dot + 1);
    }
    if ((ip >> 24) != 10 && (ip >> 20) != 0xAC1 && (ip >> 16) != 0xC0A8)
        return false;
    t.host = host;
    t.address.sin_len = sizeof(t.address);
    t.address.sin_family = AF_INET;
    t.address.sin_addr.s_addr = htonl(ip);
    t.address.sin_port = htons(static_cast<uint16_t>(port));
    constexpr char hex[] = "0123456789ABCDEF";
    for (size_t i = slash; i < url.size(); ++i) {
        unsigned char c = url[i];
        if (c < 32 || c == 127 || c == '?' || c == '#' || c == '\\')
            return false;
        if (c == '%') {
            if (i + 2 >= url.size())
                return false;
            int hi = nibble(url[i + 1]), lo = nibble(url[i + 2]);
            if (hi < 2 || lo < 0 || hi * 16 + lo == 127)
                return false;
            t.path += url.substr(i, 3);
            i += 2;
        } else if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   std::strchr("/-._~!$&'()*+,;=:@", c))
            t.path += char(c);
        else {
            t.path += '%';
            t.path += hex[c >> 4];
            t.path += hex[c & 15];
        }
    }
    return true;
}

void disconnect() {
    if (fd >= 0)
        ::close(fd);
    fd = -1;
    buffered.clear();
}
bool ready(short events, u64 until) {
    pollfd p{fd, events, 0};
    for (;;) {
        u64 now = armGetSystemTick();
        if (now >= until)
            return false;
        int ms = int(armTicksToNs(until - now) / 1000000) + 1;
        int rc = ::poll(&p, 1, ms);
        if (rc >= 0)
            return rc > 0 && (p.revents & events);
        if (errno != EINTR)
            return false;
    }
}
bool retryable() {
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}
bool dial(u64 until) {
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        return false;
    if (connect(fd, reinterpret_cast<sockaddr*>(&target.address), sizeof(target.address)) == 0)
        return true;
    if ((errno != EINPROGRESS && errno != EWOULDBLOCK) || !ready(POLLOUT, until))
        return false;
    int error = 0;
    socklen_t len = sizeof(error);
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && !error;
}
int receive(void* data, int n, u64 until) {
    while (armGetSystemTick() < until) {
        int count = recv(fd, data, n, 0);
        if (count >= 0)
            return count;
        if (!retryable() || !ready(POLLIN, until))
            break;
    }
    return -1;
}
bool matches(View s, View lower) {
    if (s.size() != lower.size())
        return false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c != lower[i])
            return false;
    }
    return true;
}
const char* headers(View h, int64_t start) {
    constexpr auto malformed = "服务器返回的 HTTP 响应头无效。";
    auto eol = h.find("\r\n");
    auto status = h.substr(0, eol);
    if (eol == View::npos || status.size() < 12 ||
        (status.substr(0, 9) != "HTTP/1.1 " && status.substr(0, 9) != "HTTP/1.0 ") ||
        (status.size() > 12 && status[12] != ' '))
        return malformed;
    auto code = status.substr(9, 3);
    if (code.front() == '3')
        return "请使用文件直链，不跟随重定向。";
    if (code == "401" || code == "403")
        return "服务器拒绝访问。仅支持无须登录的媒体文件。";
    if (code == "404")
        return "未找到媒体文件，请检查路径。";
    if (code != "206")
        return "服务器需要支持 HTTP Range 分段读取并返回 206。";
    h.remove_prefix(eol + 2);
    int64_t length = -1, first = -1, last = -1, size = -1;
    while (!h.empty()) {
        eol = h.find("\r\n");
        if (eol == View::npos || !eol)
            return malformed;
        auto line = h.substr(0, eol);
        h.remove_prefix(eol + 2);
        auto colon = line.find(':');
        if (colon == View::npos || !colon)
            return malformed;
        auto name = line.substr(0, colon), v = line.substr(colon + 1);
        for (unsigned char c : name)
            if (c <= 32 || c >= 127)
                return malformed;
        for (unsigned char c : v)
            if ((c < 32 && c != '\t') || c == 127)
                return malformed;
        while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
            v.remove_prefix(1);
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t'))
            v.remove_suffix(1);
        if (matches(name, "content-length")) {
            if (length >= 0 || !decimal(v, length))
                return malformed;
        } else if (matches(name, "content-range")) {
            auto dash = v.find('-'), slash = v.find('/');
            if (first >= 0 || !matches(v.substr(0, 6), "bytes ") || dash == View::npos || dash < 7 ||
                slash == View::npos || slash <= dash || !decimal(v.substr(6, dash - 6), first) ||
                !decimal(v.substr(dash + 1, slash - dash - 1), last) || !decimal(v.substr(slash + 1), size))
                return malformed;
        } else if (matches(name, "transfer-encoding") ||
                   (matches(name, "content-encoding") && !matches(v, "identity"))) {
            return "请使用带 Content-Length 的原始文件，不支持压缩或分块传输。";
        }
    }
    if (length < 1 || first != start || last < first || last >= size || length != last - first + 1)
        return "缺少有效的 Content-Length 或 Content-Range。";
    if (total >= 0 && size != total)
        return "远端文件大小已改变，请重新打开。";
    total = size;
    position = start;
    endOffset = last + 1;
    return nullptr;
}

// One budget covers TCP setup, sending the request and the entire header.
const char* request(int64_t start, u64 until) {
    disconnect();
    if (!dial(until))
        return "连接超时或失败，请检查局域网地址、端口和服务器。";
    string get =
        "GET " + target.path + " HTTP/1.1\r\nHost: " + target.host +
        "\r\nAccept-Encoding: identity\r\nConnection: close\r\nRange: bytes=" + std::to_string(start) +
        "-\r\n\r\n";
    for (size_t sent = 0; sent < get.size();) {
        int n = send(fd, get.data() + sent, get.size() - sent, MSG_NOSIGNAL);
        if (n > 0)
            sent += n;
        else if (!n || !retryable() || !ready(POLLOUT, until))
            return "无法向媒体服务器发送请求。";
    }
    constexpr size_t limit = 16384;
    char buf[4096];
    string wire;
    while (wire.size() < limit) {
        size_t old = wire.size();
        int n = receive(buf, sizeof(buf), until);
        if (n <= 0)
            return "读取响应头超时或服务器已断开连接。";
        wire.append(buf, n);
        auto end = wire.find("\r\n\r\n", old > 3 ? old - 3 : 0);
        if (end == string::npos)
            continue;
        if (end + 4 > limit)
            break;
        if (auto e = headers(View(wire).substr(0, end + 2), start))
            return e;
        buffered = wire.substr(end + 4);
        if (int64_t(buffered.size()) > endOffset - position)
            return "响应数据超过声明长度。";
        return nullptr;
    }
    return "HTTP 响应头超过 16 KiB。";
}
} // namespace

bool valid(const string& url) {
    Target t;
    return parse(url, t);
}
void close() {
    disconnect();
    target = {};
    total = -1;
    position = endOffset = 0;
    if (owner)
        socketExit();
    owner = false;
}
bool open(const string& url, string& error) {
    close();
    error.clear();
    if (!parse(url, target)) {
        error = "请输入 http://内网IPv4地址[:端口]/文件路径，不含账号或查询参数。";
        return false;
    }
    Result rc = socketInitializeDefault();
    owner = R_SUCCEEDED(rc);
    if (!owner && R_VALUE(rc) != MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)) {
        error = "无法初始化网络服务。";
        return false;
    }
    if (auto e = request(0, armGetSystemTick() + armNsToTicks(3000000000ULL))) {
        error = e;
        close();
        return false;
    }
    return true;
}
int64_t size() {
    return total;
}
bool seek(int64_t absolute) {
    if (absolute < 0 || absolute > total)
        return false;
    if (absolute == total) {
        disconnect();
        position = endOffset = total;
        return true;
    }
    if (absolute == position && fd >= 0)
        return true;
    if (request(absolute, armGetSystemTick() + armNsToTicks(3000000000ULL))) {
        disconnect();
        return false;
    }
    return true;
}
int read(uint8_t* data, int n) {
    if (total < 0 || n < 0 || (!data && n))
        return -1;
    if (!n || position == total)
        return 0;
    if (fd < 0)
        return -1;
    u64 until = armGetSystemTick() + armNsToTicks(1500000000ULL);
    // A server may cap a single Range response before the end of the file.
    if (position == endOffset && request(position, until)) {
        disconnect();
        return -1;
    }
    n = int(std::min<int64_t>(n, endOffset - position));
    if (!buffered.empty()) {
        n = std::min(n, int(buffered.size()));
        std::memcpy(data, buffered.data(), n);
        buffered.erase(0, n);
    } else {
        n = receive(data, n, until);
        if (n <= 0) {
            disconnect();
            return -1;
        } // premature EOF
    }
    position += n;
    if (position == total)
        disconnect();
    return n;
}
} // namespace stream
