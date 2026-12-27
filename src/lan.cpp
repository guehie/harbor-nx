#include "ui.hpp"
#include "lan_page.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace netlife {
bool acquire();
void release();
} // namespace netlife
namespace transfer {
bool active();
}
namespace app {
bool downloading();
}
namespace lan {
bool running();
void stop();
namespace {
using namespace ui;
constexpr unsigned port = 8080;
constexpr size_t fileLimit = 64 * 1024 * 1024;
const string root = "sdmc:/Transfer";
int server = -1;
bool networkOwned{}, nifmOwned{};
u32 address{}, mask{};
u64 lastAuth{}, lastNetworkCheck{};
string host, token, note;
unsigned failures{};
enum class Phase { Header, Upload, Verify, Send };
struct Client {
    int socket = -1, file = -1;
    Phase phase = Phase::Header;
    u64 started{}, activity{};
    bool authenticated{};
    string header, output, title, stage;
    size_t offset{}, total{}, remaining{};
    Sha256Context digest{};
    u8 expected[SHA256_HASH_SIZE]{};
};
Client c;
alignas(4096) static u8 buffer[64 * 1024];

string randomHex() {
    return fmt("%016llx", (unsigned long long)randomGet64());
}
bool local(u32 addr) {
    const u32 ip = ntohl(addr);
    return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}
bool nonblocking(int fd) {
    return fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
}
bool idleError() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
void closeFile() {
    if (c.file >= 0) {
        close(c.file);
        c.file = -1;
    }
    if (!c.stage.empty()) {
        std::remove(c.stage.c_str());
        c.stage.clear();
    }
}
void disconnect() {
    closeFile();
    if (c.socket >= 0)
        close(c.socket);
    c = {};
}
void interrupt() {
    if (!c.stage.empty())
        note = "上传中断，未保存目标文件";
    else if (c.file >= 0)
        note = "下载连接中断";
    disconnect();
}
string lower(string value) {
    for (auto& ch : value)
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
    return value;
}
// Only regular files represented by one canonical UTF-8 path component.
// Reject separators, controls, ambiguous filesystem aliases and hidden stages.
bool valid(const string& name) {
    if (name.empty() || name.size() > 240 || name.front() == '.' || name.front() == ' ' ||
        name.back() == '.' || name.back() == ' ' || name.find_first_of("/\\:\"<>|*?~") != string::npos)
        return false;
    for (size_t i = 0; i < name.size();) {
        unsigned a = (u8)name[i++];
        if (a < 32 || a == 127)
            return false;
        if (a < 128)
            continue;
        if (a < 194 || a > 244)
            return false;
        unsigned count = a < 224 ? 1 : a < 240 ? 2 : 3;
        if (i + count > name.size())
            return false;
        unsigned b = (u8)name[i];
        if ((a == 224 && b < 160) || (a == 237 && b >= 160) || (a == 240 && b < 144) ||
            (a == 244 && b >= 144))
            return false;
        while (count--)
            if (((u8)name[i++] & 192) != 128)
                return false;
    }
    return true;
}
string encode(const string& s) {
    const char h[] = "0123456789ABCDEF";
    string enc;
    for (unsigned char b : s)
        if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '-' ||
            b == '_' || b == '.')
            enc += char(b);
        else {
            enc += '%';
            enc += h[b >> 4];
            enc += h[b & 15];
        }
    return enc;
}
string decode(const string& s) {
    auto digit = [](char ch) {
        return ch >= '0' && ch <= '9'   ? ch - '0'
               : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
               : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                                        : -1;
    };
    string name;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '%')
            name += s[i];
        else {
            if (i + 2 >= s.size())
                return {};
            int hi = digit(s[i + 1]), lo = digit(s[i + 2]);
            if (hi < 0 || lo < 0)
                return {};
            name += char(hi * 16 + lo);
            i += 2;
        }
    }
    return valid(name) ? name : string{};
}
void response(string status, string mime, size_t length, string extra = "") {
    c.phase = Phase::Send;
    c.offset = 0;
    c.output = "HTTP/1.1 " + status + "\r\nContent-Type: " + mime +
               fmt("\r\nContent-Length: %llu\r\n", (unsigned long long)length) +
               "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
               "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
               "Cross-Origin-Resource-Policy: same-origin\r\n" +
               extra + "\r\n";
}
void message(string status, const string& text) {
    closeFile();
    response(status, "text/plain; charset=utf-8", text.size());
    c.output += text;
}
void bad() {
    message("400 Bad Request", "请求格式不受支持。");
}
void landing() {
    string nonce = randomHex() + randomHex(), html = pageHtml;
    for (auto p = html.find("@NONCE@"); p != string::npos; p = html.find("@NONCE@"))
        html.replace(p, 7, nonce);
    response("200 OK", "text/html; charset=utf-8", html.size(),
             "Content-Security-Policy: default-src 'none'; frame-ancestors 'none'; base-uri 'none'; "
             "form-action 'none'; connect-src 'self'; img-src data:; script-src 'nonce-" +
                 nonce + "'; style-src 'nonce-" + nonce + "'\r\n");
    c.output += html;
}
bool ordinary(const string& p, struct stat& s) {
    return !stat(p.c_str(), &s) && S_ISREG(s.st_mode) && s.st_size >= 0 && (u64)s.st_size <= fileLimit;
}
void listing() {
    DIR* dir = opendir(root.c_str());
    if (!dir) {
        message("503 Unavailable", "传输目录不可用。");
        return;
    }
    string json = "{\"files\":[";
    bool partial = false;
    unsigned count = 0;
    while (auto* e = readdir(dir)) {
        string n = e->d_name;
        if (n == "." || n == "..")
            continue;
        if (++count > 256) {
            partial = true;
            break;
        }
        if (!valid(n)) {
            partial = true;
            continue;
        }
        struct stat st{};
        if (!ordinary(root + "/" + n, st)) {
            partial = true;
            continue;
        }
        if (json.back() == ']')
            json += ',';
        json += "[\"" + encode(n) + "\"," + fmt("%u", (unsigned)st.st_size) + "]";
    }
    closedir(dir);
    json += partial ? "],\"partial\":true}" : "],\"partial\":false}";
    response("200 OK", "application/json; charset=utf-8", json.size());
    c.output += json;
}
void download() {
    auto p = root + "/" + c.title;
    struct stat st{};
    if (!ordinary(p, st) || (c.file = open(p.c_str(), O_RDONLY)) < 0) {
        message("404 Not Found", "文件不可用或超过 64 MiB。");
        return;
    }
    c.remaining = c.total = (size_t)st.st_size;
    response("200 OK", "application/octet-stream", c.total,
             "Content-Disposition: attachment; filename=\"download.bin\"; filename*=UTF-8''" +
                 encode(c.title) +
                 "\r\n"
                 "Content-Security-Policy: default-src 'none'; sandbox\r\n");
}
void failedUpload() {
    note = "上传未完成，请检查空间和同名文件";
    message("500 Storage Error", "写入或回读核对失败，原有文件保留。");
}
void consume(const void* data, size_t size) {
    if (size > c.remaining) {
        bad();
        return;
    }
    if (size && write(c.file, data, size) != (ssize_t)size) {
        failedUpload();
        return;
    }
    if (size)
        sha256ContextUpdate(&c.digest, data, size);
    c.remaining -= size;
    if (c.remaining)
        return;
    if (fsync(c.file)) {
        failedUpload();
        return;
    }
    int fd = c.file;
    c.file = -1;
    if (close(fd) || (c.file = open(c.stage.c_str(), O_RDONLY)) < 0) {
        failedUpload();
        return;
    }
    sha256ContextGetHash(&c.digest, c.expected);
    sha256ContextCreate(&c.digest);
    c.phase = Phase::Verify;
    c.remaining = c.total;
}
void verify() {
    if (c.remaining) {
        const auto n = std::min(c.remaining, sizeof buffer);
        if (read(c.file, buffer, n) != (ssize_t)n) {
            failedUpload();
            return;
        }
        sha256ContextUpdate(&c.digest, buffer, n);
        c.remaining -= n;
        c.activity = armGetSystemTick();
        return;
    }
    u8 actual[SHA256_HASH_SIZE];
    sha256ContextGetHash(&c.digest, actual);
    if (std::memcmp(actual, c.expected, sizeof actual) || read(c.file, buffer, 1) != 0) {
        failedUpload();
        return;
    }
    close(c.file);
    c.file = -1;
    auto path = root + "/" + c.title;
    // libnx rename() uses fsFsRenameFile, which also rejects existing targets.
    if (exists(path) || std::rename(c.stage.c_str(), path.c_str())) {
        message("409 Conflict", "目标已存在或改名失败，未覆盖。");
        return;
    }
    c.stage.clear();
    note = "上传已核对  " + c.title;
    message("201 Created", "上传并回读核对完成。");
}
void upload(size_t size, const string& initial) {
    if (exists(root + "/" + c.title)) {
        message("409 Conflict", "主机已存在同名文件，请改名再试。");
        return;
    }
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    static const char path[FS_MAX_PATH] = "/Transfer";
    s64 free = 0;
    if (!sd || R_FAILED(fsFsGetFreeSpace(sd, path, &free)) || free < (s64)size + 65536) {
        message("507 Insufficient Storage", "SD 卡可用空间不足。");
        return;
    }
    string temp = root + "/.harbor-" + randomHex() + ".part";
    c.file = open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (c.file < 0) {
        failedUpload();
        return;
    }
    c.stage = temp;
    c.phase = Phase::Upload;
    c.remaining = c.total = size;
    sha256ContextCreate(&c.digest);
    consume(initial.data(), initial.size());
}
// One HTTP/1.1 request per connection. Only the static pairing page is public.
void dispatch(size_t end) {
    const string h = c.header.substr(0, end + 2), payload = c.header.substr(end + 4);
    c.header.clear();
    size_t stop = h.find("\r\n");
    if (stop == string::npos) {
        bad();
        return;
    }
    auto first = h.substr(0, stop);
    auto space = first.find(' '), suffix = first.find(' ', space + 1);
    if (space == string::npos || suffix == string::npos || first.substr(suffix) != " HTTP/1.1") {
        bad();
        return;
    }
    string method = first.substr(0, space), path = first.substr(space + 1, suffix - space - 1);
    if ((method != "GET" && method != "PUT") || path.empty() || path.size() > 760 || path[0] != '/' ||
        path.find_first_of("?#") != string::npos) {
        bad();
        return;
    }
    string key;
    bool hasHost = false, hasOrigin = false, hasLength = false, hasKey = false;
    size_t length = 0;
    for (size_t pos = stop + 2; pos < h.size(); pos = stop + 2) {
        stop = h.find("\r\n", pos);
        auto colon = h.find(':', pos);
        if (stop == string::npos || colon == pos || colon >= stop) {
            bad();
            return;
        }
        auto name = lower(h.substr(pos, colon - pos));
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != string::npos) {
            bad();
            return;
        }
        size_t start = colon + 1;
        while (start < stop && (h[start] == ' ' || h[start] == '\t'))
            start++;
        string value = h.substr(start, stop - start);
        for (unsigned char ch : value)
            if (ch < 32 || ch == 127) {
                bad();
                return;
            }
        if (name == "host") {
            if (hasHost || value != host) {
                bad();
                return;
            }
            hasHost = true;
        } else if (name == "origin") {
            if (hasOrigin || value != "http://" + host) {
                bad();
                return;
            }
            hasOrigin = true;
        } else if (name == "x-harbor-key") {
            if (hasKey) {
                bad();
                return;
            }
            key = value;
            hasKey = true;
        } else if (name == "content-length") {
            if (hasLength || value.empty() || value.size() > 10 ||
                value.find_first_not_of("0123456789") != string::npos) {
                bad();
                return;
            }
            hasLength = true;
            for (char ch : value)
                length = length * 10 + (ch - '0');
            if (length > fileLimit) {
                message("413 Too Large", "单个文件最大 64 MiB。");
                return;
            }
        } else if (name == "transfer-encoding" || name == "content-encoding" || name == "expect") {
            bad();
            return;
        }
    }
    if (!hasHost || payload.size() > length || (method == "GET" && length) ||
        (method == "PUT" && !hasLength)) {
        bad();
        return;
    }
    if (method == "GET" && path == "/") {
        landing();
        return;
    }
    if (key != token) {
        if (++failures >= 10) {
            failures = 0;
            token = randomHex();
            note = "错误次数过多，已更换临时码";
        }
        message("403 Forbidden", "需要有效的临时码。");
        return;
    }
    failures = 0;
    c.authenticated = true;
    lastAuth = armGetSystemTick();
    if (method == "GET" && path == "/api/list") {
        listing();
        return;
    }
    if (path.compare(0, 6, "/file/") || (c.title = decode(path.substr(6))).empty()) {
        message("400 Bad Request", "仅支持传输目录内单个非隐藏文件，请使用简单文件名。");
        return;
    }
    if (method == "GET")
        download();
    else
        upload(length, payload);
}
bool pump() {
    if (c.phase == Phase::Verify) {
        verify();
        return true;
    }
    if (c.phase == Phase::Send) {
        if (c.offset >= c.output.size()) {
            if (c.file < 0 || !c.remaining) {
                if (c.file >= 0)
                    note = "下载数据已发送  " + c.title;
                disconnect();
                return false;
            }
            auto n = std::min(c.remaining, sizeof buffer);
            if (read(c.file, buffer, n) != (ssize_t)n) {
                interrupt();
                return false;
            }
            c.output.assign((const char*)buffer, n);
            c.remaining -= n;
            c.offset = 0;
        }
        auto sent = send(c.socket, c.output.data() + c.offset,
                         std::min(c.output.size() - c.offset, sizeof buffer), 0);
        if (sent <= 0) {
            if (!sent || !idleError())
                interrupt();
            return false;
        }
        c.offset += sent;
    } else {
        size_t limit = c.phase == Phase::Header ? 8192 : std::min(c.remaining, sizeof buffer);
        auto n = recv(c.socket, buffer, limit, 0);
        if (n <= 0) {
            if (!n || !idleError())
                interrupt();
            return false;
        }
        if (c.phase == Phase::Upload)
            consume(buffer, (size_t)n);
        else {
            c.header.append((const char*)buffer, (size_t)n);
            auto end = c.header.find("\r\n\r\n");
            if (end != string::npos && end <= 8192)
                dispatch(end);
            else if (c.header.size() > 8192)
                bad();
        }
    }
    c.activity = armGetSystemTick();
    if (c.authenticated)
        lastAuth = c.activity;
    return true;
}
void errorStop(const string& text) {
    stop();
    toast(text);
}
void start() {
    if (running())
        return;
    if (app::downloading()) {
        toast("请等待下载结束");
        return;
    }
    if (transfer::active()) {
        toast("请先关闭 USB 传输");
        return;
    }
    networkOwned = netlife::acquire();
    if (!networkOwned) {
        toast("无法初始化网络");
        return;
    }
    nifmOwned = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    if (!nifmOwned || R_FAILED(nifmGetCurrentIpConfigInfo(&address, &mask, nullptr, nullptr, nullptr)) ||
        !local(address) || !mask || !ntohl(~mask) || (ntohl(~mask) & (ntohl(~mask) + 1))) {
        errorStop("请连接可信的家庭局域网后重试");
        return;
    }
    if (!isDir(root) && mkdir(root.c_str(), 0755)) {
        errorStop("无法建立 /Transfer 目录");
        return;
    }
    server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int one = 1;
    if (server >= 0)
        setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = address;
    a.sin_port = htons(port);
    char ip[INET_ADDRSTRLEN]{};
    if (server < 0 || !nonblocking(server) || bind(server, (sockaddr*)&a, sizeof a) < 0 ||
        listen(server, 3) < 0 || !inet_ntop(AF_INET, &a.sin_addr, ip, sizeof ip)) {
        errorStop("无法监听局域网端口 8080");
        return;
    }
    host = string(ip) + fmt(":%u", port);
    token = randomHex();
    lastAuth = lastNetworkCheck = armGetSystemTick();
    failures = 0;
    note = "等待浏览器连接";
    toast("局域网传输已开启");
}
string shortCode() {
    return token.substr(0, 4) + " " + token.substr(4, 4) + " " + token.substr(8, 4) + " " +
           token.substr(12, 4);
}
void rotate() {
    if (!running())
        return;
    if (!c.stage.empty() || c.file >= 0) {
        toast("请等待当前传输结束");
        return;
    }
    disconnect();
    failures = 0;
    token = randomHex();
    lastAuth = armGetSystemTick();
    note = "旧码已失效";
}
} // namespace

bool running() {
    return server >= 0;
}
void stop() {
    disconnect();
    if (server >= 0) {
        close(server);
        server = -1;
    }
    if (nifmOwned) {
        nifmExit();
        nifmOwned = false;
    }
    if (networkOwned) {
        netlife::release();
        networkOwned = false;
    }
    token.clear();
    host.clear();
    note.clear();
}
void tick() {
    if (!running())
        return;
    auto now = armGetSystemTick();
    if (transfer::active()) {
        errorStop("已关闭局域网传输");
        return;
    }
    if (now - lastAuth > armNsToTicks(600'000'000'000ULL)) {
        errorStop("局域网传输闲置超时，已关闭");
        return;
    }
    if (now - lastNetworkCheck > armNsToTicks(5'000'000'000ULL)) {
        u32 addr = 0, subnet = 0;
        lastNetworkCheck = now;
        if (R_FAILED(nifmGetCurrentIpConfigInfo(&addr, &subnet, nullptr, nullptr, nullptr)) ||
            addr != address || mask != subnet) {
            errorStop("局域网发生变化，传输已关闭");
            return;
        }
    }
    if (c.socket < 0) {
        sockaddr_in peer{};
        socklen_t len = sizeof peer;
        int fd = accept(server, (sockaddr*)&peer, &len);
        if (fd < 0)
            return;
        if (peer.sin_family != AF_INET || !local(peer.sin_addr.s_addr) ||
            ((peer.sin_addr.s_addr ^ address) & mask) || !nonblocking(fd)) {
            close(fd);
            return;
        }
        c.socket = fd;
        c.started = c.activity = now;
    }
    if (now - c.activity > armNsToTicks(c.authenticated ? 30'000'000'000ULL : 3'000'000'000ULL) ||
        now - c.started > armNsToTicks(c.authenticated ? 600'000'000'000ULL : 8'000'000'000ULL)) {
        interrupt();
        return;
    }
    for (int i = 0; i < 6 && pump(); ++i)
        if (armTicksToNs(armGetSystemTick() - now) > 7'000'000)
            break;
}
ui::Item card() {
    if (!running())
        return {"局域网传输",
                "浏览器上传与下载",
                "已关闭",
                "电脑或手机连接",
                "同一局域网内，用浏览器打开主机显示的地址并输入临时码。\n仅共享 /Transfer "
                "顶层普通文件，每个最大 64 MiB，不覆盖同名文件。\n明文 HTTP，仅限可信网络。",
                {"开启", [] {
                     confirm("开启局域网传输？",
                             "临时码和文件使用明文 HTTP。只在可信局域网使用。\n会创建或共享 "
                             "/Transfer，允许上传新文件和下载已有文件。\n闲置 10 分钟后自动关闭。",
                             "开启", start);
                 }}};
    auto state = note;
    if (c.file >= 0) {
        const char* verb = c.phase == Phase::Verify ? "核对" : c.phase == Phase::Upload ? "接收" : "发送";
        state = fmt("%s %d%%  ", verb, c.total ? int((c.total - c.remaining) * 100 / c.total) : 0) + c.title;
    }
    return {
        "局域网传输",
        host,
        "已开启",
        "在同网段浏览器中打开",
        "http://" + host + "/\n临时码  " + shortCode() + "\n\n" + state +
            "\n/Transfer  ·  每个文件 64 MiB\n明文 HTTP，闲置 10 分钟关闭。",
        {"关闭", [] { confirm("关闭局域网传输？", "未完成的传输会中断，临时码立即失效。", "关闭", stop); }},
        {"换临时码", rotate}};
}
} // namespace lan
