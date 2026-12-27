// Audience-facing lists linked from the two Android App Links in com.hxtech.zhibo.
// Keep room IDs only. Media URLs returned by the service are never rewritten or saved.
#include "haixing.hpp"
#include "https.hpp"
#include "online.hpp"
#include "media_json.hpp"
#include <atomic>
#include <algorithm>

namespace {
using namespace ui;
constexpr auto site = "https://m.xzss.tv";
constexpr auto hosts = R"(^https://m\.xzss\.(tv|live)/.*)";
bool numeric(const string& s) {
    return s.size() <= 18 && !s.empty() && s[0] != '0' && s.find_first_not_of("0123456789") == string::npos;
}
string roomID(const string& text) {
    for (string prefix : {"https://m.xzss.tv/live/", "https://m.xzss.live/live/"}) {
        if (text.rfind(prefix, 0) != 0)
            continue;
        auto suffix = text.substr(prefix.size());
        auto id = suffix.substr(0, suffix.find_first_of("?#/"));
        if (!numeric(id))
            return {};
        auto rest = suffix.substr(id.size());
        if (!rest.empty() && rest.front() == '/')
            rest.erase(0, 1);
        if (!rest.empty() && rest.front() != '?' && rest.front() != '#')
            return {};
        return id;
    }
    return {};
}
void webIndex(bool schedule) {
    online::web(string(site) + (schedule ? "/main/match" : "/main/live"), hosts);
}
} // namespace
namespace online {
bool roomLink(const string& url) {
    return url.size() <= 2048 && https::valid(url.substr(0, url.find('#'))) &&
           url.find_first_of("\t\r\n") == string::npos && !roomID(url).empty();
}
void openRoom(const string& url) {
    if (!roomLink(url)) {
        alert("房间地址无效", "请使用海星体育分享页的完整地址或房间号。");
        return;
    }
    web(url.substr(0, url.find("/live/") + 6) + roomID(url), hosts);
}
void sportsRoom() {
    string s = keyboard("输入海星体育房间号或分享链接", "", 500);
    if (s.empty())
        return;
    if (numeric(s))
        s = string(site) + "/live/" + s;
    openRoom(s);
}
} // namespace online
namespace haixing {
namespace {
using namespace ui;
struct Query {
    bool schedule, basket;
    int page = 1;
    string match{};
};
struct Entry {
    string title, sub, badge, id, media;
};
struct ResultPage {
    Query query{};
    vector<Entry> entries;
    string error;
    bool more = false;
} result;
struct Parent {
    int selected;
    vector<Item> items;
};
vector<Parent> parents;
int owner = -1;
Thread worker{};
std::atomic<bool> done{false};
bool running = false;
void load(void*) {
    const auto& q = result.query;
    const string url = string(site) + "/api/" +
                       (q.schedule ? "hot_match/all_hot_match?type=" + std::to_string(q.basket ? 2 : 1)
                                   : "live_streaming/getLiveList?type=" + std::to_string(q.basket ? 1 : 0)) +
                       "&page=" + std::to_string(q.page);
    media::Json j;
    if (https::get(url, j.body, result.error, 1024 * 1024, string(site) + "/")) {
        int data = j.parse() && j.value(0, "code") == "0" ? j.field(0, "data") : -1;
        int list = j.field(data, "data");
        if (list < 0 || j.tokens[list].type != JSMN_ARRAY)
            result.error = "暂时无法读取公开列表。";
        else {
            auto last = j.value(data, "last_page");
            result.more = last.size() < 5 && numeric(last) && std::atoi(last.c_str()) > q.page;
            for (int i = list + 1; i < int(j.tokens.size()) && j.tokens[i].start < j.tokens[list].end;
                 i = j.next(i)) {
                if (result.entries.size() >= 80)
                    break;
                Entry item;
                if (q.schedule) {
                    item.id = j.value(i, "sourceid");
                    auto a = j.value(i, "home_team_name"), b = j.value(i, "away_team_name");
                    if (a.empty() || b.empty())
                        continue;
                    item.title = a + "  VS  " + b;
                    item.sub = j.value(i, "match_date") + "  " + j.value(i, "match_time") + "   " +
                               j.value(i, "competition");
                    item.badge = j.value(i, "display_status");
                } else {
                    if (j.value(i, "islive") != "1" ||
                        (!q.match.empty() && j.value(i, "match_id") != q.match))
                        continue;
                    item.id = j.value(i, "uid");
                    item.title = j.value(i, "title");
                    item.sub = j.value(i, "user_nickname");
                    auto url = j.value(i, "pull");
                    auto path = url.substr(0, url.find('?'));
                    if (https::valid(url) && path.size() >= 5 &&
                        (path.compare(path.size() - 5, 5, ".m3u8") == 0 ||
                         path.compare(path.size() - 4, 4, ".mp4") == 0))
                        item.media = url;
                    item.badge = item.media.empty() ? "直播间" : "可直播";
                }
                if (numeric(item.id) && !item.title.empty() && item.title.size() < 512 &&
                    item.sub.size() < 256 && item.badge.size() < 96)
                    result.entries.push_back(std::move(item));
            }
        }
    }
    done = true;
}
void join() {
    if (!running)
        return;
    while (!done) {
        https::cancel();
        svcSleepThread(10000000);
    }
    threadWaitForExit(&worker);
    threadClose(&worker);
    running = false;
}
void request(Query q, bool descend = false) {
    if (running)
        return;
    result = {};
    result.query = q;
    done = false;
    if (R_FAILED(threadCreate(&worker, load, nullptr, nullptr, 0x20000, 0x30, -2))) {
        alert("无法打开列表", "没有足够的可用内存。");
        return;
    }
    if (R_FAILED(threadStart(&worker))) {
        threadClose(&worker);
        alert("无法打开列表", "网络线程无法启动。");
        return;
    }
    running = true;
    owner = tab;
    auto& items = tabs[owner].items;
    if (descend || parents.empty())
        parents.push_back({row, std::move(items)});
    items = {{"正在读取海星体育",
              "按 B 或轻触取消",
              "连接中",
              "正在读取公开列表",
              "只查询所选项目。切换栏目将取消请求。",
              {"取消", [] { back(); }}}};
    select(owner);
}
void show() {
    auto q = result.query;
    auto& items = tabs[owner].items;
    items.clear();
    const string sport = q.basket ? "篮球" : "足球";
    string title = sport + (q.schedule ? "热门赛程" : q.match.empty() ? "直播" : "本场直播");
    Action website{q.schedule ? "网页赛程" : "网页直播", [q] { webIndex(q.schedule); }};
    string desc =
        q.schedule
            ? "选中对阵后按 A 查找已开播的房间。比赛开始前可能没有直播。"
            : "按 A 进入直播间，X 收藏房间。\n网页直播由系统网页组件播放，受格式兼容性和赛事授权限制。";
    if (!result.error.empty())
        desc = result.error + "\n可重试或打开网页。";
    else if (result.entries.empty())
        desc = (q.match.empty() ? "本页暂时没有内容。" : "本页暂无匹配的直播间，可稍后刷新。");
    items.push_back({title,
                     fmt("第 %d 页    ·    %d 项", q.page, int(result.entries.size())),
                     "海星",
                     title,
                     desc,
                     {"刷新", [q] { request(q); }},
                     q.match.empty()
                         ? Action{q.basket ? "切足球" : "切篮球", [q] { request({q.schedule, !q.basket}); }}
                         : Action{"返回赛程", [] { back(); }},
                     website});
    for (const auto& e : result.entries) {
        if (q.schedule) {
            items.push_back({e.title,
                             e.sub,
                             e.badge,
                             e.title,
                             e.sub + "\n" + e.badge + "\n\n" + desc,
                             {"找直播", [q, id = e.id] { request({false, q.basket, 1, id}, true); }},
                             {"刷新", [q] { request(q); }},
                             website});
        } else {
            const string url = string(site) + "/live/" + e.id;
            string detail = e.title + "\n主播   " + e.sub + "\n房间   " + e.id + "\n\n";
            detail +=
                e.media.empty()
                    ? "通过系统网页打开直播间。网页显示为「星逐赛事」，能否播放取决于系统兼容性及赛事授权。"
                    : "此房间提供可尝试内置播放的公开直链。";
            auto room = [url] { online::openRoom(url); };
            auto save = [url, name = e.sub, id = e.id] {
                stop();
                app::bookmarkRoom(name + " · " + id, url);
            };
            items.push_back(
                {e.title,
                 e.sub,
                 e.badge,
                 "海星体育  /  " + sport,
                 detail,
                 e.media.empty()
                     ? Action{"进直播间", room}
                     : Action{"观看", [e] { online::play(e.title, e.media, string(site) + "/"); }},
                 {"收藏房间", save},
                 e.media.empty() ? Action{"刷新", [q] { request(q); }} : Action{"网页播放", room}});
        }
    }
    if (q.page > 1 || result.more)
        items.push_back({"赛事翻页",
                         fmt("第 %d 页", q.page),
                         "翻页",
                         title,
                         "选择相邻页。",
                         result.more ? Action{"下一页",
                                              [q]() mutable {
                                                  ++q.page;
                                                  request(q);
                                              }}
                                     : Action{"上一页",
                                              [q]() mutable {
                                                  --q.page;
                                                  request(q);
                                              }},
                         q.page > 1 && result.more ? Action{"上一页",
                                                            [q]() mutable {
                                                                --q.page;
                                                                request(q);
                                                            }}
                                                   : Action{},
                         {"返回", [] { back(); }}});
    select(owner, result.entries.empty() ? 0 : 1);
}
} // namespace
Item liveItem() {
    return {"海星体育",
            "足球  ·  篮球  ·  直播间",
            "在线",
            "选一场直播",
            "按 A 查看足球直播，X 查看篮球直播。\n已有房间号或分享链接时，按 Y 进入。\n\n选中直播间后按 X "
            "收藏，下次可以直接进房间。",
            {"足球直播", [] { request({false, false}); }},
            {"篮球直播", [] { request({false, true}); }},
            {"输入房间", online::sportsRoom}};
}
Item scheduleItem() {
    return {"海星热门赛程",
            "按比赛查找直播间",
            "在线",
            "按比赛选台",
            "按 A 查看足球赛程，X 查看篮球赛程。\n选中对阵后按 A "
            "查找该场比赛的直播间。\n\n赛程和开播状态以平台当前数据为准。",
            {"足球赛程", [] { request({true, false}); }},
            {"篮球赛程", [] { request({true, true}); }},
            {"网页赛程", [] { webIndex(true); }}};
}
bool back() {
    if (parents.empty())
        return false;
    join();
    auto parent = std::move(parents.back());
    parents.pop_back();
    tabs[owner].items = std::move(parent.items);
    if (tab == owner)
        select(owner, parent.selected);
    if (parents.empty())
        owner = -1;
    return true;
}
void stop() {
    while (back()) {
    }
}
void tick() {
    if (owner < 0)
        return;
    if (owner != tab) {
        stop();
        return;
    }
    if (!running || !done || modalOpen())
        return;
    join();
    show();
}
} // namespace haixing
