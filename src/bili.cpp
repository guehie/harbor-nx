#include "bili.hpp"
#include "media_json.hpp"
#include "https.hpp"
#include "online.hpp"
#include <switch.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>

namespace bili {
namespace {
using namespace ui;
constexpr int channel = 5;
constexpr auto home = "https://www.bilibili.com/";
constexpr auto whitelist = R"(^https://([a-zA-Z0-9-]+\.)*bilibili\.com/.*)";
constexpr auto file = "sdmc:/config/HarborMedia/bili.tsv";
const string header = "HarborBili/1\n";

struct Video {
    string id, title, author, cid, part;
    int page = 0, seconds = 0;
};
vector<Video> favorites, picks, parts;
enum class Page { Home, Picks, Parts };
Page page = Page::Home, parent = Page::Home;
int parentRow = 0;
bool loaded = false, readOnly = false;

bool validID(const string& id) {
    return id.size() == 12 && id.compare(0, 3, "BV1") == 0 &&
           id.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") ==
               string::npos;
}
bool digits(const string& s, size_t limit = 20) {
    return !s.empty() && s.size() <= limit && s.find_first_not_of("0123456789") == string::npos;
}
// Treat pasted text only as a source of a video ID. Never request a pasted host.
Video parse(string s) {
    Video v;
    auto pos = s.find("BV1");
    if (pos == string::npos)
        pos = s.find("bv1");
    if (pos == string::npos || pos + 12 > s.size())
        return {};
    v.id = "BV" + s.substr(pos + 2, 10);
    if (!validID(v.id) || (pos + 12 < s.size() && string("/?#& \t\n").find(s[pos + 12]) == string::npos))
        return {};
    auto p = s.find("?p=");
    if (p == string::npos)
        p = s.find("&p=");
    if (p != string::npos) {
        auto value = s.substr(p + 3, s.find_first_of("&# \t\n", p + 3) - (p + 3));
        if (!digits(value, 5) || (v.page = atoi(value.c_str())) < 1)
            return {};
    }
    return v;
}
void official(const Video& v) {
    online::web("https://player.bilibili.com/player.html?bvid=" + v.id +
                    "&p=" + std::to_string(std::max(v.page, 1)) + "&autoplay=1",
                whitelist);
}
void search() {
    auto query = keyboard("在 B 站官网搜索视频", "", 60);
    if (query.empty())
        return;
    string url = "https://search.bilibili.com/all?keyword=";
    for (unsigned char c : query)
        url += fmt("%%%02X", unsigned(c));
    online::web(url, whitelist);
}

struct Json : media::Json {
    int seconds(int obj) const {
        auto n = value(obj, "duration");
        return digits(n, 8) ? atoi(n.c_str()) : 0;
    }
    int request(const string& path, string& error) {
        if (!https::get("https://api.bilibili.com/x/" + path, body, error, 1024 * 1024, home))
            return -1;
        if (!parse()) {
            error = "B 站返回的数据过大或格式异常。";
            return -1;
        }
        auto code = value(0, "code");
        if (code != "0" || field(0, "data") < 0) {
            error = "当前无法读取 B 站公开数据。";
            if (code.size() <= 10 && !code.empty())
                error += "  " + code;
            return -1;
        }
        return field(0, "data");
    }
};

enum class Task { Picks, Info, Stream };
struct Request {
    Task task{};
    Video video;
    vector<Video> list;
    string url, error;
} request;
Thread worker{};
std::atomic<bool> done{false};
bool active = false;
int savedRow = 0;

void fetch() {
    auto& v = request.video;
    Json json;
    bool curated = request.task == Task::Picks;
    string path = curated ? "web-interface/popular/precious" : "web-interface/view?bvid=" + v.id;
    if (request.task == Task::Stream)
        path =
            "player/playurl?bvid=" + v.id + "&cid=" + v.cid + "&qn=32&fnval=1&fnver=0&fourk=0&platform=html5";
    int data = json.request(path, request.error);
    if (data < 0)
        return;
    if (request.task == Task::Stream) {
        int durl = json.field(data, "durl");
        if (durl >= 0 && durl + 1 < int(json.tokens.size()) && json.tokens[durl].type == JSMN_ARRAY &&
            json.tokens[durl].size == 1 && json.value(data, "format") == "mp4" &&
            json.value(data, "is_preview") != "1" && json.value(data, "is_preview") != "true") {
            auto url = json.value(durl + 1, "url");
            if (https::valid(url)) {
                request.url = std::move(url);
                return;
            }
        }
        request.error = "该视频没有可直接播放的公开 MP4。";
        return;
    }
    if (!curated) {
        int rights = json.field(data, "rights");
        if (json.value(data, "bvid") != v.id || json.value(data, "is_upower_exclusive") == "true" ||
            json.value(data, "is_upower_preview") == "true" || json.value(rights, "pay") == "1" ||
            json.value(rights, "ugc_pay") == "1" || json.value(rights, "arc_pay") == "1") {
            request.error = "请在 B 站官方页面查看此视频。";
            return;
        }
        v.title = json.value(data, "title");
        v.author = json.value(json.field(data, "owner"), "name");
    }
    int list = json.field(data, curated ? "list" : "pages");
    if (list < 0 || json.tokens[list].type != JSMN_ARRAY || json.tokens[list].size > 1000) {
        request.error = "当前列表过大或不可用。";
        return;
    }
    for (int i = list + 1; i < int(json.tokens.size()) && json.tokens[i].start < json.tokens[list].end;
         i = json.next(i)) {
        Video item = v;
        if (curated) {
            item.id = json.value(i, "bvid");
            item.title = json.value(i, "title");
            item.author = json.value(json.field(i, "owner"), "name");
        } else {
            auto p = json.value(i, "page");
            item.cid = json.value(i, "cid");
            if (!digits(item.cid) || !digits(p, 5) || p == "0")
                continue;
            item.page = atoi(p.c_str());
            item.part = json.value(i, "part");
        }
        item.seconds = json.seconds(i);
        if (validID(item.id) && !item.title.empty() && item.title.size() <= 1024)
            request.list.push_back(std::move(item));
    }
    if (request.list.empty())
        request.error = "没有读取到可用视频。";
}
void refresh(int focus) {
    render(tabs[channel]);
    if (tab == channel)
        select(channel, focus);
}
void start(Task task, const Video& v = {}) {
    if (active || online::active())
        return;
    request = {task, v, {}, {}, {}};
    savedRow = row;
    done = false;
    if (R_SUCCEEDED(threadCreate(
            &worker,
            [](void*) {
                fetch();
                done = true;
            },
            nullptr, nullptr, 0x20000, 0x30, -2))) {
        if (R_SUCCEEDED(threadStart(&worker))) {
            active = true;
            refresh(0);
            return;
        }
        threadClose(&worker);
    }
    alert("无法连接 B 站", "系统资源不足，请尝试以完整应用模式打开。");
}
void input() {
    auto s = keyboard("输入完整 BV 号或包含 BV 号的视频链接", "", 400);
    if (s.empty())
        return;
    auto v = parse(s);
    if (v.id.empty()) {
        alert("没有识别出 BV 号", "请输入 12 位 BV 号，保留大小写。短链接请先在手机上展开。");
        return;
    }
    start(Task::Info, v);
}
void play(int index) {
    select(channel, index);
    const auto& v = parts[index];
    if (!appMode()) {
        alert("需要完整应用模式", "请按住 R 打开一款游戏，从自制菜单重新启动影音中心。");
        return;
    }
    start(Task::Stream, v);
}

void load() {
    loaded = true;
    readOnly = exists(string(file) + ".tmp") || exists(string(file) + ".prev");
    if (!exists(file))
        return;
    auto contents = readFile(file, 160 * 1024);
    if (contents.compare(0, header.size(), header) != 0) {
        readOnly = true;
        return;
    }
    for (size_t i = header.size(); i < contents.size();) {
        auto end = contents.find('\n', i);
        Video v;
        v.id = contents.substr(i, 12);
        if (end == string::npos || end <= i + 13 || end > i + 1037 || !validID(v.id) ||
            contents[i + 12] != '\t' || favorites.size() >= 128) {
            readOnly = true;
            return;
        }
        v.title = contents.substr(i + 13, end - i - 13);
        favorites.push_back(std::move(v));
        i = end + 1;
    }
}
auto findFavorite(const string& id) {
    return std::find_if(favorites.begin(), favorites.end(), [&](const Video& v) { return v.id == id; });
}
void toggle(const Video& v) {
    if (readOnly) {
        alert("B 站收藏只读", "请检查收藏文件及临时备份。\n" + string(file));
        return;
    }
    auto before = favorites;
    auto it = findFavorite(v.id);
    bool add = it == favorites.end();
    if (add) {
        if (favorites.size() >= 128) {
            toast("最多收藏 128 个视频");
            return;
        }
        Video item;
        item.id = v.id;
        item.title = v.title;
        favorites.insert(favorites.begin(), std::move(item));
    } else
        favorites.erase(it);
    string data = header;
    for (auto& entry : favorites)
        data += entry.id + "\t" + entry.title + "\n";
    if (!writeFile(file, data)) {
        favorites.swap(before);
        alert("无法保存 B 站收藏", "请检查 SD 卡剩余空间。");
        return;
    }
    refresh(row);
    toast(add ? "已收藏到 B 站首页" : "已取消本机收藏");
}
} // namespace

void render(ui::Tab& target) {
    if (!loaded)
        load();
    auto& items = target.items;
    items.clear();
    if (active) {
        string action = request.task == Task::Picks  ? "正在读取入站必刷"
                        : request.task == Task::Info ? "正在读取视频信息"
                                                     : "正在连接播放源";
        items.push_back({action,
                         "按 B 或轻触取消",
                         "连接中",
                         action,
                         "仅访问 B 站公开内容。切换栏目会停止本次请求。",
                         {"取消", [] { back(); }}});
        return;
    }
    if (page == Page::Home) {
        items.push_back({"哔哩哔哩",
                         "输入 BV 号或完整视频链接",
                         "B 站",
                         "选择想看的视频",
                         "A 输入 BV 号或带分 P 的网址。\nX 浏览「入站必刷」，Y "
                         "在官网搜索。\n\n内置播放器支持公开 MP4。\n本机收藏  " +
                             std::to_string(favorites.size()) + " 项",
                         {"输入 BV", input},
                         {"入站必刷",
                          [] {
                              if (picks.empty())
                                  start(Task::Picks);
                              else {
                                  page = Page::Picks;
                                  refresh(0);
                              }
                          }},
                         {"网页搜索", search}});
    }
    const auto& list = page == Page::Home ? favorites : page == Page::Picks ? picks : parts;
    const bool detail = page == Page::Parts;
    for (int i = 0; i < int(list.size()); ++i) {
        auto& v = list[i];
        bool pinned = findFavorite(v.id) != favorites.end();
        string title = detail && list.size() > 1 ? fmt("P%d   ", v.page) + v.part : v.title;
        string sub = v.author.empty() ? v.id : v.author;
        if (v.seconds > 0)
            sub += fmt("    %d:%02d", v.seconds / 60, v.seconds % 60);
        string badge = pinned ? "已收藏" : detail ? fmt("%d/%d", i + 1, int(list.size())) : "精选";
        string text = v.title + "\n" + v.id;
        if (detail && list.size() > 1)
            text += "\n" + title + "\n播放时按 L / R 切换分 P。";
        text += "\n\nX 收藏整部视频或取消收藏。\nY 尝试使用 B 站官方网页播放。";
        items.push_back(
            {title,
             sub,
             badge,
             detail                ? "视频播放"
             : page == Page::Picks ? "入站必刷"
                                   : "本机收藏",
             text,
             detail ? Action{"播放", [i] { play(i); }} : Action{"播放 / 选集", [v] { start(Task::Info, v); }},
             {pinned ? "取消收藏" : "收藏", [v] { toggle(v); }},
             {"网页播放", [v] { official(v); }}});
    }
}

void stop() {
    if (!active)
        return;
    if (!done)
        https::cancel();
    threadWaitForExit(&worker);
    threadClose(&worker);
    active = false;
}
bool back() {
    if (active) {
        stop();
        refresh(savedRow);
        return true;
    }
    if (page == Page::Parts) {
        page = parent;
        refresh(parentRow);
        return true;
    }
    if (page == Page::Picks) {
        page = Page::Home;
        refresh(0);
        return true;
    }
    return false;
}
void tick() {
    if (!active)
        return;
    if (tab != channel) {
        stop();
        refresh(savedRow);
        return;
    }
    if (!done || modalOpen() || appletGetFocusState() != AppletFocusState_InFocus)
        return;
    stop();
    auto& v = request.video;
    if (!request.error.empty()) {
        refresh(savedRow);
        if (v.id.empty())
            alert("暂时无法打开入站必刷", request.error + "\n仍可直接输入 BV 号或在网页搜索。");
        else
            confirm("内置播放暂不可用", request.error + "\n要尝试 B 站官方网页播放器吗？", "网页播放",
                    [v] { official(v); });
        return;
    }
    if (request.task == Task::Picks) {
        picks = std::move(request.list);
        page = Page::Picks;
        refresh(0);
    } else if (request.task == Task::Info) {
        parent = page;
        parentRow = savedRow;
        page = Page::Parts;
        parts = std::move(request.list);
        auto it =
            std::find_if(parts.begin(), parts.end(), [&](const Video& item) { return item.page == v.page; });
        int index = it == parts.end() ? 0 : int(it - parts.begin());
        refresh(index);
        if (v.page && it == parts.end()) {
            toast("找不到该分 P，请重新选择");
            return;
        }
        if (parts.size() == 1 || v.page)
            play(index);
    } else {
        int i = savedRow;
        refresh(i);
        string title = parts.size() == 1 ? v.title : fmt("P%d  ", v.page) + v.part;
        Fn prev, next;
        if (i > 0)
            prev = [i] { play(i - 1); };
        if (i + 1 < int(parts.size()))
            next = [i] { play(i + 1); };
        online::play(title, std::move(request.url), home, prev, next);
    }
}
} // namespace bili
