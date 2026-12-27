#include "ui.hpp"
#include <algorithm>
#include <switch.h>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <cstring>
#include <strings.h>
#define JSMN_STATIC
#define JSMN_STRICT
#include "jsmn.h"
namespace lan {
ui::Item card();
bool running();
void tick();
void stop();
} // namespace lan
namespace transfer {
ui::Item card();
bool active();
void tick();
void stop();
} // namespace transfer
namespace files {
void inbox();
ui::Tab browse();
bool back();
} // namespace files
namespace updates {
bool download(const std::string&, const std::string&);
bool start(const std::string&);
bool poll(std::string&, std::string&);
void stop();
} // namespace updates
namespace backups {
void install(std::string, std::string, bool);
bool eligible(const std::string&);
void save(const std::string&);
ui::Tab page();
} // namespace backups
namespace app {
void refreshInventory();
}
namespace {
using namespace ui;
enum { Inventory, Updates, Files, Connect, History };
enum Kind { Normal, Service, Branch, Platform, Calendar };
struct Source {
    const char* repo;
    Kind kind = Normal;
};
const std::map<string, Source> sources = {
    {"sphaira.nro", {"NaGaa95/sphaira"}},
    {"torrentshopnx.nro", {"Langegen/TorrentShopNX"}},
    {"appstore.nro", {"fortheusers/hb-appstore"}},
    {"jksv.nro", {"J-D-K/JKSV", Calendar}},
    {"checkpoint.nro", {"BernardoGiordano/Checkpoint"}},
    {"wiliwili.nro", {"xfangfang/wiliwili"}},
    {"switchfin.nro", {"dragonflylee/switchfin"}},
    {"moonlight-switch.nro", {"XITRIX/Moonlight-Switch"}},
    {"pplay.nro", {"Cpasjuste/pplay", Platform}},
    {"ftpd.nro", {"mtheall/ftpd"}},
    {"nx-activity-log.nro", {"zdm65477730/NX-Activity-Log", Branch}},
    {"goldleaf.nro", {"XorTroll/Goldleaf"}},
    {"simplemodmanager.nro", {"nadrino/SimpleModManager"}},
    {"simplemoddownloader.nro", {"PoloNX/SimpleModDownloader"}},
    {"switch-time.nro", {"3096/switch-time"}},
    {"vgedit.nro", {"vgmoose/vgedit"}},
    {"nx-shell.nro", {"joel16/NX-Shell", Branch}},
    {"switch_90dns_tester.nro", {"meganukebmp/Switch_90DNS_tester"}},
    {"aio-switch-updater.nro", {"HamletDuFromage/aio-switch-updater"}},
    {"ovlmenu.ovl", {"ppkantorski/Ultrahand-Overlay", Service}},
    {"statusmonitor.ovl", {"masagrator/Status-Monitor-Overlay", Service}},
    {"sys-clk.nro", {"retronx-team/sys-clk", Service}},
    {"sys-clk.ovl", {"retronx-team/sys-clk", Service}},
    {"sysdvr.nro", {"exelix11/SysDVR", Service}},
    {"fpslocker.ovl", {"masagrator/FPSLocker", Service}},
    {"quickntp.ovl", {"nedex/QuickNTP", Service}},
    {"ovl-sysmodules.ovl", {"WerWolv/ovl-sysmodules", Service}},
    {"emuiibo.ovl", {"XorTroll/emuiibo", Service}},
    {"ldn_mitm.ovl", {"spacemeowx2/ldn_mitm", Service}},
    {"hbmenu.nro", {"switchbrew/nx-hbmenu", Service}}};
struct Program {
    string path, title, ver, base, record, repo;
    Kind kind = Normal;
    bool ovl = false, canSave = false;
};
vector<Program> programs;
std::map<string, string> releases, errors;
string pending, query, downTarget;
int filter = 0;
string lower(string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
bool suffix(const string& path, const string& s) {
    return path.size() >= s.size() && path.compare(path.size() - s.size(), s.size(), s) == 0;
}
string jsonVersion(const string& data) {
    jsmn_parser parser;
    jsmn_init(&parser);
    jsmntok_t tokens[240];
    int n = jsmn_parse(&parser, data.data(), data.size(), tokens, 240);
    if (n < 3 || tokens[0].type != JSMN_OBJECT)
        return {};
    for (int i = 1; i + 1 < n; i++) {
        if (tokens[i].type != JSMN_STRING || tokens[i].size != 1 || tokens[i + 1].type != JSMN_STRING)
            continue;
        if (data.compare(tokens[i].start, tokens[i].end - tokens[i].start, "version") == 0) {
            int len = tokens[i + 1].end - tokens[i + 1].start;
            if (len >= 1 && len <= 48)
                return data.substr(tokens[i + 1].start, len);
        }
    }
    return {};
}
std::map<string, string> records() {
    std::map<string, string> m;
    const string root = "sdmc:/switch/appstore/.get/packages/";
    for (const string& dir : listDir(root)) {
        string folder = root + dir + "/";
        string v = jsonVersion(readFile(folder + "info.json", 131072));
        std::istringstream in(readFile(folder + "manifest.install", 512 * 1024));
        string l;
        while (std::getline(in, l)) {
            if (l.size() < 5 || l.size() > 800 || l[1] != ' ' || (l[0] != 'U' && l[0] != 'E'))
                continue;
            auto start = l.find_first_not_of(" /", 2);
            if (start == string::npos)
                continue;
            if (l.back() == '\r')
                l.pop_back();
            auto p = lower("sdmc:/" + l.substr(start));
            if (suffix(p, ".nro") || suffix(p, ".ovl")) {
                auto tag = v.empty() ? "有记录，版本不明" : v;
                if (m.count(p) && m.at(p) != tag)
                    m[p] = "多个记录";
                else
                    m[p] = tag;
            }
        }
    }
    return m;
}
void scan() {
    busy("正在核对程序、插件和商店记录");
    const auto registry = records();
    programs.clear();
    auto add = [&](const string& path, bool overlay) {
        string base = path.substr(path.rfind('/') + 1), key = lower(base);
        if (!suffix(key, overlay ? ".ovl" : ".nro") || isDir(path))
            return;
        Program p{};
        p.path = path;
        p.base = key;
        p.ovl = overlay;
        p.title = programName(path);
        p.ver = version(path);
        if (p.title.empty())
            p.title = base;
        if (auto rec = registry.find(lower(path)); rec != registry.end())
            p.record = rec->second;
        if (auto s = sources.find(key); s != sources.end()) {
            p.repo = s->second.repo;
            p.kind = s->second.kind;
        }
        p.canSave = !overlay && backups::eligible(path);
        programs.push_back(std::move(p));
    };
    const string folder = "sdmc:/switch/";
    for (auto& name : listDir(folder)) {
        if (name.empty() || name[0] == '.')
            continue;
        auto path = folder + name;
        if (!isDir(path))
            add(path, false);
        else
            for (auto& file : listDir(path))
                if (!file.empty() && file[0] != '.')
                    add(path + "/" + file, false);
    }
    for (auto& file : listDir(folder + ".overlays"))
        if (!file.empty() && file[0] != '.')
            add(folder + ".overlays/" + file, true);
    if (exists("sdmc:/hbmenu.nro"))
        add("sdmc:/hbmenu.nro", false);
    std::sort(programs.begin(), programs.end(), [](auto& a, auto& b) {
        if (a.ovl != b.ovl)
            return !a.ovl;
        return strcasecmp(a.title.c_str(), b.title.c_str()) < 0;
    });
}
string special(const Program& p) {
    if (p.base.find("dbi") == 0)
        return "请核对语言和构建，原程序与翻译需要配套。";
    if (p.base == "tinfoil.nro")
        return "仅记录安装器，主屏程序版本未知。";
    if (p.base == "hbmenu.nro")
        return "自制软件菜单。不要单独替换启动入口。";
    if (p.base == "haze.nro" || p.base == "daybreak.nro")
        return "大气层配套程序，随对应系统环境维护。";
    if (p.base == "harborapps.nro")
        return "当前软件。通过整套发行包维护。";
    if (p.kind == Service || p.ovl)
        return "插件、界面与后台须配套核对。文件不代表已运行。";
    if (p.kind == Calendar)
        return "日期格式因构建而异，请按发布说明核对。";
    if (p.kind == Platform)
        return "只选 Switch 的发行文件。其他平台版本不可直接比较。";
    if (p.kind == Branch || p.repo.empty())
        return "来源或分支待确认，请勿直接覆盖。";
    return "仓库按文件名匹配。安装前核对分支、平台和依赖。";
}
bool dotted(string s, std::array<unsigned, 4>& out) {
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V'))
        s.erase(0, 1);
    if (s.empty() || s.back() == '.')
        return false;
    int i = 0;
    std::istringstream ss(s);
    while (std::getline(ss, s, '.')) {
        if (i == 4 || s.empty() || s.size() > 5 || (s.size() > 1 && s[0] == '0'))
            return false;
        unsigned x = 0;
        for (char c : s) {
            if (c < '0' || c > '9')
                return false;
            x = x * 10 + c - '0';
        }
        out[i++] = x;
    }
    return i >= 2;
}
string status(const Program& p) {
    if (p.repo.empty())
        return "手动核对";
    if (p.repo == pending)
        return downTarget.empty() ? "查询中" : "下载中";
    if (errors.count(p.repo))
        return "查询失败";
    auto i = releases.find(p.repo);
    if (i == releases.end())
        return "未查询";
    if (p.kind != Normal)
        return "需核对";
    std::array<unsigned, 4> a{}, b{};
    if (!dotted(p.ver, a) || !dotted(i->second, b))
        return "需核对";
    return a < b ? "有新版" : a > b ? "本机较高" : "版本相同";
}
string details(const Program& p) {
    string msg = "文件版本   " + (p.ver.empty() ? "未声明" : p.ver) + "\n商店记录   " +
                 (p.record.empty() ? "未匹配" : p.record);
    if (!p.repo.empty()) {
        msg += "\n" + p.repo;
        if (!pending.empty() && p.repo == pending)
            msg += downTarget.empty() ? "\n正在查询 GitHub…" : "\n下载并核对文件中…";
        else if (errors.count(p.repo))
            msg += "\n" + errors.at(p.repo);
        else if (releases.count(p.repo))
            msg += "\n发布标签   " + releases.at(p.repo) + "  ·  " + status(p);
    }
    return msg + "\n\n" + special(p) + "\n\n" + p.path;
}
void render();
void check(string repo) {
    if (!pending.empty()) {
        toast("请等当前查询完成");
        return;
    }
    if (!updates::start(repo)) {
        toast("无法开始查询");
        return;
    }
    pending = repo;
    errors.erase(repo);
    render();
    toast("正在查询 GitHub 正式发布标签");
}
void search() {
    if (query.empty()) {
        auto v = keyboard("搜索程序名或文件名", "", 40);
        if (v.empty())
            return;
        query = lower(v);
    } else
        query.clear();
    render();
    select(Inventory);
}
void download(const Program& p) {
    if (!pending.empty()) {
        toast("已有网络任务");
        return;
    }
    if (transfer::active() || lan::running()) {
        toast("请先停止传输服务");
        return;
    }
    confirm("下载独立 NRO？",
            p.repo + "   " + releases.at(p.repo) +
                "\n只下载同名独立程序到 /Transfer。将核对发布附件 "
                "SHA-256，安装前还需确认。\n\n请确认项目分支与现有程序一致。",
            "下载", [p] {
                string filename = p.path.substr(p.path.rfind('/') + 1);
                if (!updates::download(p.repo, filename)) {
                    toast("无法开始下载，请检查文件名");
                    return;
                }
                pending = p.repo;
                downTarget = p.path;
                render();
                toast("正在下载，完成后会提示安装");
            });
}
Item card(const Program& p, bool checking) {
    auto title = p.title, path = p.path, repo = p.repo;
    Action checkAction, alt, backup;
    if (!repo.empty())
        checkAction = {"查版本", [repo] { check(repo); }};
    if (p.canSave)
        backup = {"备份程序", [path] { backups::save(path); }};
    string desc = details(p);
    if (checking && p.canSave && p.kind == Normal && releases.count(repo) && !errors.count(repo) &&
        status(p) == "有新版") {
        alt = {"下载新版", [p] { download(p); }};
        desc += "\nX 下载同名独立 NRO，验证后确认替换。";
    } else if (checking && p.canSave)
        alt = {"本地安装", files::inbox};
    string badge = p.ovl ? "插件" : "程序";
    if (!p.record.empty() && !p.ver.empty() && p.record != p.ver)
        badge = "记录不同";
    string v = p.ver.empty() ? "未知版本" : p.ver;
    return {title,
            v + "  ·  " + (checking ? repo : path.substr(5)),
            checking ? status(p) : badge,
            title,
            desc,
            checking ? checkAction : Action{},
            checking ? alt : checkAction,
            backup};
}
void render() {
    int plugins = (int)std::count_if(programs.begin(), programs.end(), [](auto& p) { return p.ovl; });
    const string counts = fmt("%d 个程序   ·   %d 个插件", int(programs.size()) - plugins, plugins);
    const char* kinds[] = {"全部", "仅程序", "仅插件", "记录不同"};
    auto& home = tabs[Inventory].items;
    auto& checks = tabs[Updates].items;
    home.clear();
    checks.clear();
    home.push_back({"软件与插件",
                    counts,
                    kinds[filter],
                    "本机软件清单",
                    "清单范围   /switch "
                    "及下一层目录、隐藏插件目录和根菜单。\n按文件内声明的版本显示，另核对默认商店记录。\n\n按"
                    " A 搜索，按 Y 切换筛选。传输完成后重新进入或按 X 扫描。" +
                        (query.empty() ? string{} : "\n搜索   " + query),
                    {query.empty() ? "搜索" : "清除搜索", search},
                    {"重新扫描",
                     [] {
                         app::refreshInventory();
                         select(Inventory);
                     }},
                    {"筛选", [] {
                         filter = (filter + 1) % 4;
                         render();
                         select(Inventory);
                     }}});
    checks.push_back({"更新说明",
                      pending.empty() ? "按需查询 GitHub 正式版"
                                      : (downTarget.empty() ? "正在查询 " : "正在下载 ") + pending,
                      "按需",
                      "逐项检查更新",
                      "选择下方程序按 A 查询。有新版时按 X 下载同名独立 NRO，先核对 GitHub "
                      "附件摘要，再确认安装。\n\n压缩包、插件和版本不明确的项目请另行核对。也可从 /Transfer "
                      "选择可信文件安装。",
                      {"本地安装", files::inbox},
                      {"传输工具", [] { select(Connect); }},
                      {"程序备份", [] { select(History); }}});
    for (auto& p : programs) {
        if (!p.repo.empty())
            checks.push_back(card(p, true));
        if ((filter == 1 && p.ovl) || (filter == 2 && !p.ovl) ||
            (filter == 3 && (p.record.empty() || p.ver.empty() || p.ver == p.record)))
            continue;
        if (!query.empty() && lower(p.title + " " + p.base).find(query) == string::npos)
            continue;
        home.push_back(card(p, false));
    }
    if (home.size() == 1)
        home.front().subtitle = "未找到匹配项，请调整筛选或搜索";
}
void connections() {
    tabs[Connect].items = {
        transfer::card(),
        lan::card(),
        {"传输目录",
         "/Transfer",
         "收件箱",
         "接收与安装",
         "按 A 进入传输目录。选中可信的独立 NRO 后按 A "
         "查看安装位置和版本。\n\n如需更换同名程序，请先停止传输服务。软件管家会在替换前另存旧版并核对文件。",
         {"打开目录", files::inbox}}};
}
} // namespace
namespace app {
bool downloading() {
    return !downTarget.empty();
}
void installLocal(const std::string& file) {
    if (transfer::active() || lan::running() || downloading()) {
        toast("请先停止传输服务或等待下载完成");
        return;
    }
    auto base = lower(file.substr(file.rfind('/') + 1));
    vector<string> matches;
    for (auto& p : programs)
        if (!p.ovl && p.base == base)
            matches.push_back(p.path);
    if (matches.size() > 1) {
        alert("有多个同名程序", "无法确定替换位置，已停止安装。");
        return;
    }
    string path = matches.empty() ? "sdmc:/switch/" + file.substr(file.rfind('/') + 1) : matches.front();
    backups::install(file, path, false);
}
void refreshInventory() {
    scan();
    render();
    connections();
}
void init() {
    tabs = {{"本机软件", {}}, {"检查更新", {}}, {"文件", {}}, {"连接传输", {}}, {"程序备份", {}}};
    refreshInventory();
    tabs[Files] = files::browse();
    tabs[History] = backups::page();
    select(Inventory);
}
void tick() {
    lan::tick();
    transfer::tick();
    static u64 next = 0;
    if (tab == Connect && armGetSystemTick() >= next) {
        connections();
        next = armGetSystemTick() + armGetSystemTickFreq() / 5;
    }
    if (pending.empty() || modalOpen())
        return;
    string tag, err;
    if (!updates::poll(tag, err))
        return;
    if (!downTarget.empty()) {
        string path = downTarget;
        downTarget.clear();
        pending.clear();
        render();
        tabs[Files] = files::browse();
        if (!err.empty() || tag.empty())
            alert("下载未完成", err.empty() ? "没有收到附件" : err);
        else
            backups::install(tag, path, true);
        return;
    }
    if (!err.empty() || tag.empty()) {
        errors[pending] = err.empty() ? "没有找到正式发布" : err;
        toast(errors[pending]);
    } else {
        releases[pending] = tag;
        toast("发布标签   " + tag);
    }
    pending.clear();
    render();
}
bool back() {
    if (tab == Files && files::back())
        return true;
    if (tab == Inventory && (!query.empty() || filter)) {
        query.clear();
        filter = 0;
        render();
        select(Inventory);
        return true;
    }
    return false;
}
void stop() {
    transfer::stop();
    lan::stop();
    updates::stop();
}
} // namespace app
