// Public release checks and verified standalone NRO downloads. No credentials.
#include <switch.h>
#include <sys/socket.h>
#include <netdb.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#define JSMN_STATIC
#define JSMN_STRICT
#include "jsmn.h"

// The LAN server and the update worker may be active at the same time.
namespace netlife {
static Mutex lock{};
static unsigned users = 0;
static bool owner = false;
bool acquire() {
    mutexLock(&lock);
    bool ok = true;
    if (!users) {
        Result rc = socketInitializeDefault();
        owner = R_SUCCEEDED(rc);
        ok = owner || R_VALUE(rc) == MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
    }
    if (ok)
        ++users;
    mutexUnlock(&lock);
    return ok;
}
void release() {
    mutexLock(&lock);
    if (users && !--users && owner) {
        socketExit();
        owner = false;
    }
    mutexUnlock(&lock);
}
} // namespace netlife

namespace updates {
namespace {
using std::string;
constexpr char api[] = "api.github.com";
constexpr size_t maxJson = 768 * 1024, maxFile = 96 * 1024 * 1024;
constexpr Result wouldBlock = MAKERESULT(123, 204); // ssl::ResultIoWouldBlock
Thread worker{};
bool active = false;
std::atomic<bool> done{false}, cancelled{false};
std::atomic<u32> dnsHandle{0};
u64 deadline;
std::atomic<u64> idle{0};
string repo, filename, result, failure;
struct Asset {
    string id, name, digest;
    size_t size = 0;
};
std::map<string, std::vector<Asset>> assets;

void progress() {
    idle = armGetSystemTick() + armNsToTicks(15'000'000'000ULL);
}
bool expired() {
    auto tick = armGetSystemTick();
    return tick >= deadline || tick >= idle.load();
}
bool running() {
    return !cancelled.load() && !expired();
}

// Main-thread cancellation uses the handle for this worker's DNS request only.
void cancel() {
    cancelled = true;
    if (auto h = dnsHandle.exchange(0))
        resolverCancel(h);
}

struct Session {
    bool tlsOwner = false;
    int fd = -1, duplicate = -1;
    SslContext context{};
    SslConnection conn{};
    ~Session() {
        if (duplicate >= 0)
            close(duplicate);
        if (serviceIsActive(&conn.s))
            sslConnectionClose(&conn);
        if (serviceIsActive(&context.s))
            sslContextClose(&context);
        if (fd >= 0)
            close(fd);
        if (tlsOwner)
            sslExit();
    }
};

bool connectTcp(int fd, const addrinfo& a) {
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        return false;
    if (connect(fd, a.ai_addr, a.ai_addrlen) == 0)
        return true;
    if (errno != EINPROGRESS && errno != EWOULDBLOCK)
        return false;
    pollfd p{fd, POLLOUT, 0};
    while (running()) {
        int rc = ::poll(&p, 1, 80);
        if (rc < 0 && errno != EINTR)
            return false;
        if (rc > 0) {
            int err = 0;
            socklen_t size = sizeof err;
            return (p.revents & POLLOUT) && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &size) == 0 &&
                   err == 0;
        }
    }
    return false;
}

// Only retry the service's non-blocking status. Certificate failures always abort.
template <class Op> Result perform(Op op) {
    while (running()) {
        Result rc = op();
        if (R_VALUE(rc) != wouldBlock)
            return rc;
        svcSleepThread(15'000'000);
    }
    return MAKERESULT(123, 205);
}
string establish(Session& session, const string& host) {
    addrinfo hints{}, *addresses = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    dnsHandle = resolverGetCancelHandle();
    if (!running())
        return "已取消";
    int dns = getaddrinfo(host.c_str(), "443", &hints, &addresses);
    dnsHandle = 0;
    if (dns != 0 || !addresses)
        return "无法解析 GitHub 地址，请检查网络和 DNS。";
    for (auto* a = addresses; a && running(); a = a->ai_next) {
        int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0)
            continue;
        if (connectTcp(fd, *a)) {
            session.fd = fd;
            break;
        }
        close(fd);
    }
    freeaddrinfo(addresses);
    if (session.fd < 0)
        return "连接 GitHub 失败，请检查网络。";
    session.tlsOwner = R_SUCCEEDED(sslInitialize(1));
    auto* conn = &session.conn;
    u32 versions = SslVersion_TlsV12;
    if (hosversionAtLeast(11, 0, 0))
        versions |= SslVersion_TlsV13;
    if (!session.tlsOwner || R_FAILED(sslCreateContext(&session.context, versions)) ||
        R_FAILED(sslContextCreateConnection(&session.context, conn)) ||
        R_FAILED(sslConnectionSetOption(conn, SslOptionType_DoNotCloseSocket, true)))
        return "无法初始化系统 TLS 服务。";
    // The socket wrapper returns -1/ENOENT on successful attachment without a duplicate.
    errno = 0;
    session.duplicate = socketSslConnectionSetSocketDescriptor(conn, session.fd);
    constexpr u32 required = SslVerifyOption_PeerCa | SslVerifyOption_HostName | SslVerifyOption_DateCheck;
    u32 effective = 0;
    if ((session.duplicate < 0 && errno != ENOENT) ||
        R_FAILED(sslConnectionSetHostName(conn, host.c_str(), host.size())) ||
        R_FAILED(sslConnectionSetVerifyOption(conn, required)) ||
        R_FAILED(sslConnectionGetVerifyOption(conn, &effective)) || (effective & required) != required ||
        R_FAILED(sslConnectionSetIoMode(conn, SslIoMode_NonBlocking)))
        return "系统无法设置安全连接，已停止查询。";
    auto rc = perform([&] { return sslConnectionDoHandshake(conn, nullptr, nullptr, nullptr, 0); });
    if (R_FAILED(rc))
        return "HTTPS 握手或证书校验失败，请检查网络与主机日期。";
    return {};
}

bool number(const string& s, unsigned base, size_t limit, size_t& out) {
    if (s.empty() || s.size() > 16)
        return false;
    out = 0;
    for (char c : s) {
        auto digit = c >= '0' && c <= '9'   ? c - '0'
                     : c >= 'a' && c <= 'f' ? c - 'a' + 10
                     : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                            : 16;
        if (unsigned(digit) >= base || out > (limit - size_t(digit)) / base)
            return false;
        out = out * base + digit;
    }
    return true;
}
bool safeName(const string& name) {
    return name.size() > 4 && name.size() <= 160 && name.front() != '.' && name.front() != ' ' &&
           name.compare(name.size() - 4, 4, ".nro") == 0 &&
           name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.+ ()") ==
               string::npos;
}
string readTag(const string& body) {
    jsmn_parser parser;
    jsmn_init(&parser);
    std::vector<jsmntok_t> tokens(32768);
    int n = jsmn_parse(&parser, body.data(), body.size(), tokens.data(), tokens.size());
    if (n < 1 || tokens[0].type != JSMN_OBJECT)
        return "发布信息过大或格式异常。";
    auto next = [&](int i) {
        auto end = tokens[i++].end;
        while (i < n && tokens[i].start < end)
            ++i;
        return i;
    };
    auto value = [&](int i, jsmntype_t kind) -> string {
        if (i < 0 || i >= n || tokens[i].type != kind)
            return {};
        return body.substr(tokens[i].start, tokens[i].end - tokens[i].start);
    };
    auto field = [&](int obj, const char* key) {
        if (tokens[obj].type != JSMN_OBJECT)
            return -1;
        for (int i = obj + 1; i + 1 < n && tokens[i + 1].start < tokens[obj].end; i = next(i + 1))
            if (value(i, JSMN_STRING) == key)
                return i + 1;
        return -1;
    };
    if (value(field(0, "prerelease"), JSMN_PRIMITIVE) != "false" ||
        value(field(0, "draft"), JSMN_PRIMITIVE) != "false")
        return "未找到正式发布版本。";
    string tag = value(field(0, "tag_name"), JSMN_STRING);
    if (tag.empty() || tag.size() > 128)
        return "发布标签无法识别。";
    for (unsigned char c : tag)
        if (c < 32 || c == 127 || c == '\\')
            return "发布标签无法识别。";
    result = tag;
    int list = field(0, "assets");
    if (list >= 0 && tokens[list].type == JSMN_ARRAY) {
        for (int i = list + 1; i < n && tokens[i].start < tokens[list].end; i = next(i)) {
            Asset a{};
            a.name = value(field(i, "name"), JSMN_STRING);
            if (!safeName(a.name) || value(field(i, "state"), JSMN_STRING) != "uploaded")
                continue;
            a.id = value(field(i, "id"), JSMN_PRIMITIVE);
            a.digest = value(field(i, "digest"), JSMN_STRING);
            size_t id = 0;
            if (!number(a.id, 10, UINT64_MAX, id) || !id ||
                !number(value(field(i, "size"), JSMN_PRIMITIVE), 10, UINT64_MAX, a.size))
                continue;
            assets[repo].push_back(std::move(a));
        }
    }
    return {};
}

// Only names in an authenticated release manifest reach this path. A unique
// temporary file is written first. Verify the actual SD bytes before renaming.
struct Download {
    FsFileSystem* sd = nullptr;
    FsFile file{};
    bool created = false, opened = false;
    char temp[FS_MAX_PATH]{}, dest[FS_MAX_PATH]{};
    size_t offset = 0, expected = 0;
    ~Download() {
        if (opened)
            fsFileClose(&file);
        if (created)
            fsFsDeleteFile(sd, temp);
    }
    string prepare(const Asset& a) {
        expected = a.size;
        sd = fsdevGetDeviceFileSystem("sdmc");
        if (!sd)
            return "未找到 SD 卡。";
        const char folder[FS_MAX_PATH] = "/Transfer";
        FsDirEntryType type{};
        if (R_FAILED(fsFsGetEntryType(sd, folder, &type))) {
            if (R_FAILED(fsFsCreateDirectory(sd, folder)))
                return "无法创建 Transfer 文件夹。";
        } else if (type != FsDirEntryType_Dir)
            return "Transfer 已被同名文件占用。";
        s64 space = 0;
        if (R_FAILED(fsFsGetFreeSpace(sd, folder, &space)) || space < s64(expected + 65536))
            return "SD 卡可用空间不足。";
        snprintf(temp, sizeof(temp), "/Transfer/.Harbor-%llu.part", (unsigned long long)armGetSystemTick());
        if (R_FAILED(fsFsCreateFile(sd, temp, expected, 0)))
            return "无法创建下载临时文件。";
        created = true;
        opened = R_SUCCEEDED(fsFsOpenFile(sd, temp, FsOpenMode_Write, &file));
        if (!opened)
            return "无法打开下载临时文件。";
        return {};
    }
    bool append(const char* data, size_t n) {
        if (n > expected - offset || R_FAILED(fsFileWrite(&file, offset, data, n, 0)))
            return false;
        offset += n;
        return true;
    }
    string verify(const Asset& a) {
        if (expected != offset || R_FAILED(fsFileFlush(&file)))
            return "下载不完整，未保存。";
        fsFileClose(&file);
        opened = R_SUCCEEDED(fsFsOpenFile(sd, temp, FsOpenMode_Read, &file));
        s64 size = 0;
        if (!opened || R_FAILED(fsFileGetSize(&file, &size)) || size != s64(expected))
            return "无法回读完整文件。";
        Sha256Context hash{};
        sha256ContextCreate(&hash);
        std::vector<u8> buf(64 * 1024);
        for (size_t pos = 0; pos < expected;) {
            if (!running())
                return "已取消下载。";
            u64 got = 0;
            auto n = std::min(expected - pos, buf.size());
            if (R_FAILED(fsFileRead(&file, pos, buf.data(), n, 0, &got)) || got != n)
                return "SD 卡回读中断。";
            if (!pos) {
                u32 nroSize = 0;
                std::memcpy(&nroSize, buf.data() + 24, 4);
                if (std::memcmp(buf.data() + 16, "NRO0", 4) || nroSize < 128 || nroSize > expected)
                    return "下载内容不是有效的 NRO 文件。";
            }
            sha256ContextUpdate(&hash, buf.data(), n);
            pos += n;
        }
        u8 bytes[SHA256_HASH_SIZE]{};
        sha256ContextGetHash(&hash, bytes);
        constexpr char hex[] = "0123456789abcdef";
        string actual = "sha256:";
        for (u8 b : bytes) {
            actual += hex[b >> 4];
            actual += hex[b & 15];
        }
        if (actual != a.digest)
            return "SHA-256 校验失败，未保存文件。";
        fsFileClose(&file);
        opened = false;
        string stem = a.name.substr(0, a.name.size() - 4);
        for (int suffix = 1; suffix <= 99; ++suffix) {
            string name = suffix == 1 ? a.name : stem + "-" + std::to_string(suffix) + ".nro";
            snprintf(dest, sizeof(dest), "/Transfer/%s", name.c_str());
            FsDirEntryType type{};
            auto rc = fsFsGetEntryType(sd, dest, &type);
            if (R_SUCCEEDED(rc))
                continue;
            if (R_VALUE(rc) != MAKERESULT(2, 1) || !running() || R_FAILED(fsFsRenameFile(sd, temp, dest)))
                return "无法安全保存已校验的文件。";
            created = false;
            result = string("sdmc:") + dest;
            return {};
        }
        return "同名文件太多，请先整理 Transfer。";
    }
};

// Parse one response only. Keep at most one read buffer of decoded asset bytes.
// JSON and asset bodies have independent bounds, including chunked responses.
struct Response {
    Download* output;
    size_t limit, received = 0, remaining = 0;
    bool header = false, chunked = false, delimiter = false, finalChunk = false;
    string wire, body, location, error;
    explicit Response(Download* d) : output(d), limit(d ? d->expected : maxJson) {}
    bool fail(const char* message) {
        error = message;
        return true;
    }
    bool append(size_t n) {
        if (n > limit - received)
            return false;
        if (output) {
            if (!output->append(wire.data(), n))
                return false;
        } else
            body.append(wire, 0, n);
        received += n;
        wire.erase(0, n);
        return true;
    }
    bool complete(bool eof) {
        if (!header) {
            auto end = wire.find("\r\n\r\n");
            if (end == string::npos) {
                if (eof || wire.size() > 32768)
                    return fail("GitHub 响应头异常。");
                return false;
            }
            if (end < 12 || end > 32768 ||
                (wire.compare(0, 9, "HTTP/1.1 ") && wire.compare(0, 9, "HTTP/1.0 ")))
                return fail("响应格式异常。");
            auto status = wire.substr(9, 3);
            if (status == "403" || status == "429")
                return fail("GitHub 限制了请求，请稍后重试。");
            if (status == "404")
                return fail("找不到仓库、正式发布或附件。");
            bool redirect = output && (status == "302" || status == "307");
            if (status != "200" && !redirect)
                return fail("GitHub 未返回有效结果。");
            remaining = string::npos;
            for (size_t i = wire.find("\r\n") + 2; i < end;) {
                auto stop = wire.find("\r\n", i);
                auto colon = wire.find(':', i);
                if (colon >= stop)
                    return fail("响应头无效。");
                auto key = wire.substr(i, colon - i);
                for (char& c : key)
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
                size_t v = colon + 1;
                while (v < stop && (wire[v] == ' ' || wire[v] == '\t'))
                    ++v;
                string val = wire.substr(v, stop - v);
                if (key == "location" && redirect) {
                    if (!location.empty())
                        return fail("重定向地址不唯一。");
                    location = val;
                }
                if (key == "content-length" &&
                    (remaining != string::npos || !number(val, 10, limit, remaining)))
                    return fail("响应长度异常或超过限制。");
                if (key == "transfer-encoding") {
                    if (val != "chunked" || chunked)
                        return fail("不支持的传输格式。");
                    chunked = true;
                }
                i = stop + 2;
            }
            if (redirect)
                return location.empty() ? fail("重定向地址为空。") : true;
            if (chunked && remaining != string::npos)
                return fail("响应长度冲突。");
            if (chunked)
                remaining = 0;
            else if (output && remaining != string::npos && remaining != limit)
                return fail("附件长度与官方发布不符。");
            wire.erase(0, end + 4);
            header = true;
        }
        if (!chunked) {
            auto n = wire.size();
            if (n > remaining || !append(n))
                return fail("下载过大或 SD 卡写入失败。");
            if (remaining == string::npos)
                return eof;
            remaining -= n;
            if (!remaining)
                return true;
        } else {
            while (!wire.empty()) {
                if (delimiter) {
                    if (wire.size() < 2)
                        break;
                    if (wire.compare(0, 2, "\r\n"))
                        return fail("分块响应无效。");
                    wire.erase(0, 2);
                    delimiter = false;
                    if (finalChunk)
                        return true;
                } else if (!remaining) {
                    auto end = wire.find("\r\n");
                    if (end == string::npos && wire.size() < 20)
                        break;
                    if (end > 16 || !number(wire.substr(0, end), 16, limit, remaining))
                        return fail("分块长度异常。");
                    wire.erase(0, end + 2);
                    if (!remaining) {
                        finalChunk = true;
                        delimiter = true;
                    }
                } else {
                    auto n = std::min(remaining, wire.size());
                    if (!append(n))
                        return fail("下载过大或 SD 卡写入失败。");
                    remaining -= n;
                    delimiter = !remaining;
                }
            }
        }
        if (eof)
            return fail("下载传输中断。");
        return false;
    }
};

string get(const string& host, const string& path, Response& response) {
    Session session;
    auto error = establish(session, host);
    if (!error.empty())
        return error;
    const string query = "GET " + path + " HTTP/1.1\r\nHost: " + host +
                         "\r\nUser-Agent: HarborApps\r\nAccept: " +
                         (response.output ? "application/octet-stream" : "application/vnd.github+json") +
                         "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
    size_t sent = 0;
    while (sent < query.size()) {
        u32 n = 0;
        auto rc = perform(
            [&] { return sslConnectionWrite(&session.conn, query.data() + sent, query.size() - sent, &n); });
        if (R_FAILED(rc) || !n || n > query.size() - sent)
            return "发送请求失败。";
        sent += n;
    }
    char buffer[16384];
    size_t overhead = 0;
    while (running()) {
        u32 n = 0;
        auto rc = perform([&] { return sslConnectionRead(&session.conn, buffer, sizeof buffer, &n); });
        if (R_FAILED(rc) || n > sizeof buffer)
            return "接收时连接中断。";
        overhead += n;
        if (overhead > response.limit + 1024 * 1024)
            return "响应过大，停止读取。";
        response.wire.append(buffer, n);
        if (response.complete(n == 0))
            return response.error;
        if (n)
            progress();
    }
    return "查询或下载超时。";
}

string fetchAsset() {
    auto release = assets.find(repo);
    if (release == assets.end())
        return "请先查询这个软件的正式版。";
    const Asset* chosen = nullptr;
    for (auto& a : release->second)
        if (a.name == filename) {
            if (chosen)
                return "存在多个同名附件，已停止。";
            chosen = &a;
        }
    if (!chosen)
        return "没有同名独立 NRO，压缩包或不同文件名需另行核对。";
    auto& a = *chosen;
    if (a.size < 128 || a.size > maxFile)
        return "附件大小异常或超过 96 MiB。";
    if (a.digest.size() != 71 || a.digest.compare(0, 7, "sha256:") ||
        a.digest.find_first_not_of("0123456789abcdef", 7) != string::npos)
        return "GitHub 未提供可核验的 SHA-256，已停止。";
    Download output;
    auto err = output.prepare(a);
    if (!err.empty())
        return err;
    Response first(&output);
    err = get(api, "/repos/" + repo + "/releases/assets/" + a.id, first);
    if (!err.empty())
        return err;
    if (!first.location.empty()) {
        const auto& url = first.location;
        if (url.size() > 8192 || url.rfind("https://", 0) != 0 ||
            std::any_of(url.begin(), url.end(),
                        [](unsigned char c) { return c <= 32 || c >= 127 || c == '\\' || c == '#'; }))
            return "下载重定向地址不可用。";
        auto slash = url.find('/', 8);
        if (slash == string::npos)
            return "下载重定向缺少路径。";
        string host = url.substr(8, slash - 8);
        if (host != "release-assets.githubusercontent.com" && host != "objects.githubusercontent.com")
            return "下载地址不属于允许的 GitHub 附件域名。";
        Response second(&output);
        err = get(host, url.substr(slash), second);
        if (!err.empty())
            return err;
        if (!second.location.empty())
            return "下载重定向次数过多。";
    }
    return output.verify(a);
}
void fetch(void*) {
    if (!netlife::acquire())
        failure = "无法启动联网服务。";
    else {
        if (filename.empty()) {
            Response info(nullptr);
            failure = get(api, "/repos/" + repo + "/releases/latest", info);
            if (failure.empty()) {
                assets[repo].clear();
                failure = readTag(info.body);
            }
        } else
            failure = fetchAsset();
        netlife::release();
    }
    // A verified file renamed on disk before the timeout remains a success.
    if (expired() && result.empty())
        failure = "连接超时，请检查网络后再试。";
    done.store(true, std::memory_order_release);
}
void reap() {
    threadWaitForExit(&worker);
    threadClose(&worker);
    active = false;
}
bool begin(const string& name, const string& target) {
    auto sep = name.find('/');
    if (active || sep == string::npos || !sep || sep + 1 == name.size() || name.size() > 150 ||
        name.find('/', sep + 1) != string::npos || name.find("..") != string::npos ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/") !=
            string::npos)
        return false;
    repo = name;
    filename = target;
    result.clear();
    failure.clear();
    if (target.empty())
        assets.erase(name);
    cancelled = false;
    done = false;
    dnsHandle = 0;
    deadline = armGetSystemTick() + armNsToTicks(target.empty() ? 15'000'000'000ULL : 240'000'000'000ULL);
    progress();
    if (R_FAILED(threadCreate(&worker, fetch, nullptr, nullptr, 0x20000, 0x30, -2)))
        return false;
    if (R_FAILED(threadStart(&worker))) {
        threadClose(&worker);
        return false;
    }
    active = true;
    return true;
}
} // namespace

bool start(const std::string& name) {
    return begin(name, {});
}
bool download(const std::string& name, const std::string& target) {
    return safeName(target) && begin(name, target);
}
bool poll(std::string& value, std::string& error) {
    if (!active)
        return false;
    if (!done.load(std::memory_order_acquire)) {
        if (expired() && !cancelled.load())
            cancel();
        return false;
    }
    reap();
    value = result;
    error = failure;
    return true;
}
void stop() {
    if (!active)
        return;
    cancel();
    reap();
}
} // namespace updates
