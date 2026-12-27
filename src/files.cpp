#include "ui.hpp"
#include <switch.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <sys/stat.h>

namespace app {
void installLocal(const std::string&);
void refreshInventory();
bool downloading();
} // namespace app
namespace transfer {
bool active();
}
namespace lan {
bool running();
}
namespace files {
ui::Tab browse();
bool back();

namespace {
using namespace ui;
constexpr int page = 2;
constexpr s64 maxSize = 64LL * 1024 * 1024;
string cwd = "/", source;
s64 sourceSize = 0;
struct Entry {
    string name;
    s64 size;
    bool dir;
};
// libnx passes a full FS_MAX_PATH-byte IPC buffer for each path.
using Path = std::array<char, FS_MAX_PATH>;
Path padded(const string& name) {
    Path out{};
    if (name.size() < out.size())
        std::memcpy(out.data(), name.data(), name.size());
    return out;
}
string join(const string& folder, const string& name) {
    return folder + (folder == "/" ? "" : "/") + name;
}
string filename(const string& p) {
    return p.substr(p.rfind('/') + 1);
}
string lower(string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
string ext(const string& name) {
    auto p = name.rfind('.');
    return p == string::npos ? "" : lower(name.substr(p));
}
bool matches(const string& s, std::initializer_list<const char*> names) {
    return std::find(names.begin(), names.end(), s) != names.end();
}
bool validName(const string& s) {
    return !s.empty() && s != "." && s != ".." && s.find_first_of("/\\:\r\n") == string::npos;
}
// A list of user-facing destinations keeps root, boot files, plugins and
// game data out of the write path. Only standalone NRO files go to /switch.
bool writable(const string& dir, const string& name) {
    if (!validName(name) || name.front() == '.' || dir == "/")
        return false;
    string path = lower(dir);
    if (path == "/switch")
        return ext(name) == ".nro";
    auto root = path.substr(1, path.find('/', 1) - 1);
    if (!matches(root, {"transfer", "download", "downloads", "music",     "videos", "video", "movies",
                        "pictures", "photos",   "media",     "documents", "inbox",  "传输",  "下载",
                        "音乐",     "视频",     "图片",      "文件",      "文档",   "影音"}))
        return false;
    for (size_t i = 1; i < path.size();) {
        size_t end = path.find('/', i);
        auto part = path.substr(i, end - i);
        if (!validName(part) || part.front() == '.' ||
            matches(part, {"jksv", "checkpoint", "saves", "save", "save device", "backups", "backup", "存档",
                           "备份", "atmosphere", "bootloader", "nintendo", "emummc", "config", "switch",
                           "mods", "contents"}))
            return false;
        if (end == string::npos)
            break;
        i = end + 1;
    }
    return true;
}
void navigate(string path, string keep = "") {
    cwd = std::move(path);
    tabs[page] = browse();
    int selected = 0;
    if (!keep.empty()) {
        const auto& rows = tabs[page].items;
        for (size_t i = 1; i < rows.size(); i++)
            if (rows[i].title == keep) {
                selected = (int)i;
                break;
            }
    }
    select(page, selected);
}
void cancelCopy() {
    auto name = tabs[page].items[row].title;
    source.clear();
    navigate(cwd, name);
    toast("已取消复制");
}
void transferDir() {
    const string p = "/Transfer";
    if (isDir("sdmc:" + p)) {
        navigate(p);
        return;
    }
    confirm("创建传输目录？", "在 SD 卡建立 /Transfer，用来接收复制的文件。", "创建", [p] {
        if (mkdir(("sdmc:" + p).c_str(), 0755)) {
            alert("创建失败", "请检查 SD 卡空间和同名文件。");
            return;
        }
        navigate(p);
    });
}

struct File {
    FsFile f{};
    bool opened{};
    ~File() {
        close();
    }
    bool open(FsFileSystem* sd, const string& p, u32 mode) {
        close();
        opened = p.size() < FS_MAX_PATH && R_SUCCEEDED(fsFsOpenFile(sd, padded(p).data(), mode, &f));
        return opened;
    }
    void close() {
        if (opened)
            fsFileClose(&f);
        opened = false;
    }
    bool read(s64 pos, void* buf, size_t n) {
        u64 done{};
        return R_SUCCEEDED(fsFileRead(&f, pos, buf, n, FsReadOption_None, &done)) && done == n;
    }
};
// Create the temporary file exclusively, close and compare every byte, then
// rename on the SD filesystem. FS rejects an existing destination on rename.
string copyTo(const string& dir) {
    string name = filename(source), target = join(dir, name), tmp = join(dir, ".harbor-copy.part");
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || !writable(dir, name) || target.size() >= FS_MAX_PATH || tmp.size() >= FS_MAX_PATH)
        return "该目录仅供浏览，或路径过长。";
    if (exists("sdmc:" + target))
        return "存在同名文件，请选择其他目录。";
    File src, dst;
    s64 length = 0, free = 0;
    if (!src.open(sd, source, FsOpenMode_Read) || R_FAILED(fsFileGetSize(&src.f, &length)) || length < 0 ||
        length > maxSize || length != sourceSize)
        return "源文件有变化，请重新选择。";
    if (R_FAILED(fsFsGetFreeSpace(sd, padded("/").data(), &free)) || free < length)
        return "无法确认足够的可用空间。";
    auto tempPath = padded(tmp);
    if (R_FAILED(fsFsCreateFile(sd, tempPath.data(), length, 0)))
        return "临时文件创建失败。请检查目录权限或同名临时文件。";
    bool ok = dst.open(sd, tmp, FsOpenMode_Write);
    alignas(4096) static u8 buffer[128 * 1024], check[128 * 1024];
    for (int pass = 0; pass < 2 && ok; pass++) {
        for (s64 pos = 0; pos < length && ok;) {
            if (!(pos % (4 * 1024 * 1024)))
                busy(fmt("%s  %d%%", pass ? "正在核对" : "正在复制", int(pos * 100 / length)));
            size_t n = (size_t)std::min<s64>(sizeof buffer, length - pos);
            ok = src.read(pos, buffer, n);
            if (ok && !pass)
                ok = R_SUCCEEDED(fsFileWrite(&dst.f, pos, buffer, n, FsWriteOption_None));
            else if (ok)
                ok = dst.read(pos, check, n) && !std::memcmp(buffer, check, n);
            pos += n;
        }
        if (!pass && ok)
            ok = R_SUCCEEDED(fsFileFlush(&dst.f)) && dst.open(sd, tmp, FsOpenMode_Read);
    }
    dst.close();
    src.close();
    if (ok && !exists("sdmc:" + target) &&
        R_SUCCEEDED(fsFsRenameFile(sd, tempPath.data(), padded(target).data())))
        return {};
    if (R_FAILED(fsFsDeleteFile(sd, tempPath.data())))
        return "复制未完成，临时文件仍在\n" + tmp;
    return "读写或核对失败，或目标文件已存在。原文件保留。";
}
void paste(const string& dir) {
    if (transfer::active() || lan::running() || app::downloading()) {
        toast("请先结束传输或下载");
        return;
    }
    string name = filename(source);
    if (!writable(dir, name)) {
        alert("此处只读", "请选择 /Transfer、下载、文档或媒体目录。\n/switch 顶层仅接收独立 "
                          "NRO。系统、引导和存档目录不可写入。");
        return;
    }
    if (exists("sdmc:" + join(dir, name))) {
        toast("存在同名条目，请换一个目录");
        return;
    }
    confirm("复制到这里？",
            "从  " + source + "\n到  " + join(dir, name) + "\n" + bytes(sourceSize) +
                "  ·  保留原文件，完成前请勿拔卡。",
            "复制", [dir, name] {
                string err = copyTo(dir);
                if (!err.empty()) {
                    alert("复制未完成", err);
                    return;
                }
                source.clear();
                if (lower(dir) == "/switch")
                    app::refreshInventory();
                navigate(dir, name);
                toast("复制完成，已回读核对");
            });
}
void preview(const string& path) {
    FILE* f = std::fopen(("sdmc:" + path).c_str(), "rb");
    if (!f) {
        alert("无法打开", path);
        return;
    }
    string text(4097, 0);
    auto n = std::fread(text.data(), 1, text.size(), f);
    bool fail = std::ferror(f);
    std::fclose(f);
    if (fail) {
        alert("无法读取", path);
        return;
    }
    text.resize(n);
    if (n > 4096) {
        size_t end = 4096;
        while (end && ((unsigned char)text[end] & 0xc0) == 0x80)
            --end;
        text.resize(end);
        text += "\n……仅预览前 4 KiB";
    }
    if (text.find('\0') != string::npos) {
        alert("无法预览", "仅支持 UTF-8 文本。");
        return;
    }
    for (auto& c : text)
        if (c == '\t')
            c = ' ';
    alert(filename(path), text.empty() ? "空文件" : text);
}
} // namespace

void inbox() {
    transferDir();
}
ui::Tab browse() {
    using namespace ui;
    Tab result{"文件", {}};
    auto& rows = result.items;
    vector<Entry> items;
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    FsDir dir{};
    bool ok = sd && cwd.size() < FS_MAX_PATH &&
              R_SUCCEEDED(fsFsOpenDirectory(sd, padded(cwd).data(),
                                            FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir));
    bool partial = false;
    if (ok) {
        static FsDirectoryEntry entries[32];
        while (true) {
            s64 count = 0;
            ok = R_SUCCEEDED(fsDirRead(&dir, &count, 32, entries));
            if (!ok || !count)
                break;
            if (items.size() >= 2048) {
                partial = true;
                break;
            }
            for (int i = 0; i < count; i++) {
                auto& e = entries[i];
                string name(e.name, strnlen(e.name, sizeof e.name));
                if (validName(name))
                    items.push_back({name, e.file_size, e.type == FsDirEntryType_Dir});
            }
        }
        fsDirClose(&dir);
    }
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
        return a.dir != b.dir ? a.dir > b.dir : strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    bool copying = !source.empty(), root = cwd == "/";
    string hint = "sdmc:" + cwd + "\n";
    if (!ok)
        hint += "目录读取失败，请返回上级后重试。\n";
    if (partial)
        hint += "仅显示前 2048 项。\n";
    hint += copying ? "待复制  " + source + "\n进入目标文件夹后粘贴。"
                    : "选中文件后按 X 复制。单个文件上限 64 MiB，原文件始终保留。";
    hint += "\n传输目录  /Transfer";
    if (!root)
        hint += "\nB 返回上级";
    else if (copying)
        hint += "\nB 取消复制";
    rows.push_back(
        {root ? "SD 卡" : "上级目录", cwd, fmt("%u 项", (unsigned)items.size()), "文件浏览", hint,
         root ? Action{"刷新", [] { navigate(cwd); }} : Action{"上一级", [] { back(); }},
         copying && !root ? Action{"粘贴本层", [] { paste(cwd); }} : Action{"传输目录", transferDir},
         copying ? Action{"取消复制", cancelCopy} : Action{}});
    for (auto& e : items) {
        string path = join(cwd, e.name), suffix = ext(e.name);
        string type = e.dir ? "文件夹" : suffix == ".nro" ? "自制程序" : "文件";
        string info = "sdmc:" + path + "\n" + type;
        if (!e.dir)
            info += "  ·  " + bytes(e.size);
        Action a, x, y;
        if (e.dir)
            a = {"进入", [path] { navigate(path); }};
        else if (suffix == ".nro") {
            string p = "sdmc:" + path;
            info += "\n" + programName(p) + "   " + version(p);
            if (lower(cwd) == "/transfer" && !copying) {
                info += "\n\n安装仅适用于可信的独立程序。将核对文件名、程序身份与原位置。";
                a = {"安装核对", [p] { app::installLocal(p); }};
            }
        } else if (matches(suffix, {".txt", ".ini", ".json", ".cfg", ".conf", ".xml", ".log", ".md", ".csv",
                                    ".toml", ".yaml", ".yml", ".srt", ".m3u", ".m3u8"}))
            a = {"文本预览", [path] { preview(path); }};
        if (copying) {
            string dest = e.dir ? path : cwd;
            x = {e.dir ? "粘贴入内" : "粘贴本层", [dest] { paste(dest); }};
            y = {"取消复制", cancelCopy};
            info += "\n\n待复制  " + source + "\n目标  " + dest;
            if (!writable(dest, filename(source)))
                info += "\n此处只读。可使用 /Transfer。";
        } else if (!e.dir && e.size >= 0 && e.size <= maxSize && e.name[0] != '.') {
            x = {"复制", [path, size = e.size] {
                     source = path;
                     sourceSize = size;
                     navigate(cwd, filename(path));
                     toast("已选取文件，进入目标目录后按 X 粘贴");
                 }};
        } else if (!e.dir)
            info += "\n仅复制 64 MiB 以内的非隐藏文件。";
        if (!copying && (e.dir || a.run))
            y = {"文件信息", [info] { alert("文件信息", info); }};
        rows.push_back({e.name, cwd, e.dir ? "文件夹" : bytes(e.size), e.name, info, a, x, y});
    }
    return result;
}
bool back() {
    if (cwd != "/") {
        string old = filename(cwd);
        auto end = cwd.rfind('/');
        navigate(end ? cwd.substr(0, end) : "/", old);
        return true;
    }
    if (!source.empty()) {
        cancelCopy();
        return true;
    }
    return false;
}
} // namespace files
