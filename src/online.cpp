// Shared controls for selected streams. The player never saves resolved CDN URLs.
#include "online.hpp"
#include "media_play.hpp"
#include <switch.h>
#include "https.hpp"
#include <atomic>
namespace online {
using namespace ui;
namespace {
struct Session {
    string title;
    Fn prev, next;
    uint64_t clock = 0;
    double pos = 0;
    bool paused = false;
} current;
// FFmpeg probes remote media on a worker. The UI takes exclusive ownership after join.
Thread opener{};
std::atomic<bool> ready{false};
bool opening = false;
string target, origin, openError;
void joinOpen() {
    while (!ready) {
        https::cancel();
        svcSleepThread(10000000);
    }
    threadWaitForExit(&opener);
    threadClose(&opener);
    opening = false;
    target.clear();
    origin.clear();
}
void fail(string error) {
    stop();
    alert("播放中断", error.empty() ? "请检查网络、节目可用性及编码格式。" : error);
}
void toggle() {
    current.paused = !current.paused;
    music::pause(current.paused);
    current.clock = armGetSystemTick();
}
void seekTo(double seconds) {
    music::flush();
    if (!video::seek(seconds)) {
        auto error = video::problem();
        fail(error.empty() ? "此片源无法跳转到指定位置。" : error);
        return;
    }
    current.pos = seconds;
    current.clock = armGetSystemTick();
}
Fn change(Fn fn) {
    if (!fn)
        return {};
    return [fn] {
        stop();
        fn();
    };
}
void controls() {
    playback(current.title, current.pos, video::duration(), current.paused, toggle, change(current.prev),
             change(current.next), stop, video::segmented() || video::duration() <= 0 ? nullptr : seekTo,
             video::live(), video::buffering(), true);
}
} // namespace
bool active() {
    return current.clock != 0;
}
void stop() {
    if (!active())
        return;
    if (opening)
        joinOpen();
    endPlayback();
    video::close();
    music::stop();
    current = {};
}
void play(string title, string url, string referer, Fn prev, Fn next) {
    stop();
    if (!appMode()) {
        alert("需要完整应用模式", "请按住 R 启动一款游戏，进入自制软件菜单后再打开应用。");
        return;
    }
    target = std::move(url);
    origin = std::move(referer);
    openError.clear();
    ready = false;
    auto begin = [](void*) {
        if (!video::open(target, openError, origin) && openError.empty())
            openError = "视频暂时无法载入。";
        ready = true;
    };
    if (R_SUCCEEDED(threadCreate(&opener, begin, nullptr, nullptr, 0x80000, 0x30, -2))) {
        if (R_SUCCEEDED(threadStart(&opener))) {
            opening = true;
            current = {std::move(title), std::move(prev), std::move(next), armGetSystemTick()};
            playback(current.title, 0, 0, false, {}, {}, {}, stop, {}, false, true, true);
            return;
        }
        threadClose(&opener);
    }
    target.clear();
    origin.clear();
    fail("无法分配视频读取线程。");
}
void tick() {
    if (!active())
        return;
    if (opening) {
        if (!ready || modalOpen() || appletGetFocusState() != AppletFocusState_InFocus)
            return;
        joinOpen();
        if (!openError.empty()) {
            fail(openError);
            return;
        }
        if (!music::start("", 0)) {
            fail(music::problem());
            return;
        }
        current.clock = armGetSystemTick();
    }
    if (!current.paused && (modalOpen() || appletGetFocusState() != AppletFocusState_InFocus))
        toggle();
    if (!music::problem().empty()) {
        fail(music::problem());
        return;
    }
    if (!current.paused || video::seeking()) {
        uint64_t now = armGetSystemTick();
        if (!current.paused && !video::seeking() && !video::buffering())
            current.pos += double(now - current.clock) / armGetSystemTickFreq();
        current.clock = now;
        if (!video::tick(current.pos)) {
            const auto error = video::problem();
            if (!error.empty())
                fail(error);
            else if (video::live() || current.pos + .65 < video::duration())
                fail("视频读取中断，请检查网络或更换片源。");
            else {
                stop();
                toast("播放结束");
            }
            return;
        }
        if (!music::pump()) {
            fail(music::problem());
            return;
        }
    }
    controls();
}
void web(const string& url, const string& whitelist) {
    if (!appMode()) {
        alert("需要完整应用模式", "请按住 R 启动一款游戏，再从自制软件菜单打开应用。");
        return;
    }
    busy("正在打开官方网页");
    WebCommonConfig cfg{};
    WebCommonReply reply{};
    Result rc = webPageCreate(&cfg, url.c_str());
    if (R_SUCCEEDED(rc))
        rc = webConfigSetWhitelist(&cfg, whitelist.c_str());
    if (R_SUCCEEDED(rc)) {
        webConfigSetFooter(&cfg, true);
        webConfigSetTouchEnabledOnContents(&cfg, true);
        webConfigSetMediaAutoPlay(&cfg, true);
        rc = webConfigShow(&cfg, &reply);
    }
    WebExitReason reason{};
    if (R_FAILED(rc) ||
        (R_SUCCEEDED(webReplyGetExitReason(&reply, &reason)) && reason == WebExitReason_ErrorDialog))
        alert("网页未能打开", "请检查网络。系统网页组件可能无法载入此页面。\n" + url);
}
} // namespace online
