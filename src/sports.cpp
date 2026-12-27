// HarborSports. Imported playlists and fixtures are read-only. Only user-added
// channels and the names of pinned channels go in the private library.
#include "ui.hpp"
#include "online.hpp"
#include "haixing.hpp"
#include "https.hpp"
#include "stream.hpp"
#include <algorithm>
#include <cstdio>
#include <ctime>

namespace {
using namespace ui;
enum Page { Live, Schedule, Favorites, Replay, Sources };
const string root = "sdmc:/config/HarborSports/";
constexpr size_t maxManual = 64, maxChannels = 192, maxFixtures = 256;
struct Channel {
    string name, url;
};
struct Match {
    string start, title, channel, replay;
    int replayIndex = -1;
};
struct Library {
    vector<Channel> manual;
    vector<string> pins;
};
Library library;
vector<Channel> channels, favorites, replays;
vector<Match> matches;
bool readOnly = false;
int skipped = 0;

string trim(const string& s) {
    auto start = s.find_first_not_of(" \t");
    return start == string::npos ? "" : s.substr(start, s.find_last_not_of(" \t") - start + 1);
}
bool validName(const string& s) {
    return !s.empty() && s.size() <= 160 && s.find_first_not_of(' ') != string::npos &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool validUrl(const string& s, bool allowRoom = true) {
    if (s.size() > 2048)
        return false;
    if (online::roomLink(s))
        return allowRoom;
    // Invalid or incomplete share pages must not reach the native media reader.
    if (s.rfind("https://m.xzss.tv/", 0) == 0 || s.rfind("https://m.xzss.live/", 0) == 0)
        return false;
    return https::valid(s) || (stream::valid(s) && s.size() >= 4 &&
                               (s.substr(s.size() - 4) == ".mp4" || s.substr(s.size() - 4) == ".MP4"));
}
int lookup(const vector<Channel>& list, const string& name) {
    for (size_t i = 0; i < list.size(); i++)
        if (list[i].name == name)
            return int(i);
    return -1;
}
bool validTime(const string& s) {
    int y, m, d, h, n;
    if (s.size() != 16 || std::sscanf(s.c_str(), "%4d-%2d-%2d %2d:%2d", &y, &m, &d, &h, &n) != 5 ||
        y < 1970 || m < 1 || m > 12 || d < 1 || h < 0 || h > 23 || n < 0 || n > 59)
        return false;
    int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))
        days[1]++;
    return d <= days[m - 1] && s == fmt("%04d-%02d-%02d %02d:%02d", y, m, d, h, n);
}
string beijingDate() {
    auto t = std::time(nullptr) + 8 * 3600;
    std::tm tm{};
    char date[12]{};
    if (gmtime_r(&t, &tm))
        std::strftime(date, sizeof date, "%Y-%m-%d", &tm);
    return date;
}

// Keep all imports bounded, tolerate the UTF-8 BOM and CRLF from desktop editors.
template <class F> bool lines(const string& name, F consume) {
    if (!exists(root + name))
        return true;
    string text = readFile(root + name, 768 * 1024);
    if (text.empty() || text.find('\0') != string::npos)
        return false;
    size_t begin = text.rfind("\xef\xbb\xbf", 0) == 0 ? 3 : 0;
    while (begin < text.size()) {
        size_t end = text.find('\n', begin);
        string line = text.substr(begin, end - begin);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty() && !consume(line))
            return false;
        if (end == string::npos)
            break;
        begin = end + 1;
    }
    return true;
}
void load() {
    bool header = false;
    Library data;
    if (exists(root + "library.tsv.tmp") || exists(root + "library.tsv.prev"))
        readOnly = true;
    if (!exists(root + "library.tsv"))
        return;
    bool ok = lines("library.tsv", [&](const string& line) {
        if (!header) {
            header = line == "HarborSports/1";
            return header;
        }
        if (line.rfind("P\t", 0) == 0 && data.pins.size() < maxChannels && validName(line.substr(2))) {
            data.pins.push_back(line.substr(2));
            return true;
        }
        size_t split = line.find('\t', 2);
        if (line.rfind("C\t", 0) != 0 || split == string::npos || data.manual.size() >= maxManual)
            return false;
        Channel c{line.substr(2, split - 2), line.substr(split + 1)};
        if (!validName(c.name) || !validUrl(c.url) || lookup(data.manual, c.name) >= 0)
            return false;
        data.manual.push_back(std::move(c));
        return true;
    });
    if (!ok || !header)
        readOnly = true;
    else
        library = std::move(data);
}
void importFiles() {
    channels = library.manual;
    matches.clear();
    skipped = 0;
    string name;
    if (!lines("channels.m3u", [&](const string& raw) {
            auto line = trim(raw);
            if (line.empty())
                return true;
            if (line.rfind("#EXTINF:", 0) == 0) {
                size_t split = line.rfind(',');
                name = split == string::npos ? "" : trim(line.substr(split + 1));
            } else if (line[0] != '#') {
                if (!validName(name) || !validUrl(line) || channels.size() >= maxChannels ||
                    lookup(channels, name) >= 0)
                    skipped++;
                else
                    channels.push_back({name, line});
                name.clear();
            }
            return true;
        }))
        skipped++;
    if (!lines("schedule.tsv", [](const string& line) {
            if (line[0] == '#')
                return true;
            auto a = line.find('\t'), b = line.find('\t', a + 1);
            if (a == string::npos || b == string::npos || matches.size() >= maxFixtures) {
                skipped++;
                return true;
            }
            auto c = line.find('\t', b + 1);
            Match m{trim(line.substr(0, a)), trim(line.substr(a + 1, b - a - 1)),
                    trim(line.substr(b + 1, c - b - 1)), c == string::npos ? "" : trim(line.substr(c + 1))};
            if (!validTime(m.start) || !validName(m.title) || !validName(m.channel)) {
                skipped++;
                return true;
            }
            if (!m.replay.empty() && !validUrl(m.replay, false)) {
                skipped++;
                m.replay.clear();
            }
            matches.push_back(std::move(m));
            return true;
        }))
        skipped++;
    std::stable_sort(matches.begin(), matches.end(), [](auto& l, auto& r) { return l.start < r.start; });
}
void render();
void refresh() {
    importFiles();
    render();
    select(tab, row);
    toast(fmt("频道 %d    赛程 %d    跳过 %d 项", int(channels.size()), int(matches.size()), skipped));
}
bool save(Library data) {
    string text = "HarborSports/1\n";
    for (auto& c : data.manual)
        text += "C\t" + c.name + "\t" + c.url + "\n";
    for (auto& p : data.pins)
        text += "P\t" + p + "\n";
    if (readOnly || !writeFile(root + "library.tsv", text)) {
        alert("未能保存", readOnly ? "本地记录异常，已暂停写入。请检查 library.tsv 和临时文件。"
                                   : "请检查 SD 卡剩余空间及配置目录。");
        return false;
    }
    bool updated = library.manual.size() != data.manual.size();
    library = std::move(data);
    if (updated)
        importFiles();
    render();
    select(tab, row);
    return true;
}

void input(string name = {}) {
    if (name.empty())
        name = trim(keyboard("输入频道名称，与赛程中的频道名一致", "", 40));
    if (name.empty())
        return;
    if (!validName(name) || lookup(channels, name) >= 0) {
        toast("名称为空、过长或已存在");
        return;
    }
    if (library.manual.size() >= maxManual) {
        toast("手动频道已满，请先在片源页删除一项");
        return;
    }
    auto url = trim(keyboard("海星房间分享链接或授权直链，将明文保存到 SD 卡", "https://", 500));
    if (url.empty())
        return;
    if (!validUrl(url)) {
        alert("请检查地址",
              "支持海星体育直播间的完整分享链接、HTTPS 的 .m3u8 或 MP4 直链、局域网 IPv4 的 HTTP MP4 地址。");
        return;
    }
    Library next = library;
    next.manual.push_back({name, url});
    if (save(std::move(next))) {
        select(Live, int(library.manual.size()));
        toast(online::roomLink(url) ? "已保存频道，按 A 进入房间" : "已保存频道，按 A 播放");
    }
}
void temporary() {
    auto url = trim(keyboard("临时播放 .m3u8 或 MP4 直链，不写入片源库", "https://", 500));
    if (url.empty())
        return;
    if (!validUrl(url, false)) {
        alert("请使用视频直链",
              "可输入 HTTPS 直链或局域网 HTTP MP4 地址。\n\n要临时打开海星房间，请回到直播页首项按 Y。");
        return;
    }
    online::play("临时播放", url);
}
void unpin(Library& data, const string& name) {
    data.pins.erase(std::remove(data.pins.begin(), data.pins.end(), name), data.pins.end());
}
bool pinned(const string& name) {
    return std::find(library.pins.begin(), library.pins.end(), name) != library.pins.end();
}
Action pin(const string& name) {
    bool added = pinned(name);
    return {added ? "取消收藏" : "收藏频道", [name, added] {
                Library next = library;
                if (added)
                    unpin(next, name);
                else if (next.pins.size() >= maxChannels) {
                    toast("收藏已满");
                    return;
                } else
                    next.pins.insert(next.pins.begin(), name);
                if (save(std::move(next)))
                    toast(added ? "已取消收藏" : "已收藏频道");
            }};
}
void play(Page page, int i, bool switching = false) {
    const auto& list = page == Live ? channels : page == Favorites ? favorites : replays;
    int n = int(list.size());
    if (i < 0 || i >= n)
        return;
    if (online::roomLink(list[i].url)) {
        online::openRoom(list[i].url);
        return;
    }
    if (switching)
        select(page, i + (page == Live));
    // L/R stay inside native playback. Opening a web applet requires a selection.
    auto adjacent = [&](int step) -> Fn {
        for (int j = (i + step + n) % n; j != i; j = (j + step + n) % n) {
            if (!online::roomLink(list[j].url))
                return [page, j] { play(page, j, true); };
        }
        return {};
    };
    online::play(list[i].name, list[i].url, "", adjacent(-1), adjacent(1));
}
Item card(Page page, int index, const Channel& c, const string& today) {
    int fixture = -1;
    for (size_t i = 0; i < matches.size(); i++)
        if (matches[i].channel == c.name) {
            fixture = int(i);
            if (matches[i].start >= today)
                break;
        }
    bool room = online::roomLink(c.url);
    string type = room ? "海星体育  ·  网页房间" : c.url.rfind("http://", 0) == 0 ? "局域网 MP4" : "HTTPS";
    string subtitle = fixture < 0 ? type : matches[fixture].start.substr(5) + "  " + matches[fixture].title;
    string detail =
        type + "  ·  " + c.name + "\n\n" +
        (room ? "按 A 通过系统网页进入星逐赛事直播间。网页能否播放取决于系统兼容性与赛事授权。"
              : "A 播放，X 收藏或取消收藏。\n播放中按 L / R 切换同栏视频直链，按 Y 全屏，按 B 返回。");
    return {c.name,
            subtitle,
            pinned(c.name) ? "已收藏" : "频道",
            c.name,
            detail,
            {room ? "进入房间" : "播放", [page, index] { play(page, index); }},
            pin(c.name),
            fixture < 0 ? Action{"管理片源", [] { select(Sources); }}
                        : Action{"查看赛程", [fixture] { select(Schedule, fixture + 1); }}};
}
void render() {
    for (auto& t : tabs)
        t.items.clear();
    auto& live = tabs[Live].items;
    auto& schedule = tabs[Schedule].items;
    auto& pins = tabs[Favorites].items;
    auto& replay = tabs[Replay].items;
    auto& sources = tabs[Sources].items;
    auto today = beijingDate();
    const Action add{"添加频道", [] { input(); }}, direct{"临时播放", temporary},
        refreshSD{"刷新 SD", refresh};
    live.push_back(haixing::liveItem());
    schedule.push_back(haixing::scheduleItem());
    for (size_t i = 0; i < channels.size(); i++)
        live.push_back(card(Live, int(i), channels[i], today));
    if (channels.empty())
        live.push_back(
            {"接入个人片源",
             "手动输入或读取 SD 卡",
             "添加",
             "看自己的比赛",
             "可保存海星直播间分享链接或授权视频直链。临时播放仅输入视频直链。\n在片源页查看 SD 卡导入格式。",
             add,
             direct,
             {"片源说明", [] { select(Sources); }}});

    favorites.clear();
    for (auto& name : library.pins) {
        int i = lookup(channels, name);
        if (i >= 0)
            favorites.push_back(channels[i]);
    }
    for (size_t i = 0; i < favorites.size(); i++)
        pins.push_back(card(Favorites, int(i), favorites[i], today));
    for (auto& name : library.pins)
        if (lookup(channels, name) < 0)
            pins.push_back({name,
                            "未找到同名频道",
                            "缺少片源",
                            name,
                            "请恢复频道清单，或重新输入房间链接、授权视频直链。",
                            {"补充地址", [name] { input(name); }},
                            pin(name),
                            refreshSD});
    if (pins.empty())
        pins.push_back({"收藏常看的频道",
                        "在频道上按 X 收藏",
                        "收藏",
                        "快速换台",
                        "按 X 收藏自己的频道。按 A 进入选中的网页房间或播放视频直链。播放时，L / R "
                        "只在已收藏的视频直链之间切换。",
                        {"查看直播", [] { select(Live); }},
                        add});

    replays.clear();
    for (int fixture = int(matches.size()) - 1; fixture >= 0; fixture--) {
        auto& m = matches[fixture];
        if (m.replay.empty())
            continue;
        int i = int(replays.size());
        m.replayIndex = i;
        replays.push_back({m.title, m.replay});
        replay.push_back({m.title,
                          m.start + "  ·  " + m.channel,
                          "回看",
                          m.title,
                          "开赛时间  " + m.start + "  北京时间\n频道  " + m.channel +
                              "\n\n按 A 播放赛程中提供的回看视频。按 L / R 切换回看，Y 全屏。",
                          {"看回放", [i] { play(Replay, i); }},
                          {"查看赛程", [fixture] { select(Schedule, fixture + 1); }},
                          direct});
    }
    if (replay.empty())
        replay.push_back(
            {"添加比赛回放",
             "从赛程文件读取回看地址",
             "回看",
             "重温比赛",
             "在 schedule.tsv 每场比赛的第四列填写授权回看直链，保存后刷新。也可直接输入视频地址临时播放。",
             direct,
             refreshSD,
             {"赛程格式", [] { select(Sources, 1); }}});
    for (auto& m : matches) {
        int i = lookup(channels, m.channel);
        bool room = i >= 0 && online::roomLink(channels[i].url);
        Action watch = i >= 0 ? Action{room ? "进入房间" : "看频道", [i] { play(Live, i); }}
                              : Action{"绑定频道", [name = m.channel] { input(name); }};
        int ri = m.replayIndex;
        string when = m.start.substr(0, 10) == today ? "今天 " + m.start.substr(11) : m.start.substr(5);
        string body = "北京时间  " + m.start + "\n转播频道  " + m.channel + "\n\n";
        body += i < 0  ? "没有同名频道，按 A 添加房间链接或授权直链。"
                : room ? "按 A 通过系统网页打开海星直播间。"
                       : "按 A 播放频道直链，实际播出以频道为准。";
        schedule.push_back({m.title, when + "  ·  " + m.channel,
                            ri >= 0  ? "有回放"
                            : i >= 0 ? "已关联"
                                     : "待关联",
                            m.title, body, watch,
                            ri >= 0 ? Action{"看回放", [ri] { play(Replay, ri); }} : refreshSD,
                            i >= 0 ? pin(m.channel) : Action{}});
    }
    if (matches.empty())
        schedule.push_back({"导入赛程",
                            "按开赛时间排列  ·  北京时间",
                            "日程",
                            "把比赛连到频道",
                            "在 SD 卡放好 schedule.tsv 后按 A "
                            "刷新。频道名与已添加的频道一致时，可从赛程进入海星网页房间或播放视频直链。",
                            refreshSD,
                            {"赛程格式", [] { select(Sources, 1); }},
                            add});

    sources.push_back({"频道管理", fmt("个人频道 %d 个  ·  跳过 %d 项", int(channels.size()), skipped), "M3U",
                       "添加授权片源",
                       "SD 卡 /config/HarborSports/channels.m3u\n每组第一行写 "
                       "#EXTINF:-1,频道名，第二行写海星房间分享链接或视频直链。\n支持 HTTPS 和局域网 HTTP "
                       "MP4，后者需支持 Range。\n手动添加会将地址明文保存在卡上。临时播放不写入片源库。",
                       add, direct, refreshSD});
    sources.push_back({"赛程格式",
                       fmt("赛程 %d 场  ·  回放 %d 场", int(matches.size()), int(replays.size())),
                       "TSV",
                       "导入比赛日程",
                       "SD 卡 /config/HarborSports/schedule.tsv\nUTF-8 "
                       "文本，每行一场，用制表符分隔。\n第一列  北京时间 YYYY-MM-DD HH:MM\n第二列  "
                       "比赛名称或对阵\n第三列  频道名称，须与列表一致\n第四列  回看限视频直链，可省略",
                       refreshSD,
                       {"查看赛程", [] { select(Schedule); }}});
    sources.push_back({"海星直播间",
                       "房间分享链接  ·  系统网页",
                       "网页",
                       "导入直播间",
                       "输入或导入完整的分享链接，地址以以下任一前缀开头。\nhttps://m.xzss.tv/live/\nhttps://"
                       "m.xzss.live/live/\n\n按 A 临时进入，按 X 将频道明文保存在 SD 卡上。",
                       {"输入房间", online::sportsRoom},
                       add,
                       refreshSD});
    for (size_t i = 0; i < library.manual.size(); i++) {
        auto name = library.manual[i].name;
        bool room = online::roomLink(library.manual[i].url);
        sources.push_back({name,
                           room ? "海星体育  ·  网页房间" : "视频直链",
                           "管理",
                           name,
                           "从列表删除频道时，同时移除该频道的收藏。导入文件和赛程不会被改写。",
                           {room ? "进入房间" : "播放", [i] { play(Live, int(i)); }},
                           pin(name),
                           {"删除频道", [name, i] {
                                confirm("删除频道？", name + "\n这会移除手动保存的地址及同名收藏。", "删除",
                                        [name, i] {
                                            Library next = library;
                                            next.manual.erase(next.manual.begin() + i);
                                            unpin(next, name);
                                            if (save(std::move(next)))
                                                toast("已删除频道");
                                        });
                            }}});
    }
}
} // namespace

namespace app {
void init() {
    ui::tabs = {{"直播", {}}, {"赛程", {}}, {"收藏", {}}, {"回看", {}}, {"片源", {}}};
    load();
    importFiles();
    render();
    if (readOnly)
        ui::toast("记录异常，已暂停写入");
}
void bookmarkRoom(const ui::string& name, const ui::string& url) {
    auto next = library;
    ui::string label = name;
    for (auto& c : channels)
        if (c.url == url) {
            label = c.name;
            break;
        }
    if (!validName(label) || !online::roomLink(url)) {
        ui::toast("房间资料无效");
        return;
    }
    int at = lookup(channels, label);
    if (at >= 0 && channels[at].url != url) {
        ui::toast("已有同名频道，请在片源页另存");
        return;
    }
    if (at < 0) {
        if (next.manual.size() >= maxManual || channels.size() >= maxChannels) {
            ui::toast("频道已满");
            return;
        }
        next.manual.push_back({label, url});
    }
    if (!pinned(label)) {
        if (next.pins.size() >= maxChannels) {
            ui::toast("收藏已满");
            return;
        }
        next.pins.insert(next.pins.begin(), label);
    }
    if (save(std::move(next))) {
        ui::select(Favorites, lookup(favorites, label));
        ui::toast("已收藏直播间");
    }
}
bool back() {
    return haixing::back();
}
void tick() {
    haixing::tick();
    online::tick();
}
void stop() {
    haixing::stop();
    online::stop();
}
} // namespace app
