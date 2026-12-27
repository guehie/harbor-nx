#include "ui.hpp"
#include "game_vault.hpp"
#include "game_mods.hpp"
#include <memory>
#include <switch.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sys/stat.h>
#define JSMN_STATIC
#include "../third_party/jsmn.h"

namespace {
using namespace ui;
enum Page { Library, Saves, Mods, Players, Stats };
struct Player {
    AccountUid uid;
    string name;
};
struct Game {
    u64 id{};
    string name, version, content;
    bool record{}, statsOK{};
    PdmPlayStatistics stats{};
    vector<FsSaveDataInfo> saves;
};
enum ArchiveSource { Jksv, Check, Sphaira };
const char* archiveSources[] = {"JKSV", "Checkpoint", "Sphaira"};
const char* orders[] = {"最近游玩", "游玩时长", "游戏名称"};
vector<Game> games;
vector<Player> players;
vector<int> visible;
string filter, status;
int user{}, order{}, active{-1}, shownSaves{-1}, shownMods{-1}, lastTab{};
bool haveNs{}, haveAcc{}, havePdm{}, haveSaves{};
string idText(u64 id) {
    return fmt("%016llX", (unsigned long long)id);
}
bool same(AccountUid a, AccountUid b) {
    return !std::memcmp(&a, &b, sizeof a);
}
string lower(string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
string clean(string s) {
    for (char& c : s)
        if ((unsigned char)c < 32)
            c = ' ';
    return s;
}
string stamp(u64 sec) {
    if (!sec)
        return "无记录";
    TimeCalendarTime c{};
    TimeCalendarAdditionalInfo info{};
    if (R_FAILED(timeToCalendarTimeWithMyRule(sec, &c, &info)))
        return "时间未知";
    return fmt("%04u-%02u-%02u %02u:%02u", c.year, c.month, c.day, c.hour, c.minute);
}
string duration(u64 ns) {
    u64 min = ns / 60000000000ULL;
    if (!min && ns)
        return "不足 1 分钟";
    if (min < 60)
        return fmt("%u 分钟", (unsigned)min);
    return fmt("%u 小时 %02u 分", (unsigned)(min / 60), (unsigned)(min % 60));
}
string saveSummary(const Game& g) {
    if (!haveSaves)
        return "系统存档信息不可用";
    u64 personal = 0, shared = 0;
    int files = 0;
    for (const auto& s : g.saves) {
        if (s.save_data_type == FsSaveDataType_Device)
            shared += s.size;
        else if (!user || same(s.uid, players[user].uid)) {
            personal += s.size;
            ++files;
        }
    }
    string out = user ? "玩家存档  " : "全机玩家存档  ";
    out += files ? bytes(personal) : "未发现";
    if (shared)
        out += "\n设备共享  " + bytes(shared);
    return out;
}

void readPlayers() {
    players = {{{}, "全机统计"}};
    AccountUid ids[8]{};
    s32 n = 0;
    if (!haveAcc || R_FAILED(accountListAllUsers(ids, 8, &n))) {
        status += "玩家列表不可用。";
        return;
    }
    for (int i = 0; i < n && i < 8; i++) {
        AccountProfile p{};
        AccountProfileBase b{};
        string name = fmt("玩家 %d", i + 1);
        if (R_SUCCEEDED(accountGetProfile(&p, ids[i]))) {
            if (R_SUCCEEDED(accountProfileGet(&p, nullptr, &b)) && b.nickname[0])
                name = clean(string(b.nickname, strnlen(b.nickname, sizeof b.nickname)));
            accountProfileClose(&p);
        }
        players.push_back({ids[i], name});
    }
}
string contentSummary(u64 id) {
    int extras = 0;
    bool sdCard = false, internal = false, card = false;
    for (int offset = 0; offset < 4096;) {
        NsApplicationContentMetaStatus entries[32]{};
        s32 n = 0;
        if (R_FAILED(nsListApplicationContentMetaStatus(id, offset, entries, 32, &n)) || n < 0 || n > 32)
            return {};
        for (int i = 0; i < n; ++i) {
            sdCard |= entries[i].storageID == NcmStorageId_SdCard;
            internal |= entries[i].storageID == NcmStorageId_BuiltInUser;
            card |= entries[i].storageID == NcmStorageId_GameCard;
            if (entries[i].meta_type == NcmContentMetaType_AddOnContent)
                ++extras;
        }
        if (n < 32)
            break;
        offset += n;
    }
    string out;
    if (sdCard)
        out += "SD 卡  ";
    if (internal)
        out += "主机  ";
    if (card)
        out += "卡带  ";
    if (extras)
        out += fmt("追加内容 %d 项", extras);
    return out;
}
void readGames() {
    games.clear();
    std::map<u64, Game> titles;
    s32 offset = 0;
    while (haveNs && offset < 4096) {
        NsApplicationRecord records[64]{};
        s32 count = 0;
        Result rc = nsListApplicationRecord(records, 64, offset, &count);
        if (R_FAILED(rc)) {
            status += fmt("应用列表读取失败 0x%X。", rc);
            break;
        }
        for (int i = 0; i < count; i++)
            if (records[i].application_id)
                titles[records[i].application_id].record = true;
        offset += count;
        if (count < 64)
            break;
    }
    if (offset >= 4096)
        status += "仅载入前 4096 条应用记录。";
    if (!haveNs)
        status += "系统应用服务不可用。";
    FsSaveDataInfoReader reader{};
    haveSaves = R_SUCCEEDED(fsOpenSaveDataInfoReader(&reader, FsSaveDataSpaceId_User));
    if (haveSaves) {
        for (;;) {
            FsSaveDataInfo saves[32]{};
            s64 n = 0;
            if (R_FAILED(fsSaveDataInfoReaderRead(&reader, saves, 32, &n))) {
                haveSaves = false;
                break;
            }
            if (!n)
                break;
            for (int i = 0; i < n; i++) {
                const auto& s = saves[i];
                if (s.application_id &&
                    (s.save_data_type == FsSaveDataType_Account || s.save_data_type == FsSaveDataType_Device))
                    titles[s.application_id].saves.push_back(s);
            }
        }
        fsSaveDataInfoReaderClose(&reader);
    }
    if (!haveSaves)
        status += "系统存档列表不可用。";
    if (!havePdm)
        status += "游玩统计服务不可用。";
    for (const string& name : listDir("sdmc:/HarborGames/backups")) {
        u64 id = 0;
        if (!vault::parseHex(name, id) || !id || titles.count(id))
            continue;
        for (const auto& d : listDir("sdmc:" + vault::root(id))) {
            vault::Record r;
            if (vault::component(d) && d[0] != '.' && r.parse(id, vault::root(id) + "/" + d)) {
                titles[id].id = id;
                break;
            }
        }
    }
    static NsApplicationControlData control;
    games.reserve(titles.size());
    for (auto& entry : titles) {
        Game& g = entry.second;
        g.id = entry.first;
        if (games.size() % 32 == 0)
            busy(fmt("载入游戏  %u / %u", (unsigned)games.size(), (unsigned)titles.size()));
        u64 actual = 0;
        if (haveNs &&
            R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, g.id, &control,
                                                    sizeof control, &actual)) &&
            actual >= sizeof(NacpStruct)) {
            NacpLanguageEntry* lang = nullptr;
            if (R_SUCCEEDED(nacpGetLanguageEntry(&control.nacp, &lang)) && lang)
                g.name = clean(string(lang->name, strnlen(lang->name, sizeof lang->name)));
            auto& ver = control.nacp.display_version;
            g.version = clean(string(ver, strnlen(ver, sizeof ver)));
        }
        if (g.name.empty())
            g.name = idText(g.id);
        if (g.record)
            g.content = contentSummary(g.id);
        games.push_back(std::move(g));
    }
}
void readStats() {
    if (!havePdm)
        return;
    for (auto& g : games) {
        g.stats = {};
        Result rc = user ? pdmqryQueryPlayStatisticsByApplicationIdAndUserAccountId(g.id, players[user].uid,
                                                                                    false, &g.stats)
                         : pdmqryQueryPlayStatisticsByApplicationId(g.id, false, &g.stats);
        g.statsOK = R_SUCCEEDED(rc);
        if (!g.statsOK)
            g.stats = {};
    }
}

// Recognize only SD paths. Configured roots cannot select another mounted device.
string sd(string p) {
    if (p.compare(0, 5, "sdmc:") == 0)
        p.erase(0, 5);
    while (!p.empty() && p.back() == '/')
        p.pop_back();
    if (p.empty() || p[0] != '/' || p.size() > 700 || p.find(':') != string::npos ||
        p.find('\\') != string::npos || p.find('\0') != string::npos ||
        (p + "/").find("/../") != string::npos || (p + "/").find("/./") != string::npos)
        return {};
    return "sdmc:" + p;
}
string cfgValue(const string& s, const string& key) {
    for (size_t i = 0; i < s.size();) {
        auto e = s.find('\n', i);
        if (e == string::npos)
            e = s.size();
        string line = s.substr(i, e - i);
        i = e + 1;
        auto eq = line.find('=');
        if (eq == string::npos || lower(line.substr(0, line.find_first_of(" =\t"))) != lower(key))
            continue;
        auto a = line.find('"', eq), b = line.rfind('"');
        if (a != string::npos && b > a)
            return line.substr(a + 1, b - a - 1);
    }
    return {};
}
// Read only the named objects needed from JKSV and Checkpoint settings.
struct Json {
    string src;
    vector<jsmntok_t> tok;
    explicit Json(string path) : src(readFile(path, 256 * 1024)) {
        if (src.empty())
            return;
        jsmn_parser parser;
        jsmn_init(&parser);
        tok.resize(8192);
        int n = jsmn_parse(&parser, src.data(), src.size(), tok.data(), tok.size());
        tok.resize(n > 0 && tok[0].type == JSMN_OBJECT ? n : 0);
    }
    bool valid(int i) const {
        return i >= 0 && i < (int)tok.size();
    }
    string str(int i) const {
        if (!valid(i) || tok[i].type != JSMN_STRING)
            return {};
        string v = src.substr(tok[i].start, tok[i].end - tok[i].start);
        for (auto a = v.find("\\/"); a != string::npos; a = v.find("\\/", a + 1))
            v.erase(a, 1);
        return v;
    }
    int field(int parent, const string& name) const {
        if (!valid(parent) || tok[parent].type != JSMN_OBJECT)
            return -1;
        for (int i = parent + 1; valid(i + 1) && tok[i + 1].end < tok[parent].end;) {
            if (lower(str(i)) == lower(name))
                return i + 1;
            int end = tok[i + 1].end;
            i += 2;
            while (valid(i) && tok[i].start < end)
                ++i;
        }
        return -1;
    }
    int byId(int parent, const string& id) const {
        int i = field(parent, id);
        return i < 0 ? field(parent, "0x" + id) : i;
    }
};

string norm(string s) {
    s = lower(s);
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return c < 128 && !std::isalnum(c); }),
            s.end());
    return s;
}
struct Folder {
    string path;
    int tool;
    bool byName;
};
vector<Folder> backupDirs(const Game& g) {
    string id = idText(g.id), key = norm(g.name);
    vector<Folder> out;
    std::set<string> seen;
    auto add = [&](const string& path, int tool, bool weak = false) {
        string p = sd(path);
        if (!p.empty() && seen.insert(lower(p)).second && isDir(p))
            out.push_back({p, tool, weak});
    };
    auto match = [&](string root, int tool) {
        root = sd(root);
        if (root.empty())
            return;
        for (const auto& name : listDir(root)) {
            if (name.empty() || name[0] == '.')
                continue;
            bool byId = lower(name).find(lower(id)) != string::npos;
            if (byId || (!key.empty() && norm(name) == key))
                add(root + "/" + name, tool, !byId);
        }
    };
    match("/switch/Checkpoint/saves", Check);
    Json cfg("sdmc:/switch/Checkpoint/config.json");
    int folders = cfg.field(cfg.byId(cfg.field(0, "additional_save_folders"), id), "folders");
    if (cfg.valid(folders) && cfg.tok[folders].type == JSMN_ARRAY) {
        for (int i = folders + 1; cfg.valid(i) && cfg.tok[i].end < cfg.tok[folders].end; ++i)
            add(cfg.str(i), Check);
    }
    const string jk = "sdmc:/config/JKSV/";
    string oldRoot = cfgValue(readFile(jk + "JKSV.cfg"), "workDir");
    string oldName = cfgValue(readFile(jk + "titleDefs.txt"), "0x" + id);
    Json js(jk + "JKSV.json"), paths(jk + "Paths.json");
    string newRoot = js.str(js.field(0, "WorkingDirectory")), newName = paths.str(paths.byId(0, id));
    std::set<string> roots{"sdmc:/JKSV", sd(oldRoot), sd(newRoot)};
    for (const auto& root : roots) {
        if (root.empty())
            continue;
        for (const auto& name : {oldName, newName})
            if (!name.empty()) {
                if (!sd(name).empty())
                    add(name, Jksv);
                else if (name.find('/') == string::npos)
                    add(root + "/" + name, Jksv);
            }
        match(root, Jksv);
    }
    match("/dumps/Save", Sphaira);
    match("/dumps/Save Device", Sphaira);
    return out;
}

// Only inspect the metadata file or the first ZIP entry. Sphaira writes a
// single uncompressed DEFLATE block for this entry. Never extract archive paths.
bool metadata(const string& path, bool folder, FsSaveDataAttribute& attr) {
    const string filename = ".nx_save_meta.bin";
    unsigned char data[512]{};
    FILE* f = std::fopen((folder ? path + "/" + filename : path).c_str(), "rb");
    if (!f)
        return false;
    const size_t n = std::fread(data, 1, sizeof data, f);
    std::fclose(f);
    auto word = [&](size_t i) { return unsigned(data[i]) + (unsigned(data[i + 1]) << 8); };
    size_t p = 0;
    if (!folder) {
        if (n < 30 + filename.size() || std::memcmp(data, "PK\003\004", 4) || (word(6) & 1) ||
            word(26) != filename.size() || std::memcmp(data + 30, filename.data(), filename.size()))
            return false;
        p = 30 + filename.size() + word(28);
        if (word(8) == 8) {
            if (n < p + 5 || (data[p] & 7) != 1 || word(p + 1) != 128 || word(p + 3) != (65535 - 128))
                return false;
            p += 5;
        } else if (word(8) != 0)
            return false;
    }
    if (n < p + 128 || std::memcmp(data + p, "VSKJ\001\000\000\000", 8))
        return false;
    std::memcpy(&attr, data + p + 8, sizeof attr);
    return attr.application_id &&
           (attr.save_data_type == FsSaveDataType_Account || attr.save_data_type == FsSaveDataType_Device);
}
bool hasFiles(const string& dir, int depth, int& budget) {
    for (const string& f : listDir(dir)) {
        if (--budget < 0)
            break;
        if (f.empty() || f[0] == '.')
            continue;
        string child = dir + "/" + f;
        struct stat st{};
        if (stat(child.c_str(), &st))
            continue;
        if (S_ISREG(st.st_mode) && st.st_size > 0)
            return true;
        if (depth && S_ISDIR(st.st_mode) && hasFiles(child, depth - 1, budget))
            return true;
    }
    return false;
}
string ownerOf(const FsSaveDataAttribute& a) {
    if (a.save_data_type == FsSaveDataType_Device)
        return "设备共享";
    for (size_t i = 1; i < players.size(); i++)
        if (same(a.uid, players[i].uid))
            return players[i].name + (i == (size_t)user ? "（当前）" : "");
    return "未识别的账号";
}

std::unique_ptr<vault::Job> operation;
vector<Tab> savedPages;
std::map<string, string> verification;
int historyMode{};
const char* historyViews[] = {"全部记录", "本机快照", "外部记录"};
void fillSaves(const Game& g);

string owner(const FsSaveDataInfo& s) {
    if (s.save_data_type == FsSaveDataType_Device)
        return "设备共享";
    for (size_t i = 1; i < players.size(); ++i)
        if (same(players[i].uid, s.uid))
            return players[i].name + fmt(" · 玩家 %u", (unsigned)i);
    return "未知玩家 · " + idText(s.uid.uid[0]).substr(8);
}
bool inScope(const FsSaveDataInfo& s) {
    return !user || s.save_data_type == FsSaveDataType_Device || same(s.uid, players[user].uid);
}
string summary(const vault::Tree& tree) {
    string out = fmt("%u 个文件  ·  ", tree.files) + bytes(tree.total) + "\n";
    size_t shown = 0;
    for (const auto& entry : tree.items) {
        if (entry.length < 0)
            continue;
        if (++shown > 60) {
            out += "…仅列出前 60 个文件。";
            break;
        }
        out += entry.rel + "  ·  " + bytes(entry.length) + "\n";
    }
    return out;
}
void inspectLive(FsSaveDataInfo s) {
    busy("正在只读检查存档");
    vault::Source src;
    vault::Tree tree;
    auto err = src.open(s);
    if (err.empty())
        err = vault::scan(&src.fs, "", tree);
    alert("存档内容 · " + owner(s), err.empty() ? summary(tree) : err);
}
void inspectSD(string path) {
    busy("正在读取文件清单");
    vault::Tree tree;
    auto err = vault::scan(fsdevGetDeviceFileSystem("sdmc"), path, tree);
    alert("文件内容", err.empty() ? summary(tree) : err);
}
void finishJob(bool cancelled = false) {
    auto& j = *operation;
    j.close();
    bool exporting = !j.finalPath.empty();
    string msg, title;
    if (cancelled || !j.error.empty()) {
        title = cancelled ? "操作已取消" : "未通过检查";
        msg = cancelled ? "系统存档未改动。" : j.error;
        if (j.staged)
            msg += "\n未提交的临时数据保留在\n" + j.base;
        if (!exporting && !cancelled)
            verification[j.base] = "校验失败";
    } else {
        title = exporting ? "已备份并回读核对" : "内容校验通过";
        msg = owner(j.record.info) + fmt("\n%u 个文件  ·  ", (unsigned)j.record.files) +
              bytes(j.record.bytes) + "\n" + j.base + "\n文件内容、路径和清单一致。未执行恢复。";
        verification[j.base] = "本次通过";
    }
    int selected = j.returnRow;
    operation.reset();
    tabs = std::move(savedPages);
    select(Saves);
    if (exporting)
        historyMode = 1;
    fillSaves(games[active]);
    shownSaves = active;
    select(Saves, selected);
    alert(title, msg);
}
void cancelJob() {
    confirm("取消当前任务？",
            operation->staged ? "系统存档不会修改，未完成的文件将保留在临时目录中。"
                              : "停止本次校验，备份不会修改。",
            "停止", [] { finishJob(true); });
}
void startJob(FsSaveDataInfo s, string folder = {}) {
    if (active < 0 || s.application_id != games[active].id || !inScope(s)) {
        alert("无法继续", "统计范围已变化，请重新选择存档。");
        return;
    }
    busy(folder.empty() ? "正在检查源存档和可用空间" : "正在检查备份清单");
    auto j = std::make_unique<vault::Job>();
    j->returnRow = row;
    auto error = folder.empty() ? j->prepare(s) : j->verify(s.application_id, folder);
    if (!error.empty()) {
        if (j->staged)
            error += "\n未提交的临时目录\n" + j->base;
        if (!folder.empty()) {
            verification[folder] = "校验失败";
            shownSaves = -1;
        }
        alert("无法继续", error);
        return;
    }
    operation = std::move(j);
    savedPages = std::move(tabs);
    tabs = {{"存档任务", {{"准备中", "", "", "", "", {"取消", cancelJob}}}}};
    select(0);
}
void tickJob() {
    if (modalOpen())
        return;
    auto& j = *operation;
    j.tick();
    if (j.finished || !j.error.empty()) {
        finishJob();
        return;
    }
    auto& item = tabs[0].items[0];
    item.title = j.writing ? "导出存档" : j.staged ? "回读备份" : "核验备份";
    item.subtitle = owner(j.record.info);
    item.badge = fmt("%u%%", j.tree.total ? (unsigned)(100 * j.done / j.tree.total) : 0);
    item.heading = games[active].name;
    item.detail = item.title + "   " + bytes(j.done) + " / " + bytes(j.tree.total) + "\n" +
                  fmt("目录与文件   %u / %u", (unsigned)j.current, (unsigned)j.tree.items.size()) +
                  "\n请勿拔卡。按 B 可取消。\n" +
                  (j.current < j.tree.items.size() ? j.tree.items[j.current].rel : "");
}
void askBackup(FsSaveDataInfo s) {
    confirm("新建存档快照？",
            games[active].name + "\n" + owner(s) + fmt("  ·  槽位 %u", s.save_data_index) +
                "\n将明文副本保存到 SD 卡并回读核对。\n不覆盖旧备份或修改游戏存档。请妥善保管备份。",
            "备份", [s] { startJob(s); });
}
void fillSaves(const Game& g) {
    auto& rows = tabs[Saves].items;
    rows.clear();
    rows.push_back({});
    unsigned live = 0, history = 0, legacy = 0, broken = 0, hidden = 0;
    bool limited = false;
    Action choose = {"切换玩家", [] { select(Players, user); }};
    Action view = {"筛选记录", [] {
                       historyMode = (historyMode + 1) % 3;
                       shownSaves = -1;
                   }};
    for (auto s : g.saves) {
        if (!inScope(s) || s.save_data_rank != FsSaveDataRank_Primary)
            continue;
        ++live;
        string detail = g.name + "\n" + owner(s) + fmt("   槽位 %u", s.save_data_index) + "\n系统分配  " +
                        bytes(s.size) + "\n存档 ID  " + idText(s.save_data_id) +
                        "\n可先查看真实文件。每次备份创建独立快照，完成后自动回读核对。";
        rows.push_back({owner(s),
                        g.name + "  ·  " + bytes(s.size),
                        "本机存档",
                        "备份存档",
                        detail,
                        {"新建备份", [s] { askBackup(s); }},
                        {"文件列表", [s] { inspectLive(s); }},
                        choose});
    }
    auto home = vault::root(g.id);
    auto names = listDir("sdmc:" + home);
    std::reverse(names.begin(), names.end());
    for (const auto& folder : names) {
        if (!vault::component(folder))
            continue;
        if (folder[0] == '.') {
            if (folder.size() > 5 && folder.substr(folder.size() - 5) == ".part")
                ++broken;
            continue;
        }
        string base = home + "/" + folder;
        vault::Record r;
        if (!r.parse(g.id, base) || !isDir("sdmc:" + base + "/data")) {
            ++broken;
            continue;
        }
        if (!inScope(r.info)) {
            ++hidden;
            continue;
        }
        if (++history > 512 || historyMode == 2) {
            if (history > 512)
                limited = true;
            continue;
        }
        auto it = verification.find(base);
        string state = it == verification.end() ? "待校验" : it->second;
        string title = stamp(r.time);
        string detail = owner(r.info) + fmt("   槽位 %u", r.info.save_data_index) +
                        fmt("\n%u 个文件  ·  ", (unsigned)r.files) + bytes(r.bytes) + "\n" + state + "\n" +
                        base + "\n校验包含归属、相对路径、大小和内容，不能证明可恢复。";
        rows.push_back({title,
                        "快照 · " + owner(r.info),
                        state,
                        "快照  " + title,
                        detail,
                        {"校验内容", [base, s = r.info] { startJob(s, base); }},
                        {"文件列表", [base] { inspectSD(base + "/data"); }},
                        view});
    }
    if (historyMode != 1)
        for (auto& dir : backupDirs(g)) {
            for (const string& name : listDir(dir.path)) {
                if (!vault::component(name) || name[0] == '.')
                    continue;
                if (legacy >= 512) {
                    limited = true;
                    break;
                }
                string path = dir.path + "/" + name;
                struct stat st{};
                if (stat(path.c_str(), &st))
                    continue;
                const bool folder = S_ISDIR(st.st_mode);
                if (folder) {
                    int budget = 256;
                    if (!hasFiles(path, 4, budget)) {
                        if (budget < 0)
                            limited = true;
                        continue;
                    }
                } else if (!S_ISREG(st.st_mode) || name.size() < 5 ||
                           lower(name.substr(name.size() - 4)) != ".zip" || st.st_size < 22)
                    continue;
                FsSaveDataAttribute attr{};
                bool known = metadata(path, folder, attr);
                if (known && attr.application_id != g.id)
                    continue;
                if (known && user && attr.save_data_type == FsSaveDataType_Account &&
                    !same(attr.uid, players[user].uid)) {
                    ++hidden;
                    continue;
                }
                ++legacy;
                string who = known ? ownerOf(attr) : "归属待确认";
                string info = folder ? "文件夹" : "ZIP · " + bytes(st.st_size);
                string how = known ? "存档元信息" : (dir.byName ? "目录名近似匹配" : "目录 ID 或配置");
                string detail = g.name + "\n" + who + "  ·  " + info + "\n依据  " + how + "\n" + path +
                                "\n外部备份候选，无本机完整性记录。";
                Action inspect = folder ? Action{"文件列表", [path] { inspectSD(path.substr(5)); }}
                                        : Action{"查看详情", [name, detail] { alert(name, detail); }};
                rows.push_back({name, string(archiveSources[dir.tool]) + " · " + who,
                                known ? "有标识" : "候选", name, detail, inspect, choose, view});
            }
        }
    string desc = players[user].name + "  ·  " + historyViews[historyMode] +
                  fmt("\n本机 %u  ·  快照 %u", live, history);
    if (historyMode != 1)
        desc += fmt("  ·  外部 %u", legacy);
    if (hidden)
        desc += fmt("\n其他玩家记录 %u 项已隐藏。", hidden);
    if (broken)
        desc += fmt("\n未完成或缺清单的目录 %u 个。", broken);
    if (limited)
        desc += "\n部分记录未列出。";
    if (!haveSaves)
        desc += "\n系统存档服务不可用。";
    desc += live ? "\n选择玩家或共享存档新建备份。" : "\n当前范围未发现可导出的存档。";
    desc += "\n快照保存在 /HarborGames/backups/，只读校验，不写回游戏。";
    rows[0] = {g.name,
               "备份历史 · " + string(historyViews[historyMode]),
               fmt("%u 份", history),
               "存档与历史",
               desc,
               live ? Action{"选存档", [] { select(Saves, 1); }} : Action{"刷新", [] { shownSaves = -1; }},
               view,
               choose};
}

string listText(const vector<string>& details) {
    string body;
    for (const auto& v : details)
        body += v + "\n";
    if (details.size() >= 40)
        body += "仅展示前 40 条。\n";
    return body.empty() ? "没有可列出的条目。" : body;
}
void fillMods(const Game& g) {
    auto report = mods::analyze(g.id);
    auto& rows = tabs[Mods].items;
    rows.clear();
    string detail = fmt("模组 %u 个  ·  目标文件 %u 个", (unsigned)report.packs.size(), report.deployed) +
                    fmt("\n同路径差异 %u  ·  未核实 %u", report.conflicts, report.uncertain) +
                    "\n按相对路径、长度和内容比较 romfs 与 exefs。文件一致仅表示目标内容匹配。"
                    "\n每次最多比对 64 MiB。";
    if (report.partial)
        detail += "\n部分目录未完整读取，结果不完整。";
    Action refresh = {"复查", [] { shownMods = -1; }};
    rows.push_back({g.name,
                    "模组文件与目标目录",
                    fmt("%u 冲突", report.conflicts),
                    "文件冲突分析",
                    detail,
                    {"冲突路径", [text = listText(report.problems)] { alert("差异与未核实路径", text); }},
                    {"相同内容", [text = listText(report.duplicates)] { alert("重复文件", text); }},
                    refresh});
    for (const auto& p : report.packs) {
        string desc = fmt("目标一致 %u  ·  不同 %u\n未找到 %u  ·  未核实 %u", p.matched, p.different,
                          p.missing, p.uncertain) +
                      fmt("\n与其他模组冲突 %u  ·  相同 %u", p.conflicts, p.duplicates) + "\n" + p.root +
                      "\n仅核对文件，不推断游戏内生效状态。";
        string badge = p.conflicts             ? "路径冲突"
                       : p.matched == p.inputs ? "内容匹配"
                       : p.uncertain           ? "待核实"
                       : p.different           ? "有差异"
                                               : "未匹配";
        rows.push_back({p.name,
                        fmt("匹配游戏 ID · %u 个文件", p.inputs),
                        badge,
                        p.name,
                        desc,
                        {"比对明细", [text = listText(p.details)] { alert("文件比较", text); }},
                        {"冲突汇总", [] { select(Mods); }},
                        refresh});
    }
}

int libraryRow() {
    auto it = std::find(visible.begin(), visible.end(), active);
    return it == visible.end() ? 0 : (int)(it - visible.begin()) + 1;
}
void goHome() {
    select(Library, libraryRow());
}
void rebuild();
void reload();
void search() {
    if (!filter.empty())
        filter.clear();
    else {
        filter = clean(keyboard("搜索游戏名称或游戏 ID", "", 48));
        if (filter.empty())
            return;
    }
    rebuild();
    goHome();
}
void sortLibrary() {
    order = (order + 1) % 3;
    active = -1;
    rebuild();
    goHome();
    toast(string("按") + orders[order] + "排序");
}
void makeLibrary() {
    auto& rows = tabs[Library].items;
    visible.clear();
    rows.clear();
    string query = lower(filter);
    for (size_t i = 0; i < games.size(); ++i) {
        auto& g = games[i];
        if (query.empty() || lower(g.name).find(query) != string::npos ||
            lower(idText(g.id)).find(query) != string::npos)
            visible.push_back((int)i);
    }
    std::sort(visible.begin(), visible.end(), [](int i, int j) {
        auto &a = games[i], &b = games[j];
        u64 x = order == 0 ? a.stats.last_timestamp_user : a.stats.playtime;
        u64 y = order == 0 ? b.stats.last_timestamp_user : b.stats.playtime;
        if (order != 2 && x != y)
            return x > y;
        if (a.name != b.name)
            return a.name < b.name;
        return a.id < b.id;
    });
    if (std::find(visible.begin(), visible.end(), active) == visible.end())
        active = visible.empty() ? -1 : visible.front();
    string who = players[user].name;
    Action find = {filter.empty() ? "搜索" : "清除搜索", search};
    string desc = "统计范围  " + who + "\n排序  " + orders[order] + "\n";
    if (!query.empty())
        desc += "搜索  " + filter + "\n";
    if (games.empty())
        desc += "未读取到应用或存档，请尝试完整应用模式。\n";
    else if (visible.empty())
        desc += "没有匹配项，请清除搜索。\n";
    else
        desc += "选择游戏查看时间、存档和模组。应用记录可能包含已归档软件。\n";
    desc += status;
    rows.push_back({filter.empty() ? "浏览与筛选" : "搜索  " + filter,
                    who + " · " + orders[order],
                    fmt("%u 款", (unsigned)visible.size()),
                    "我的游戏库",
                    desc,
                    {"切换玩家", [] { select(Players, user); }},
                    {"更换排序", sortLibrary},
                    find});
    for (int i : visible) {
        auto& g = games[i];
        const auto& st = g.stats;
        string time = g.statsOK ? duration(st.playtime) : "统计不可用";
        string info = g.name + "\n" + idText(g.id);
        if (!g.version.empty())
            info += "   v" + g.version;
        if (!g.content.empty())
            info += "\n" + g.content;
        info += "\n" + who + "  ·  " + time;
        if (g.statsOK)
            info += fmt("  ·  %u 次", st.total_launches) + "\n最近  " + stamp(st.last_timestamp_user) +
                    "\n首次  " + stamp(st.first_timestamp_user);
        info += "\n" + saveSummary(g);
        if (!g.record)
            info += "\n仅找到存档或备份记录。";
        rows.push_back({g.name,
                        who + " · " + time,
                        g.statsOK ? fmt("%u 次", st.total_launches) : "未知",
                        g.name,
                        info,
                        {"存档",
                         [i] {
                             active = i;
                             select(Saves);
                         }},
                        {"模组",
                         [i] {
                             active = i;
                             select(Mods);
                         }},
                        find});
    }
}
void makePlayers() {
    auto& rows = tabs[Players].items;
    rows.clear();
    for (size_t i = 0; i < players.size(); ++i) {
        auto& p = players[i];
        string explain = i ? "仅显示该玩家的游玩时长、启动次数和个人存档。设备共享存档另列。"
                           : "使用系统记录的全机总数，不将其他玩家的时长归到当前账号。";
        explain += "\n选择后回到游戏库。切换玩家不会修改系统账号。";
        if (!i && players.size() == 1)
            explain += "\n没有可用的玩家资料。";
        rows.push_back({p.name,
                        i ? fmt("本机玩家 %u", (unsigned)i) : "所有玩家",
                        i == (size_t)user ? "已选" : "",
                        p.name,
                        explain,
                        {"选择",
                         [i] {
                             if (user != (int)i) {
                                 user = (int)i;
                                 busy("正在读取游玩记录");
                                 readStats();
                                 rebuild();
                             }
                             goHome();
                         }},
                        {"查看统计", [i] {
                             if (user != (int)i) {
                                 user = (int)i;
                                 busy("正在读取游玩记录");
                                 readStats();
                                 rebuild();
                             }
                             select(Stats);
                         }}});
    }
}
int ranking{};
void makeStats() {
    auto& rows = tabs[Stats].items;
    rows.clear();
    vector<int> played;
    u64 total = 0, count = 0;
    unsigned unknown = 0;
    for (int i = 0; i < (int)games.size(); ++i) {
        auto& g = games[i];
        if (!g.statsOK) {
            ++unknown;
            continue;
        }
        if (!g.stats.total_launches && !g.stats.playtime)
            continue;
        played.push_back(i);
        total += g.stats.playtime;
        count += g.stats.total_launches;
    }
    std::sort(played.begin(), played.end(), [](int a, int b) {
        const auto &x = games[a].stats, &y = games[b].stats;
        u64 p = ranking == 0 ? x.playtime : ranking == 1 ? x.total_launches : x.last_timestamp_user;
        u64 q = ranking == 0 ? y.playtime : ranking == 1 ? y.total_launches : y.last_timestamp_user;
        return p == q ? games[a].id < games[b].id : p > q;
    });
    const char* names[] = {"游玩时长", "启动次数", "最近游玩"};
    Action change = {"换个排行", [] {
                         ranking = (ranking + 1) % 3;
                         makeStats();
                         select(Stats);
                     }};
    string info = players[user].name + fmt("  ·  玩过 %u 款", (unsigned)played.size()) + "\n总时长  " +
                  duration(total) + fmt("\n启动 %llu 次", (unsigned long long)count);
    if (count)
        info += "  ·  次均 " + duration(total / count);
    if (!played.empty())
        info += "\n" + string(names[ranking]) + "第一\n" + games[played.front()].name;
    info += fmt("\n仅含库中可读的系统统计。%u 项不可用。", unknown);
    rows.push_back({players[user].name,
                    "切换玩家或排行方式",
                    names[ranking],
                    "游玩统计",
                    info,
                    {"切换玩家", [] { select(Players, user); }},
                    change,
                    {"刷新", reload}});
    int n = 0;
    for (int i : played) {
        auto& g = games[i];
        const auto& s = g.stats;
        string rank = fmt("%02d  ", ++n);
        string part = total ? fmt("%.1f%%", 100.0 * s.playtime / total) : "无时长";
        string detail =
            players[user].name + "  ·  " + duration(s.playtime) + fmt("\n启动 %u 次", s.total_launches);
        if (s.total_launches)
            detail += "  ·  次均 " + duration(s.playtime / s.total_launches);
        detail += "\n时长占比  " + part + "\n最近  " + stamp(s.last_timestamp_user) + "\n首次  " +
                  stamp(s.first_timestamp_user);
        rows.push_back({rank + g.name,
                        duration(s.playtime) + fmt("  ·  %u 次", s.total_launches),
                        part,
                        g.name,
                        detail,
                        {"查看游戏",
                         [i] {
                             active = i;
                             filter.clear();
                             makeLibrary();
                             goHome();
                         }},
                        change,
                        {"存档", [i] {
                             active = i;
                             filter.clear();
                             makeLibrary();
                             select(Saves);
                         }}});
    }
}
void rebuild() {
    makeLibrary();
    makePlayers();
    makeStats();
    shownSaves = shownMods = -1;
    for (int t : {Saves, Mods}) {
        tabs[t].items = {{active < 0 ? "请先选择游戏" : "读取游戏信息",
                          "游戏库",
                          "",
                          "游戏资料",
                          "在游戏库选择一款游戏查看相关信息。",
                          {"游戏库", goHome}}};
    }
}
void reload() {
    busy("正在读取游戏库");
    const u64 prev = active < 0 ? 0 : games[active].id;
    AccountUid uid = user ? players[user].uid : AccountUid{};
    status.clear();
    readPlayers();
    user = 0;
    for (size_t i = 1; i < players.size(); i++)
        if (same(players[i].uid, uid))
            user = (int)i;
    readGames();
    readStats();
    active = -1;
    for (size_t i = 0; i < games.size(); i++)
        if (games[i].id == prev)
            active = (int)i;
    rebuild();
    goHome();
}
} // namespace

namespace app {
void init() {
    ui::tabs = {{"游戏库", {}}, {"存档", {}}, {"模组", {}}, {"玩家", {}}, {"统计", {}}};
    haveNs = R_SUCCEEDED(nsInitialize());
    havePdm = R_SUCCEEDED(pdmqryInitialize());
    haveAcc = R_SUCCEEDED(accountInitialize(AccountServiceType_Application));
    reload();
}
void tick() {
    if (operation) {
        tickJob();
        return;
    }
    if (ui::tab == Library) {
        if (lastTab != Library && active >= 0)
            goHome();
        if (ui::row > 0 && ui::row <= (int)visible.size())
            active = visible[ui::row - 1];
    }
    if (ui::tab == Saves && active >= 0 && shownSaves != active) {
        ui::busy("正在匹配本地备份");
        fillSaves(games[active]);
        shownSaves = active;
        ui::select(Saves);
    } else if (ui::tab == Mods && active >= 0 && shownMods != active) {
        ui::busy("正在匹配本地模组");
        fillMods(games[active]);
        shownMods = active;
        ui::select(Mods);
    }
    lastTab = ui::tab;
}
bool back() {
    if (operation) {
        cancelJob();
        return true;
    }
    if (ui::tab != Library) {
        goHome();
        return true;
    }
    if (!filter.empty()) {
        search();
        return true;
    }
    return false;
}
void stop() {
    operation.reset();
    if (haveAcc)
        accountExit();
    if (havePdm)
        pdmqryExit();
    if (haveNs)
        nsExit();
}
} // namespace app
