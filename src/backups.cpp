// Local, append-only snapshots of standalone Switch homebrew. This module
// never launches backup files or recreates a missing application.
#include "ui.hpp"
#include <switch.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace app {
void refreshInventory();
}
namespace backups {
ui::Tab page();
namespace {
using namespace ui;
const string root = "sdmc:/config/HarborApps/backups/";
const string prefix = "sdmc:/switch/";
const string payload = "/program.nro";
const string record = "/origin.txt";

string absolute(const string& path) {
    return !path.empty() && path[0] == '/' ? "sdmc:" + path : path;
}
string lower(string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
bool ordinary(const string& s) {
    if (s.empty() || s == "Unknown")
        return false;
    const auto key = lower(s);
    for (const char* special :
         {"harborapps", "海湾 · 软件管家", "hbmenu",     "daybreak", "haze",     "usb file transfer",
          "hekate",     "atmosphere",      "bootloader", "firmware", "haku33",   "reboot",
          "sys-clk",    "sysdvr",          "sys-con",    "ldnmitm",  "ldn_mitm", "sys-patch",
          "ultrahand",  "updater",         "installer",  "tinfoil",  "dbi",      "backup",
          "备份",       "before-"})
        if (key.find(special) != string::npos)
            return false;
    return true;
}
bool safePath(const string& path) {
    if (path.size() <= prefix.size() + 4 || path.size() >= 512 || path.compare(0, prefix.size(), prefix))
        return false;
    string rel = path.substr(prefix.size());
    if (rel.find_first_of("\\:\"*?<>|~") != string::npos || std::count(rel.begin(), rel.end(), '/') > 1)
        return false;
    for (unsigned char c : rel)
        if (c < 32 || c == 127)
            return false;
    if (lower(rel.substr(rel.size() - 4)) != ".nro")
        return false;
    rel.resize(rel.size() - 4);
    for (size_t i = 0;;) {
        auto end = rel.find('/', i);
        string part = rel.substr(i, end - i);
        if (part.empty() || part.front() == '.' || part.front() == ' ' || part.back() == '.' ||
            part.back() == ' ' || !ordinary(part))
            return false;
        auto k = lower(part);
        if (k == "save" || k == "saves" || k == "old" || k == "bak" || k == "config" || k == "cache" ||
            k.find(".bak") != string::npos || k.find(".old") != string::npos ||
            k.find("_old") != string::npos || k.find("-old") != string::npos)
            return false;
        if (end == string::npos)
            return true;
        i = end + 1;
    }
}

struct Identity {
    string name, ver;
    bool ok() const {
        return ordinary(name) && !ver.empty() && ver != "Unknown" &&
               name.find_first_of("\r\n") == string::npos && ver.find_first_of("\r\n") == string::npos;
    }
    bool operator==(const Identity& other) const {
        return name == other.name && ver == other.ver;
    }
};
Identity identify(const string& file) {
    return {programName(file), version(file)};
}

string freshFolder() {
    for (const string& dir :
         {string("sdmc:/config"), string("sdmc:/config/HarborApps"), root.substr(0, root.size() - 1)})
        if (!isDir(dir) && mkdir(dir.c_str(), 0755))
            return {};
    const auto now = std::time(nullptr);
    std::tm local{};
    char stamp[32]{};
    if (!localtime_r(&now, &local) || std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local) != 15)
        return {};
    for (unsigned i = 0; i < 1000; ++i) {
        auto folder = root + stamp + fmt("-%03u", i);
        if (!mkdir(folder.c_str(), 0755))
            return folder;
        if (errno != EEXIST)
            break;
    }
    return {};
}

// SHA-256 covers both the exact SD target and the entire NRO. Detects broken
// copies or damaged metadata, not the authenticity of arbitrary imported files.
// New files are created exclusively, never by truncating an existing backup.
string digest(const string& source, const string& origin, const string& output = {}) {
    struct stat st{};
    if (stat(source.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 128)
        return {};
    int in = open(source.c_str(), O_RDONLY);
    if (in < 0)
        return {};
    int out = -1;
    if (!output.empty()) {
        out = open(output.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (out < 0) {
            close(in);
            return {};
        }
    }
    Sha256Context sha{};
    sha256ContextCreate(&sha);
    sha256ContextUpdate(&sha, origin.c_str(), origin.size() + 1);
    alignas(4096) static u8 chunk[128 * 1024];
    bool ok = true;
    for (off_t offset = 0; offset < st.st_size;) {
        if (offset % (4 * 1024 * 1024) == 0)
            busy(fmt("%s   %d%%", out < 0 ? "正在核对程序" : "正在复制程序",
                     int(100LL * offset / st.st_size)));
        auto n = std::min<off_t>(sizeof chunk, st.st_size - offset);
        if (read(in, chunk, n) != n || (out >= 0 && write(out, chunk, n) != n)) {
            ok = false;
            break;
        }
        sha256ContextUpdate(&sha, chunk, n);
        offset += n;
    }
    if (read(in, chunk, 1) != 0)
        ok = false;
    close(in);
    if (out >= 0) {
        if (fsync(out))
            ok = false;
        if (close(out))
            ok = false;
        if (!ok)
            std::remove(output.c_str());
    }
    if (!ok)
        return {};
    u8 bytes[SHA256_HASH_SIZE];
    sha256ContextGetHash(&sha, bytes);
    string hex;
    for (u8 b : bytes)
        hex += fmt("%02x", unsigned(b));
    return hex;
}

struct Snapshot {
    string folder, origin, checksum;
    Identity id;
    string file() const {
        return folder + payload;
    }
    string info() const {
        return origin + "\n" + checksum;
    }
    bool valid() const {
        return safePath(origin) && checksum.size() == 64 &&
               checksum.find_first_not_of("0123456789abcdef") == string::npos && id.ok();
    }
    bool matches() const {
        return valid() && readFile(folder + record, 600) == info() && id == identify(file()) &&
               digest(file(), origin) == checksum;
    }
};

bool archive(Snapshot& s) {
    if (!s.id.ok() || !safePath(s.origin) || !(identify(s.origin) == s.id))
        return false;
    s.folder = freshFolder();
    if (s.folder.empty())
        return false;
    s.checksum = digest(s.origin, s.origin, s.file());
    return s.valid() && writeFile(s.folder + record, s.info()) && s.matches();
}

void refresh() {
    tabs[4] = page();
    if (tab == 4)
        select(4, 0);
}

void restore(Snapshot saved, Identity current, string incoming = {}) {
    bool installing = !incoming.empty();
    if (!installing)
        incoming = saved.file();
    const string path = saved.origin;
    if (!current.ok() || !saved.valid() || saved.id.name != current.name || !(identify(path) == current) ||
        (installing ? !(identify(incoming) == saved.id) || digest(incoming, path) != saved.checksum
                    : !saved.matches())) {
        alert("无法替换", "程序身份变化或备份校验失败。未改动现有程序。");
        return;
    }
    string old = digest(path, path);
    if (old.empty()) {
        alert("读取失败", "无法核对当前程序。");
        return;
    }
    if (old == saved.checksum) {
        alert("无需替换", "两个程序内容完全一致。");
        return;
    }
    // First keep a separate verified snapshot. Stage and verify the incoming
    // binary before moving the working copy. All renames are within sdmc.
    Snapshot before{"", path, "", current};
    if (!archive(before) || before.checksum != old) {
        refresh();
        alert("停止替换", "无法备份当前版本，或原文件发生变化。未替换程序。");
        return;
    }
    const string staged = before.folder + "/incoming.tmp", previous = before.folder + "/previous.tmp";
    const string recovery = "\n替换前版本保存在\n" + before.file();
    if (digest(incoming, path, staged) != saved.checksum || digest(staged, path) != saved.checksum ||
        !(identify(staged) == saved.id) || digest(path, path) != old ||
        std::rename(path.c_str(), previous.c_str())) {
        refresh();
        alert("未替换程序", "暂存、核对或改名失败。请检查 SD 卡空间和读写权限。" + recovery);
        return;
    }
    bool moved = std::rename(staged.c_str(), path.c_str()) == 0;
    bool ok = moved && identify(path) == saved.id && digest(path, path) == saved.checksum;
    string message;
    if (ok) {
        message = "当前版本   " + saved.id.ver + "\n程序已回读核对，配置未改动。" + recovery;
        // Remove only the temporary duplicate of the verified snapshot.
        if (digest(previous, path) != old || std::remove(previous.c_str()))
            message += "\n保留临时副本 previous.tmp。";
    } else {
        bool undone = (!moved || !std::rename(path.c_str(), staged.c_str())) &&
                      !std::rename(previous.c_str(), path.c_str()) && digest(path, path) == old;
        message =
            string(undone ? "已还原之前的程序。" : "无法自动还原。请勿启动该程序，请从备份恢复到\n" + path) +
            recovery;
    }
    app::refreshInventory();
    refresh();
    alert(ok ? (installing ? "已安装" : "已回退") : "替换失败", message);
}

Item entry(const Snapshot& s, const string& stamp) {
    Identity live = identify(s.origin);
    bool same = live.ok() && live.name == s.id.name;
    string details = "备份版本   " + s.id.ver + "\n当前版本   " + (same ? live.ver : "无法确认") + "\n" +
                     stamp + "\n原位置\n" + s.origin + "\n备份位置\n" + s.file();
    Action action;
    if (same)
        action = {"回退", [s, live] {
                      confirm("回退 " + s.id.name + "？",
                              "当前 " + live.ver + "   →   备份 " + s.id.ver + "\n" + s.origin +
                                  "\n\n仅使用自己保存的可信备份。先另存现有程序并校验，再替换单个 "
                                  "NRO。配置和存档保持不变，旧版可能无法读取新版配置。操作期间请勿拔卡。",
                              "回退", [s, live] { restore(s, live); });
                  }};
    else
        details += "\n原文件缺失或名称不符，仅供查看。";
    return {s.id.name,
            stamp + "   ·   " + s.id.ver,
            same ? "程序备份" : "仅查看",
            s.id.name,
            details,
            action,
            {"校验",
             [s] {
                 if (s.matches())
                     alert("备份校验通过", "路径和内容与保存时一致。未运行程序。\n" + s.file());
                 else
                     alert("校验失败", "文件或记录缺失、变动或已损坏。已停止操作。");
             }},
            {"刷新", refresh}};
}
} // namespace

bool eligible(const std::string& sdPath) {
    auto path = absolute(sdPath);
    return safePath(path) && identify(path).ok();
}

void save(const std::string& sdPath) {
    string path = absolute(sdPath);
    if (!eligible(path)) {
        alert("不能单独备份", "仅支持身份明确的普通 NRO。");
        return;
    }
    auto id = identify(path);
    confirm("备份 " + id.name + "？",
            "版本   " + id.ver + "\n" + path +
                "\n\n单独保存程序文件，保留历次备份。不会复制配置、游戏或存档。",
            "备份", [path, id] {
                Snapshot s{"", path, "", id};
                bool ok = archive(s);
                refresh();
                if (ok)
                    alert("程序已备份", "完整性校验通过。可在「程序备份」查看或回退。\n" + s.file());
                else
                    alert("备份未完成", "请检查程序文件是否变化、SD 卡空间和写入权限。原文件未改动。");
            });
}

void install(string file, string target, bool verified) {
    const string inbox = "sdmc:/Transfer/";
    auto id = identify(file), live = identify(target);
    bool replacing = exists(target);
    auto filename = file.substr(file.rfind('/') + 1);
    if (file.rfind(inbox, 0) != 0 || file.find('/', inbox.size()) != string::npos ||
        !safePath(prefix + filename) || !safePath(target) || !id.ok() ||
        (replacing && (!live.ok() || live.name != id.name)) || (verified && !replacing)) {
        alert("已保留下载文件", "文件位置、程序身份或依赖不符合单文件安装条件。未替换任何程序。\n" + file);
        return;
    }
    string sum = digest(file, target);
    if (sum.empty()) {
        alert("无法读取文件", file);
        return;
    }
    string desc =
        (replacing ? live.ver + "   →   " : "新安装   ") + id.ver + "\n" + target + "\n来源   " + file +
        "\n" + (verified ? "已核对 GitHub 发布附件摘要。" : "本地文件未核对发行方，请确认可信。") +
        (replacing ? "\n将先备份并校验旧版。" : "\n仅新建一个 NRO。") + "\n配置与资源文件不会随程序更新。";
    confirm("安装 " + id.name + "？", desc, "安装", [=] {
        if (replacing) {
            restore(Snapshot{"", target, sum, id}, live, file);
            return;
        }
        auto folder = freshFolder();
        string stage = folder + "/install.tmp";
        if (folder.empty() || exists(target) || digest(file, target, stage) != sum ||
            digest(stage, target) != sum || !(identify(stage) == id) || exists(target) ||
            std::rename(stage.c_str(), target.c_str())) {
            alert("未安装", "文件变化、目标已存在或空间不足。请检查 SD 卡。");
            return;
        }
        bool ok = digest(target, target) == sum && identify(target) == id;
        if (!ok)
            std::rename(target.c_str(), stage.c_str());
        app::refreshInventory();
        alert(ok ? "安装完成" : "回读失败",
              ok ? "已核对写入的程序。\n" + target : "请勿运行，请检查存储卡。\n" + target);
    });
}
ui::Tab page() {
    Tab out{"程序备份", {}};
    auto ids = listDir(root);
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
        const auto& id = *it;
        if (id.size() != 19 || id[8] != '-' || id[15] != '-' ||
            id.find_first_not_of("0123456789-") != string::npos)
            continue;
        string folder = root + id, meta = readFile(folder + record, 600);
        auto split = meta.find('\n');
        if (split == string::npos)
            continue;
        Snapshot s{folder, meta.substr(0, split), meta.substr(split + 1), identify(folder + payload)};
        string stamp = id.substr(0, 4) + "-" + id.substr(4, 2) + "-" + id.substr(6, 2) + "  " +
                       id.substr(9, 2) + ":" + id.substr(11, 2) + ":" + id.substr(13, 2);
        if (s.valid())
            out.items.push_back(entry(s, stamp));
        else
            out.items.push_back({"备份记录异常", stamp, "仅查看", "未识别备份",
                                 "无法确认记录或文件身份，保留原目录。\n" + folder});
    }
    if (out.items.empty())
        out.items.push_back({"还没有程序备份",
                             "从已安装的软件中选择一个普通 NRO",
                             "",
                             "备份与回退",
                             "在软件列表选中程序，按界面提示备份。\n\n仅保存单个程序，不包含配置和存档。回退"
                             "会先备份当前版本，原文件缺失或身份不符时不会写入。\n\n备份目录\n" +
                                 root,
                             {"软件列表", [] { select(0, 0); }},
                             {"刷新", refresh}});
    return out;
}
} // namespace backups
