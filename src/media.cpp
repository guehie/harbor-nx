// Harbor Media. Playback and media state are local and independent of other NROs.
#include "ui.hpp"
#include "media_play.hpp"
#include "stream.hpp"
#include <switch.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <sys/stat.h>
#include "bili.hpp"
#include "online.hpp"

namespace {
using namespace ui;
string lower(string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
string extension(const string& p) {
    auto dot = p.rfind('.');
    return dot == string::npos ? string() : lower(p.substr(dot + 1));
}
bool audioFile(const string& p) {
    const auto e = extension(p);
    return e == "mp3" || e == "wav" || e == "flac";
}
bool videoFile(const string& p) {
    const auto e = extension(p);
    return e == "mp4" || e == "m4v" || e == "mov" || e == "mkv" || e == "webm" || e == "avi" || e == "ts" ||
           e == "mpg" || e == "mpeg";
}
} // namespace

namespace {
using namespace ui;
enum Page { Library, Queue, Favorites, Recent, Network, Bili };
constexpr const char* root = "sdmc:/";
constexpr const char* file = "sdmc:/config/HarborMedia/library.tsv";
constexpr int pageSize = 80;
struct Entry {
    string path;
    bool dir;
    uint64_t size;
};
struct Record {
    string path;
    double position, total;
};
struct Location {
    string dir, query;
    int first, row;
};
vector<Location> parents;
vector<Entry> entries;
vector<string> pins, playlist;
vector<Record> history;
string folder = root, filter, scanNotice, shortcut;
int first = 0, shortcutRow = 0, mode = 0;
const char* repeatModes[] = {"顺序播放", "列表循环", "单曲循环"};
bool readOnly = false;

string nameOf(const string& path) {
    return path.substr(path.rfind('/') + 1);
}
string parentOf(const string& p) {
    return p.rfind('/') <= 5 ? root : p.substr(0, p.rfind('/'));
}
bool online(const string& p) {
    return p.rfind("http://", 0) == 0 && p.size() <= 1023 && videoFile(p) && stream::valid(p);
}
bool safePath(const string& p) {
    if (online(p))
        return true;
    return p.size() > 6 && p.size() <= 1023 && p.rfind(root, 0) == 0 && p.back() != '/' &&
           p.find(':', 5) == string::npos && p.find("/.") == string::npos && p.find("//") == string::npos &&
           p.find('\\') == string::npos &&
           std::none_of(p.begin(), p.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
string stamp(double s) {
    unsigned n = unsigned(std::clamp(s, 0.0, 8640000.0));
    return n >= 3600 ? fmt("%u:%02u:%02u", n / 3600, n / 60 % 60, n % 60) : fmt("%02u:%02u", n / 60, n % 60);
}
bool contains(const vector<string>& v, const string& p) {
    return std::find(v.begin(), v.end(), p) != v.end();
}
double resume(const string& p) {
    for (auto& r : history)
        if (r.path == p)
            return r.position;
    return 0;
}
void remember(const string& p, double pos, double total) {
    history.erase(std::remove_if(history.begin(), history.end(), [&](auto& h) { return h.path == p; }),
                  history.end());
    history.insert(history.begin(), {p, pos, total});
    if (history.size() > 64)
        history.resize(64);
}
bool save() {
    if (readOnly)
        return false;
    string data = "HarborMedia/2\nM" + std::to_string(mode) + "\n";
    for (auto& p : pins)
        data += "P" + p + "\n";
    for (auto& p : playlist)
        data += "Q" + p + "\n";
    for (auto& r : history)
        data += fmt("R%.2f\t%.2f\t", r.position, r.total) + r.path + "\n";
    return writeFile(file, data);
}
void load() {
    if (exists(string(file) + ".tmp") || exists(string(file) + ".prev"))
        readOnly = true;
    if (!exists(file)) {
        // Preserve local bookmarks from the previous version. Skip all external shortcuts.
        string old = readFile("sdmc:/config/HarborMedia/favorites.tsv", 160 * 1024);
        if (old.rfind("HarborMedia/1\n", 0) != 0)
            return;
        for (size_t i = old.find('\n') + 1; i < old.size() && pins.size() < 256;) {
            auto end = old.find('\n', i);
            if (end == string::npos)
                break;
            if (end > i + 2 && (old[i] == 'D' || old[i] == 'F') && old[i + 1] == '\t') {
                auto p = old.substr(i + 2, end - i - 2);
                if (safePath(p) && !contains(pins, p))
                    pins.push_back(p);
            }
            i = end + 1;
        }
        return;
    }
    string data = readFile(file, 768 * 1024);
    if (data.rfind("HarborMedia/2\n", 0) != 0) {
        readOnly = true;
        return;
    }
    for (size_t i = data.find('\n') + 1; i < data.size();) {
        auto end = data.find('\n', i);
        if (end == string::npos || end <= i + 1) {
            readOnly = true;
            return;
        }
        char type = data[i];
        string p = data.substr(i + 1, end - i - 1);
        i = end + 1;
        if (type == 'M' && p.size() == 1 && p[0] >= '0' && p[0] <= '2') {
            mode = p[0] - '0';
            continue;
        }
        if (type == 'P' && pins.size() < 256 && safePath(p))
            pins.push_back(p);
        else if (type == 'Q' && playlist.size() < 256 && safePath(p) && (audioFile(p) || videoFile(p)))
            playlist.push_back(p);
        else if (type == 'R' && history.size() < 64) {
            char* q = nullptr;
            double sec = strtod(p.c_str(), &q);
            if (*q != '\t') {
                readOnly = true;
                return;
            }
            double total = strtod(q + 1, &q);
            if (*q != '\t' || !safePath(q + 1) || !(sec >= 0 && total >= sec && total <= 8640000)) {
                readOnly = true;
                return;
            }
            history.push_back({q + 1, sec, total});
        } else {
            readOnly = true;
            return;
        }
    }
}
void render();
void rebuild() {
    int t = tab, r = row;
    render();
    select(t, r);
}
void saveError() {
    alert("未能保存记录", readOnly ? "本地记录异常，已暂停写入以保护原有数据。\n" + string(file)
                                   : "请检查 SD 卡剩余空间及配置目录。\n" + string(file));
}
void toggleBookmark(const string& p, bool playlistItem) {
    auto& list = playlistItem ? playlist : pins;
    auto before = list;
    bool add = !contains(list, p);
    if (add) {
        if (list.size() >= 256) {
            toast("已达 256 项上限");
            return;
        }
        if (playlistItem)
            list.push_back(p);
        else
            list.insert(list.begin(), p);
    } else
        list.erase(std::remove(list.begin(), list.end(), p), list.end());
    if (!save()) {
        list.swap(before);
        saveError();
        return;
    }
    rebuild();
    toast(playlistItem ? (add ? "已加入播放列表" : "已从列表移除") : (add ? "已收藏" : "已移除收藏"));
}
void scan() {
    entries.clear();
    scanNotice.clear();
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    FsDir dir{};
    char path[FS_MAX_PATH]{};
    if (folder.size() - 5 >= sizeof(path)) {
        scanNotice = "目录路径过长，请返回上级。";
        first = 0;
        return;
    }
    std::memcpy(path, folder.c_str() + 5, folder.size() - 5);
    if (!sd ||
        R_FAILED(fsFsOpenDirectory(sd, path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir))) {
        scanNotice = "读取失败。请按 B 返回。";
        first = 0;
        return;
    }
    const string query = lower(filter), prefix = folder == root ? folder : folder + "/";
    vector<FsDirectoryEntry> batch(32);
    while (true) {
        s64 count{};
        if (R_FAILED(fsDirRead(&dir, &count, batch.size(), batch.data()))) {
            scanNotice = "读取中断，列表可能不完整。";
            break;
        }
        if (!count)
            break;
        for (s64 i = 0; i < count; ++i) {
            auto& e = batch[i];
            if (e.name[0] == '.' || (!query.empty() && lower(e.name).find(query) == string::npos))
                continue;
            bool isFolder = e.type == FsDirEntryType_Dir;
            auto p = prefix + e.name;
            if (safePath(p) && (isFolder || audioFile(p) || videoFile(p)))
                entries.push_back({p, isFolder, e.file_size > 0 ? uint64_t(e.file_size) : 0});
        }
        if (entries.size() >= 8192) {
            scanNotice = "目录较大，可搜索缩小范围。";
            break;
        }
    }
    fsDirClose(&dir);
    std::sort(entries.begin(), entries.end(),
              [](auto& a, auto& b) { return a.dir != b.dir ? a.dir : a.path < b.path; });
    if (first >= int(entries.size()))
        first = 0;
}
void browse(const string& p) {
    if (!safePath(p) || !isDir(p)) {
        alert("目录不存在", p);
        return;
    }
    if (tab == Favorites) {
        shortcut = p;
        shortcutRow = row;
        parents.clear();
    } else
        parents.push_back({folder, filter, first, row});
    folder = p;
    first = 0;
    filter.clear();
    busy("正在读取媒体目录");
    scan();
    render();
    select(Library, entries.empty() ? 0 : 1);
}
void search() {
    if (filter.empty()) {
        filter = keyboard("搜索当前目录的媒体文件或文件夹", "", 40);
        if (filter.empty())
            return;
    } else
        filter.clear();
    first = 0;
    scan();
    render();
    select(Library);
}

struct Player {
    vector<string> tracks;
    int index = 0;
    bool active = false, movie = false, paused = false;
    double position = 0, duration = 0;
    uint64_t clock = 0, lastSave = 0;
    string title;
    const string& path() const {
        return tracks[index];
    }
} now;
void release() {
    if (now.movie)
        video::close();
    music::stop();
    now.active = false;
    now.movie = false;
    endPlayback();
}
bool checkpoint(bool completed) {
    double pos = completed ? 0 : now.position;
    if (pos < 1 || pos >= now.duration)
        pos = 0;
    remember(now.path(), pos, now.duration);
    now.lastSave = armGetSystemTick();
    return save();
}
void finish(bool completed = false) {
    if (!now.active)
        return;
    bool saved = checkpoint(completed);
    release();
    now.tracks.clear();
    rebuild();
    if (!saved)
        saveError();
}
void failed(string message) {
    auto p = now.path();
    release();
    now.tracks.clear();
    rebuild();
    alert("不能播放", message + "\n\n" + p);
}
void showControls();
void begin(int index, bool useResume) {
    now.index = index;
    now.paused = false;
    now.movie = videoFile(now.path());
    now.position = useResume ? resume(now.path()) : 0;
    now.title = fmt("%d / %d   ", index + 1, int(now.tracks.size())) + nameOf(now.path());
    busy("正在打开媒体");
    if (!safePath(now.path()) || (!online(now.path()) && (!exists(now.path()) || isDir(now.path())))) {
        failed("文件已移动或无法访问。");
        return;
    }
    if (!music::start(now.movie ? "" : now.path(), now.position)) {
        failed(music::problem());
        return;
    }
    if (now.movie) {
        string err;
        if (!video::open(now.path(), err)) {
            failed(err.empty() ? "视频格式不受支持。" : err);
            return;
        }
        now.duration = video::duration();
        if (now.position >= now.duration)
            now.position = 0;
        if (now.position > 0 && !video::seek(now.position)) {
            failed("无法恢复进度，请从头播放。");
            return;
        }
    } else {
        now.duration = music::duration();
        now.position = music::elapsed();
    }
    if (!std::isfinite(now.duration) || now.duration <= 0 || now.duration > 8640000) {
        failed("无法获取媒体时长。");
        return;
    }
    now.active = true;
    now.clock = now.lastSave = armGetSystemTick();
    showControls();
}
void play(const string& path, bool useResume) {
    now.tracks.clear();
    if (tab == Network)
        now.tracks.push_back(path);
    else if (tab == Library) {
        for (auto& e : entries)
            if (!e.dir)
                now.tracks.push_back(e.path);
    } else if (tab == Queue)
        now.tracks = playlist;
    else if (tab == Favorites) {
        for (auto& p : pins)
            if (audioFile(p) || videoFile(p))
                now.tracks.push_back(p);
    } else
        for (auto& h : history)
            now.tracks.push_back(h.path);
    if (now.tracks.empty()) {
        toast("这里没有可播放的媒体");
        return;
    }
    auto it = path.empty() ? now.tracks.begin() : std::find(now.tracks.begin(), now.tracks.end(), path);
    if (it == now.tracks.end()) {
        toast("列表已变化，请重新选择");
        return;
    }
    begin(int(it - now.tracks.begin()), useResume);
}
void advance(int delta, bool automatic) {
    if (!now.active)
        return;
    int n = int(now.tracks.size());
    int next = now.index + delta;
    if (automatic && mode == 2)
        next = now.index;
    if (automatic && mode == 0 && next >= n) {
        finish(true);
        return;
    }
    checkpoint(automatic);
    release();
    begin((next + n) % n, false);
}
void toggle() {
    if (!now.active)
        return;
    now.paused = !now.paused;
    music::pause(now.paused);
    now.clock = armGetSystemTick();
}
void positionAt(double sec) {
    if (!now.active || !std::isfinite(sec))
        return;
    sec = std::clamp(sec, 0.0, std::max(0.0, now.duration - 0.1));
    bool ok;
    if (now.movie) {
        music::flush();
        ok = video::seek(sec);
    } else
        ok = music::seek(sec);
    if (!ok) {
        failed("无法定位到此处。");
        return;
    }
    now.position = sec;
    now.clock = armGetSystemTick();
}
void showControls() {
    playback(
        now.title, now.position, now.duration, now.paused, toggle, [] { advance(-1, false); },
        [] { advance(1, false); }, [] { finish(); }, positionAt, false, false, now.movie);
}
void progress() {
    if (!now.active)
        return;
    if (!now.paused && (modalOpen() || appletGetFocusState() != AppletFocusState_InFocus))
        toggle();
    if (!music::problem().empty()) {
        failed(music::problem());
        return;
    }
    if (now.paused && now.movie && video::seeking() && !video::tick(now.position)) {
        failed("无法定位到目标画面。");
        return;
    }
    if (!now.paused) {
        uint64_t tick = armGetSystemTick();
        if (now.movie) {
            if (!video::seeking())
                now.position += double(tick - now.clock) / armGetSystemTickFreq();
            now.clock = tick;
            if (now.position >= now.duration || !video::tick(now.position)) {
                if (now.position + 0.5 < now.duration)
                    failed("视频读取中断，或编码不受支持。");
                else
                    advance(1, true);
                return;
            }
        }
        if (!music::pump()) {
            if (!music::problem().empty())
                failed(music::problem());
            else if (!now.movie && music::elapsed() + 0.5 < now.duration)
                failed("音轨不完整或解码中断。");
            else
                advance(1, true);
            return;
        }
        if (!now.movie)
            now.position = music::elapsed();
        if (tick - now.lastSave >= armGetSystemTickFreq() * 30ULL)
            checkpoint(false);
    }
    showControls();
}

Action pinAction(const string& path) {
    return {contains(pins, path) ? "移除收藏" : "收藏", [path] { toggleBookmark(path, false); }};
}
Action queueAction(const string& path) {
    return {contains(playlist, path) ? "移出列表" : "加入列表", [path] { toggleBookmark(path, true); }};
}
void refresh() {
    busy("正在刷新媒体库");
    scan();
    rebuild();
}
void changeMode() {
    int old = mode;
    mode = (mode + 1) % 3;
    if (!save()) {
        mode = old;
        saveError();
        return;
    }
    rebuild();
    toast(repeatModes[mode]);
}
void clearQueue() {
    confirm("清空播放列表？", "仅移除列表中的项目，SD 卡上的媒体文件和收藏都会保留。", "清空", [] {
        auto backup = playlist;
        playlist.clear();
        if (!save()) {
            playlist.swap(backup);
            saveError();
            return;
        }
        rebuild();
    });
}
void clearHistory() {
    confirm("清空最近播放？", "将清除本应用的播放记录和续播进度。SD 卡中的媒体文件会保留。", "清空", [] {
        auto backup = history;
        history.clear();
        if (!save()) {
            history.swap(backup);
            saveError();
            return;
        }
        rebuild();
    });
}
Item directoryCard(const string& p) {
    return {nameOf(p),
            parentOf(p),
            contains(pins, p) ? "已收藏" : "文件夹",
            "浏览文件夹",
            p + "\n\n仅显示目录和可识别的媒体文件。进入后按 B 返回。",
            {"进入", [p] { browse(p); }},
            pinAction(p),
            {}};
}
Item fileCard(const string& p, Page page, uint64_t size = 0, double total = 0) {
    bool available = true;
    if (page != Library && !online(p)) {
        struct stat st{};
        available = stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
        if (available)
            size = st.st_size;
    }
    const bool sound = audioFile(p);
    auto pos = resume(p);
    string description = online(p) ? "局域网视频" : available ? bytes(size) : "已移动或删除";
    if (total > 0)
        description += "  ·  时长 " + stamp(total);
    if (pos > 0)
        description += "  ·  续播 " + stamp(pos);
    string badge = available ? (sound ? "音乐" : "视频") : "找不到";
    if (available && contains(pins, p))
        badge = "已收藏";
    string detail = description + "\n" + p +
                    "\n\nA 暂停或继续，L / R 切换媒体。ZL / ZR 跳转 10 秒，触摸进度条定位。视频按 Y "
                    "或点画面切换全屏。B 保存进度并返回，－ 查看按键。";
    return {nameOf(p),    description,
            badge,        nameOf(p),
            detail,       {pos > 0 ? "续播" : "播放", [p] {play(p,true); }},
            pinAction(p), page == Recent ? Action{"从头播放", [p] {play(p,false); }} : queueAction(p)};
}
void render() {
    for (auto& t : tabs)
        t.items.clear();
    auto& lib = tabs[Library].items;
    int n = int(entries.size()), end = std::min(first + pageSize, n);
    int songs = 0, videos = 0;
    for (auto& e : entries)
        if (!e.dir) {
            if (audioFile(e.path))
                ++songs;
            else
                ++videos;
        }
    string title = folder == root ? "SD 卡" : nameOf(folder);
    string sub = fmt("%d 个文件夹  ·  %d 首音乐  ·  %d 个视频", n - songs - videos, songs, videos);
    string desc = folder + "\n" + sub;
    if (!filter.empty())
        desc += "\n搜索  " + filter;
    if (!scanNotice.empty())
        desc += "\n" + scanNotice;
    desc += "\n\n选择文件播放当前目录，按 X 收藏，按 Y 加入播放列表。\n支持 MP3、WAV、FLAC "
            "与常见视频容器，具体取决于音视频编码。";
    lib.push_back({title,
                   sub,
                   filter.empty() ? "目录" : "已筛选",
                   "当前目录",
                   desc,
                   {filter.empty() ? "搜索" : "清除筛选", search},
                   folder == root ? Action{"刷新", refresh} : pinAction(folder),
                   songs + videos ? Action{"全部播放", [] { play("", false); }}
                                  : (folder == root ? Action{} : Action{"刷新", refresh})});
    for (int i = first; i < end; ++i) {
        auto& e = entries[i];
        lib.push_back(e.dir ? directoryCard(e.path) : fileCard(e.path, Library, e.size));
    }
    if (n > pageSize) {
        const bool more = end < n;
        lib.push_back({more ? "下一组" : "上一组",
                       fmt("当前显示第 %d–%d 项，共 %d 项", first + 1, end, n),
                       "翻页",
                       "分组浏览",
                       "每组最多显示 80 项，也可在目录顶部搜索文件名。",
                       {more ? "下一组" : "上一组",
                        [more] {
                            first += (more ? pageSize : -pageSize);
                            render();
                            select(Library, 1);
                        }},
                       first && more ? Action{"上一组",
                                              [] {
                                                  first -= pageSize;
                                                  render();
                                                  select(Library, 1);
                                              }}
                                     : Action{},
                       {"回到顶部", [] { select(Library); }}});
    }
    auto& queue = tabs[Queue].items;
    queue.push_back({"播放列表",
                     fmt("共 %d 项，按添加顺序播放", int(playlist.size())),
                     repeatModes[mode],
                     repeatModes[mode],
                     "在媒体库对文件按 Y 加入列表。\n按 X "
                     "切换顺序、列表循环或单曲循环。所有页面共用这一播放模式。\n\n移出列表不会删除文件。",
                     playlist.empty() ? Action{"选取媒体", [] { select(Library); }}
                                      : Action{"从头播放", [] { play("", false); }},
                     {"切换模式", changeMode},
                     playlist.empty() ? Action{} : Action{"清空列表", clearQueue}});
    for (auto& p : playlist)
        queue.push_back(fileCard(p, Queue));
    auto& favorites = tabs[Favorites].items;
    for (auto& p : pins) {
        if (!online(p) && isDir(p))
            favorites.push_back(directoryCard(p));
        else if (audioFile(p) || videoFile(p))
            favorites.push_back(fileCard(p, Favorites));
        else
            favorites.push_back({nameOf(p),
                                 p,
                                 "不可用",
                                 "项目不可用",
                                 "文件已移动或当前格式不支持。\n" + p,
                                 {"查看位置", [p] { alert("原位置", p); }},
                                 pinAction(p),
                                 {}});
    }
    if (favorites.empty())
        favorites.push_back({"还没有收藏",
                             "按 X 收藏常用文件和目录",
                             "引导",
                             "将常看常听的内容放在这里",
                             "在媒体库选中文件或文件夹，按 X 或轻触「收藏」。再次操作即可移除收藏。",
                             {"浏览媒体", [] { select(Library); }},
                             {},
                             {}});
    bili::render(tabs[Bili]);
    auto& net = tabs[Network].items;
    net.push_back(
        {"局域网视频",
         "输入电脑或 NAS 的视频直链",
         "HTTP",
         "播放局域网视频",
         "使用可信局域网内支持 Range 的 HTTP 文件服务，输入视频文件的完整地址。\n\n示例   "
         "http://192.168.1.8:8080/movie.mp4\n\n仅支持内网 IPv4 地址，无登录和跳转。播放地址将写入本机记录。",
         {"输入地址", [] {
              auto url = keyboard("输入局域网视频地址", "http://", 300);
              if (url.empty())
                  return;
              if (!online(url)) {
                  alert("地址不可用",
                        "请输入内网 IPv4 和视频路径，以 .mp4 等扩展名结尾。请勿包含账号、密码或查询串。");
                  return;
              }
              play(url, true);
          }}});
    for (auto& r : history)
        if (online(r.path))
            net.push_back(fileCard(r.path, Network, 0, r.total));
    auto& recent = tabs[Recent].items;
    if (history.empty())
        recent.push_back({"还没有播放记录",
                          "播放后可在这里续播",
                          "引导",
                          "从上次结束的位置继续",
                          "每 30 秒保存一次进度，按 B 退出播放也会保存。这里只记录本应用播放过的文件。",
                          {"浏览媒体", [] { select(Library); }},
                          {},
                          {}});
    for (auto& r : history)
        recent.push_back(fileCard(r.path, Recent, 0, r.total));
    if (!history.empty())
        recent.push_back({"管理播放记录",
                          fmt("已记录 %d 项", int(history.size())),
                          "管理",
                          "清除播放记录",
                          "清空后无法继续上次进度。此操作不删除媒体文件和收藏。",
                          {"清空记录", clearHistory},
                          {},
                          {}});
}
} // namespace

namespace app {
using namespace ui;
void init() {
    tabs = {{"媒体库", {}},   {"播放列表", {}}, {"我的收藏", {}},
            {"最近播放", {}}, {"局域网", {}},   {"B 站", {}}};
    load();
    scan();
    render();
    select(Library);
    if (readOnly)
        saveError();
}
bool back() {
    if (now.active) {
        finish();
        return true;
    }
    if (tab == Bili)
        return bili::back();
    if (tab != Library)
        return false;
    if (!filter.empty()) {
        search();
        return true;
    }
    if (folder == shortcut) {
        shortcut.clear();
        select(Favorites, shortcutRow);
        return true;
    }
    if (folder == root)
        return false;
    int focus = 0;
    if (!parents.empty()) {
        auto prev = std::move(parents.back());
        parents.pop_back();
        folder = prev.dir;
        filter = prev.query;
        first = prev.first;
        focus = prev.row;
        scan();
    } else {
        const auto child = folder;
        folder = parentOf(folder);
        first = 0;
        scan();
        for (int i = 0; i < int(entries.size()); ++i)
            if (entries[i].path == child) {
                first = (i / pageSize) * pageSize;
                focus = i - first + 1;
                break;
            }
    }
    render();
    select(Library, focus);
    return true;
}
void tick() {
    bili::tick();
    if (online::active())
        online::tick();
    else
        progress();
}
void stop() {
    bili::stop();
    online::stop();
    if (now.active) {
        checkpoint(false);
        release();
    }
}
} // namespace app
