// USB MTP over a virtual root. Host writes are exclusive and staged until completion.
#include "ui.hpp"
#include <switch.h>
#include <haze.h>
#include <array>
#include <atomic>
#include <cstring>
#include <sys/stat.h>
namespace lan {
bool running();
}
namespace files {
void inbox();
}
namespace app {
bool downloading();
}
namespace transfer {
using namespace ui;
namespace {
using Path = std::array<char, FS_MAX_PATH>;
// Report unavailable paths as a recoverable FS error to MTP.
constexpr Result denied = MAKERESULT(2, 1);
bool on = false;
std::atomic<bool> failed = false, connected = false;
std::atomic<int> phase = 0;
std::atomic<u64> amount = 0;
std::atomic<unsigned> saved = 0;
bool mapPath(const char* p, Path& dest) {
    if (!p || *p != '/')
        return false;
    while (*p == '/')
        ++p;
    string name(p), path = "/Transfer";
    if (name.empty()) {
        memcpy(dest.data(), path.c_str(), path.size() + 1);
        return true;
    }
    if (name.find_first_of("\\:*?\"<>|") != string::npos)
        return false;
    for (unsigned char ch : name)
        if (ch < 32 || ch == 127)
            return false;
    for (size_t i = 0;;) {
        size_t j = name.find('/', i);
        auto part = name.substr(i, j - i);
        if (part.empty() || part.front() == '.' || part.front() == ' ' || part.back() == '.' ||
            part.back() == ' ')
            return false;
        if (j == string::npos)
            break;
        i = j + 1;
    }
    path += "/" + name;
    if (path.size() >= dest.size())
        return false;
    memcpy(dest.data(), path.c_str(), path.size() + 1);
    return true;
}
struct Inbox final : haze::FileSystemProxyImpl {
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    Path pending{}, temp{};
    const char* GetName() const override {
        return "";
    }
    const char* GetDisplayName() const override {
        return "Harbor Transfer";
    }
    Result GetTotalSpace(const char* p, s64* n) override {
        Path a{};
        return mapPath(p, a) ? fsFsGetTotalSpace(fs, a.data(), n) : denied;
    }
    Result GetFreeSpace(const char* p, s64* n) override {
        Path a{};
        return mapPath(p, a) ? fsFsGetFreeSpace(fs, a.data(), n) : denied;
    }
    Result GetEntryType(const char* p, FsDirEntryType* t) override {
        Path a{};
        return mapPath(p, a) ? fsFsGetEntryType(fs, a.data(), t) : denied;
    }
    Result CreateFile(const char* p, s64 n, u32 flags) override {
        Path a{};
        FsDirEntryType type{};
        if (!mapPath(p, a) || R_SUCCEEDED(fsFsGetEntryType(fs, a.data(), &type)))
            return denied;
        Path b{};
        snprintf(b.data(), b.size(), "/Transfer/.usb-%016llx.part", (unsigned long long)armGetSystemTick());
        Result rc = fsFsCreateFile(fs, b.data(), n, flags);
        if (R_SUCCEEDED(rc)) {
            pending = a;
            temp = b;
        }
        return rc;
    }
    Result OpenFile(const char* p, u32 mode, FsFile* f) override {
        Path a{};
        if (!mapPath(p, a))
            return denied;
        if (mode & (FsOpenMode_Write | FsOpenMode_Append)) {
            if (a != pending || !temp[0])
                return denied;
            return fsFsOpenFile(fs, temp.data(), mode, f);
        }
        return fsFsOpenFile(fs, a.data(), mode, f);
    }
    Result FinishUpload(const char* p) override {
        Path a{};
        if (!mapPath(p, a) || a != pending || !temp[0])
            return denied;
        Result rc = fsFsRenameFile(fs, temp.data(), pending.data());
        if (R_SUCCEEDED(rc))
            ++saved;
        temp = {};
        pending = {};
        return rc;
    }
    Result GetFileSize(FsFile* f, s64* n) override {
        return fsFileGetSize(f, n);
    }
    Result SetFileSize(FsFile* f, s64 n) override {
        return fsFileSetSize(f, n);
    }
    Result ReadFile(FsFile* f, s64 pos, void* b, u64 n, u32 opt, u64* got) override {
        return fsFileRead(f, pos, b, n, opt, got);
    }
    Result WriteFile(FsFile* f, s64 pos, const void* b, u64 n, u32 opt) override {
        return fsFileWrite(f, pos, b, n, opt);
    }
    void CloseFile(FsFile* f) override {
        fsFileClose(f);
    }
    Result CreateDirectory(const char* p) override {
        Path a{};
        return mapPath(p, a) ? fsFsCreateDirectory(fs, a.data()) : denied;
    }
    Result OpenDirectory(const char* p, u32 m, FsDir* d) override {
        Path a{};
        return mapPath(p, a) ? fsFsOpenDirectory(fs, a.data(), m, d) : denied;
    }
    Result ReadDirectory(FsDir* d, s64* n, size_t cap, FsDirectoryEntry* b) override {
        return fsDirRead(d, n, cap, b);
    }
    Result GetDirectoryEntryCount(FsDir* d, s64* n) override {
        return fsDirGetEntryCount(d, n);
    }
    void CloseDirectory(FsDir* d) override {
        fsDirClose(d);
    }
    Result DeleteDirectoryRecursively(const char*) override {
        return denied;
    }
    Result DeleteFile(const char*) override {
        return denied;
    }
    Result RenameDirectory(const char*, const char*) override {
        return denied;
    }
    Result RenameFile(const char*, const char*) override {
        return denied;
    }
    bool MultiThreadTransfer(s64, bool) override {
        return false;
    }
};
void event(const haze::CallbackData* d) {
    switch (d->type) {
    case haze::CallbackType_InitFailed:
        failed = true;
        break;
    case haze::CallbackType_OpenSession:
        connected = true;
        break;
    case haze::CallbackType_CloseSession:
        connected = false;
        phase = 0;
        break;
    case haze::CallbackType_ReadBegin:
        phase = 1;
        amount = 0;
        break;
    case haze::CallbackType_WriteBegin:
        phase = 2;
        amount = 0;
        break;
    case haze::CallbackType_ReadProgress:
    case haze::CallbackType_WriteProgress:
        amount = d->progress.offset + d->progress.size;
        break;
    case haze::CallbackType_ReadEnd:
    case haze::CallbackType_WriteEnd:
        phase = 0;
        break;
    default:
        break;
    }
}
} // namespace
bool active() {
    return on;
}
void stop() {
    if (on) {
        haze::Exit();
        on = false;
    }
}
void tick() {
    if (on && failed) {
        stop();
        alert("无法开启 USB", "USB 服务被占用或初始化失败。关闭其他传输程序后重试。");
    }
}
void toggle() {
    if (on) {
        if (phase) {
            toast("正在读写，请等待传输结束");
            return;
        }
        stop();
        toast("USB 已停止");
        return;
    }
    if (lan::running() || app::downloading()) {
        toast("请先停止局域网传输或等待下载完成");
        return;
    }
    if (!appMode()) {
        alert("请用完整应用模式", "USB 服务需要较大的传输缓冲。按住 R 打开游戏，进入自制菜单。");
        return;
    }
    if (!fsdevGetDeviceFileSystem("sdmc") || (!isDir("sdmc:/Transfer") && mkdir("sdmc:/Transfer", 0755))) {
        toast("无法创建传输目录");
        return;
    }
    failed = false;
    phase = 0;
    amount = 0;
    saved = 0;
    connected = false;
    on = haze::Initialize(event, 0x2C, 2, {std::make_shared<Inbox>()});
    if (!on)
        alert("USB 无法启动", "设备服务或权限不可用，请检查 USB 占用情况。");
}
Item card() {
    string status = !on          ? "已停止"
                    : !connected ? "等待电脑"
                    : phase == 1 ? "正在发送"
                    : phase == 2 ? "正在接收"
                                 : "已连接";
    string detail =
        "电脑端选择 Harbor Transfer。只共享 /Transfer，可从电脑取出文件或传入新文件，拒绝删除和覆盖。\n\n";
    if (on)
        detail += status + (phase ? "   " + bytes(amount) : "") + "\n";
    detail += fmt("本次已接收 %u 个文件。", saved.load()) + "\n传输完毕请先断开电脑端连接，再停止 USB。";
    return {"USB 文件传输",
            "MTP   ·   /Transfer",
            status,
            "USB 文件传输",
            detail,
            {on ? "停止 USB" : "开启 USB", toggle},
            {"传输目录", files::inbox}};
}
} // namespace transfer
