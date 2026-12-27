// Harbor's shared 1280 x 720 software renderer. Only Horizon system fonts are parsed.
#include "ui.hpp"
#include "media_play.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <cstring>
#include <cstdio>
#include <ctime>
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#ifndef HARBOR_PREVIEW
#include <switch.h>
#endif
using std::clamp;
using std::max;
using std::min;
namespace app {
__attribute__((weak)) bool back() {
    return false;
}
} // namespace app
namespace ui {
vector<Tab> tabs;
int tab = 0, row = 0;
static int top = 0, scroll = 0, maxScroll = 0, dialogLimit = 0;
static vector<int> memory;
static constexpr int visible = 6;
static const char* names[] = {"软件管家", "游戏管家", "性能助手", "影音中心", "看球"};
static const char* english[] = {"SOFTWARE", "GAMES", "PERFORMANCE", "MEDIA", "MATCHDAY"};
using Color = uint32_t;
static constexpr Color accents[] = {0x50f4cb, 0xc39aff, 0xffcb57, 0x6bd9ff, 0x9af760};
constexpr Color bg = 0x0b1022, pane = 0x19213b, border = 0x384569, white = 0xf6f9ff, dim = 0xb0bfdb,
                ink = 0x0e1731;
static Color accent = accents[MODULE];
static uint32_t* pixels;
static int stride;
static stbtt_fontinfo fonts[3];
static int fontCount = 0;
#ifndef HARBOR_PREVIEW
static Framebuffer fb;
static void beginFrame() {
    u32 pitch = 0;
    pixels = (uint32_t*)framebufferBegin(&fb, &pitch);
    stride = pitch / 4;
}
static void endFrame() {
    framebufferEnd(&fb);
}
#else
static void beginFrame() {}
static void endFrame() {}
#endif
struct Dialog {
    string title, body, yes;
    Fn accept;
    bool active = false, positive = false;
    int offset = 0;
    bool guide = false;
    int inset = 0;
};
static Dialog dlg;
static string note;
static int noteLife;
static Color pack(Color v) {
    return 0xff000000 | (v >> 16) | (v & 0xff00) | ((v & 255) << 16);
}
static void box(int x, int y, int w, int h, Color color, int radius = 0) {
    int left = clamp(x, 0, 1280), right = clamp(x + w, 0, 1280);
    if (right <= left || h <= 0)
        return;
    radius = min(radius, min(w, h) / 2);
    Color c = pack(color);
    for (int j = max(0, y); j < min(720, y + h); j++) {
        int d = radius - min(j - y, y + h - 1 - j),
            s = d <= 0 ? 0 : radius - int(sqrtf(float(radius * radius - d * d)) + .5f);
        if (left + s < right - s)
            std::fill(pixels + j * stride + left + s, pixels + j * stride + right - s, c);
    }
}
static void line(int x, int y, int z, int t, int r, Color c) {
    int n = max(1, max(abs(z - x), abs(t - y)));
    for (int i = 0; i <= n; i++)
        box(x + (z - x) * i / n - r, y + (t - y) * i / n - r, 2 * r + 1, 2 * r + 1, c, r);
}
static void mark(int x, int y) {
    box(x, y, 52, 52, accent, 14);
    if (MODULE == 0)
        for (int i = 0; i < 4; i++)
            box(x + 11 + 17 * (i % 2), y + 11 + 17 * (i / 2), 13, 13, ink, i == 3 ? 6 : 3);
    if (MODULE == 1) {
        box(x + 7, y + 14, 38, 25, ink, 9);
        box(x + 12, y + 25, 11, 3, accent);
        box(x + 16, y + 21, 3, 11, accent);
        box(x + 29, y + 27, 5, 5, accent, 2);
        box(x + 35, y + 21, 5, 5, accent, 2);
    }
    if (MODULE == 2) {
        int a[] = {7, 18, 24, 30, 36, 45}, b[] = {28, 28, 13, 38, 24, 24};
        for (int i = 1; i < 6; i++)
            line(x + a[i - 1], y + b[i - 1], x + a[i], y + b[i], 2, ink);
    }
    if (MODULE == 4) {
        box(x + 9, y + 14, 36, 26, ink, 4);
        box(x + 12, y + 17, 30, 20, accent, 2);
        box(x + 26, y + 17, 2, 20, ink);
        box(x + 20, y + 20, 14, 14, ink, 7);
        box(x + 22, y + 22, 10, 10, accent, 5);
    }
    if (MODULE == 3)
        for (int i = 0; i < 23; i++)
            box(x + 18 + i, y + 13 + i * 12 / 22, 1, 27 - i * 24 / 22, ink);
}
struct Glyph {
    int advance = 0, x = 0, y = 0, w = 0, h = 0;
    vector<unsigned char> pixels;
};
static std::unordered_map<uint64_t, Glyph> cache;
static int decode(const string& s, size_t& i) {
    unsigned c = (uint8_t)s[i++];
    if (c < 128)
        return c;
    int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc2 ? 1 : 0;
    if (!n || c > 244 || i + n > s.size())
        return 0xfffd;
    c &= (1 << (6 - n)) - 1;
    for (int j = 0; j < n; j++) {
        unsigned t = (uint8_t)s[i];
        if ((t & 192) != 128)
            return 0xfffd;
        c = c * 64 + (t & 63);
        ++i;
    }
    return c > 0x10ffff ? 0xfffd : c;
}
static const Glyph& glyph(int c, int size) {
    uint64_t id = (uint64_t(size) << 32) | c;
    auto it = cache.find(id);
    if (it != cache.end())
        return it->second;
    if (cache.size() > 6000)
        cache.clear();
    auto& g = cache[id];
    int index = 0;
    stbtt_fontinfo* font = fonts;
    for (int k = 0; k < fontCount; k++) {
        font = &fonts[k];
        index = stbtt_FindGlyphIndex(font, c);
        if (index)
            break;
    }
    int ax = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(font, index, &ax, &lsb);
    float scale = stbtt_ScaleForMappingEmToPixels(font, size);
    g.advance = max(1, (int)lroundf(scale * ax));
    auto p = stbtt_GetGlyphBitmap(font, scale, scale, index, &g.w, &g.h, &g.x, &g.y);
    if (p) {
        g.pixels.assign(p, p + g.w * g.h);
        stbtt_FreeBitmap(p, nullptr);
    }
    return g;
}
static void paint(const Glyph& g, int x, int base, Color col) {
    if (g.pixels.empty())
        return;
    x += g.x;
    base += g.y;
    Color fg = pack(col);
    for (int i = max(0, -base); i < min(g.h, 720 - base); i++) {
        for (int j = max(0, -x); j < min(g.w, 1280 - x); j++) {
            int a = g.pixels[i * g.w + j];
            if (!a)
                continue;
            Color& dst = pixels[(base + i) * stride + x + j];
            if (a >= 254)
                dst = fg;
            else {
                constexpr Color rb = 0xff00ff, gg = 0x00ff00;
                dst = 0xff000000 | ((((fg & rb) * a + (dst & rb) * (256 - a)) >> 8) & rb) |
                      ((((fg & gg) * a + (dst & gg) * (256 - a)) >> 8) & gg);
            }
        }
    }
}
static int measure(const string& s, int size) {
    int w = 0;
    for (size_t i = 0; i < s.size();) {
        int c = decode(s, i);
        if (c == '\n' || w > 1600)
            break;
        w += glyph(c, size).advance;
    }
    return w;
}
static void label(int x, int y, int width, const string& s, int size, Color col, bool center = false,
                  bool bold = false) {
    int w = measure(s, size);
    if (center)
        x += max(0, (width - w) / 2);
    int limit = x + width, base = y + size * 84 / 100;
    for (size_t i = 0; i < s.size();) {
        int c = decode(s, i);
        if (c == '\n')
            break;
        const auto& g = glyph(c, size);
        if (x + g.advance > limit - (w > width ? size : 0)) {
            paint(glyph(0x2026, size), x, base, col);
            break;
        }
        paint(g, x, base, col);
        if (bold)
            paint(g, x + 1, base, col);
        x += g.advance;
    }
}
static vector<string> lines(const string& s, int width, int size) {
    vector<string> result;
    size_t start = 0;
    int w = 0;
    for (size_t i = 0; i < s.size();) {
        size_t before = i;
        int c = decode(s, i);
        if (c == '\r')
            continue;
        int cw = c == '\n' ? 0 : glyph(c, size).advance;
        if (c == '\n' || w + cw > width) {
            result.push_back(s.substr(start, before - start));
            start = c == '\n' ? i : before;
            w = 0;
        }
        w += cw;
        if (result.size() > 300) {
            result.push_back("内容过长，已截断");
            return result;
        }
    }
    if (start < s.size())
        result.push_back(s.substr(start));
    return result;
}
static int paragraph(int x, int y, int w, int count, int step, int sz, int& offset, const string& s) {
    auto v = lines(s, w - 18, sz);
    int limit = max(0, int(v.size()) - count);
    offset = clamp(offset, 0, limit);
    for (int i = 0; i < count && i + offset < int(v.size()); i++)
        label(x, y + i * step, w - 8, v[i + offset], sz, white);
    if (limit) {
        int h = count * step - 8, b = max(18, h * count / int(v.size()));
        box(x + w - 6, y, 5, h, border, 2);
        box(x + w - 6, y + offset * (h - b) / limit, 5, b, accent, 2);
    }
    return limit;
}
#include "console.hpp"
void toast(const string& s) {
    note = s;
    noteLife = 130;
}
bool modalOpen() {
    return dlg.active;
}
static void fitDialog() {
    int rows = clamp(int(lines(dlg.body, 771 - 18, 22).size()), 1, 9);
    dlg.inset = (9 - rows) * 17;
    noteLife = 0;
}
void alert(string title, string body) {
    dlg = {std::move(title), std::move(body), "知道了", {}, true, true, 0};
    fitDialog();
}
void confirm(string title, string body, string yes, Fn accept) {
    dlg = {std::move(title), std::move(body), std::move(yes), std::move(accept), true, false, 0};
    fitDialog();
}
static void dismiss(bool yes) {
    Fn fn = yes ? dlg.accept : Fn{};
    dlg = {};
    if (fn)
        fn();
}
#if MODULE >= 3
#include "player_ui.hpp"
#else
static bool playing() {
    return false;
}
#endif
static void help() {
    alert({}, {});
    dlg.guide = true;
}
void busy(string msg) {
    beginFrame();
    background();
    mark(614, 274);
    label(70, 362, 1140, msg, 28, white, true);
    endFrame();
}
static int count() {
    return tabs.empty() ? 0 : (int)tabs[tab].items.size();
}
static void focus() {
    if (tabs.empty())
        return;
    memory.resize(tabs.size());
    tab = clamp(tab, 0, int(tabs.size()) - 1);
    row = clamp(row, 0, max(0, count() - 1));
    memory[tab] = row;
    top = clamp(top, max(0, row - visible + 1), min(row, max(0, count() - visible)));
}
void select(int t, int r) {
    tab = t;
    row = r;
    scroll = 0;
    top = 0;
    focus();
}
static void nextTab(int delta) {
    if (tabs.size() < 2)
        return;
    int t = (tab + delta + int(tabs.size())) % int(tabs.size());
    select(t, memory[t]);
}
static void back() {
    if (dlg.active) {
        dismiss(false);
        return;
    }
    if (app::back())
        return;
    if (tab != 0)
        select(0, memory[0]);
    else
        confirm("退出" + string(names[MODULE]) + "？", "返回自制软件菜单。", "退出", [] { quit = true; });
}
static void stepRow(int delta) {
    if (!count())
        return;
    row = clamp(row + delta, 0, count() - 1);
    scroll = 0;
    focus();
}
static void trigger(int which) {
    if (!count())
        return;
    const auto& it = tabs[tab].items[row];
    auto fn = which == 0 ? it.a.run : which == 1 ? it.x.run : it.y.run;
    if (fn)
        fn();
    else if (which == 0)
        alert(it.heading.empty() ? it.title : it.heading, it.detail);
}
constexpr int listX = 34, listY = 162, listW = 563, rowH = 79, panelX = 625, panelY = 164;
constexpr int tabY = 85, tabH = 58, controlY = 550;
static int tabW() {
    return 1080 / max(1, (int)tabs.size());
}
struct Rect {
    int x, y, w, h;
    bool contains(int a, int b) const {
        return a >= x && a < x + w && b >= y && b < y + h;
    }
};
static constexpr Rect guideKey{940, 13, 151, 57}, exitKey{1102, 13, 143, 57}, pageUp{155, 650, 152, 58},
    pageDown{317, 650, 152, 58}, backKey{1083, 650, 162, 58};
static void control(Rect r, const string& k, const string& title, bool active = false) {
    button(r.x, r.y, r.w, r.h, k, title, active);
}
static void titleBar() {
    mark(36, 15);
    label(106, 21, 168, names[MODULE], 37, white, false, true);
    for (int i = 0; i < 3; ++i)
        stripe(278 + i * 10, 28, 5, 25, mix(accent, ink, i * 59));
    label(327, 20, 260, "H A R B O R", 17, accent, false, true);
    label(327, 43, 260, english[MODULE], 15, dim);
    bool full = appMode();
    Color modeColor = full ? dim : 0xffce66;
    symbol(Icon::Console, 774, 40, modeColor, ink);
    label(801, 30, 136, full ? "完整应用模式" : "小程序模式", 20, modeColor);
    control(guideKey, "-", "按键");
    control(exitKey, "+", "退出");
    box(34, tabY, 1212, tabH, 0x202b47, 18);
    if (tabs.size() > 1) {
        key(47, tabY + 11, "L", white, ink);
        key(1190, tabY + 11, "R", white, ink);
    }
    for (int i = 0; i < (int)tabs.size(); i++) {
        int x = 100 + i * tabW(), w = tabW();
        bool active = i == tab;
        Color surf = active ? accent : 0x202b47, fg = active ? ink : 0xc1cce2;
        if (active) {
            box(x + 1, tabY, w - 2, tabH, mix(ink, accent, 155), 15);
            box(x + 1, tabY - 1, w - 2, tabH - 3, mix(white, accent, 108), 15);
            box(x + 1, tabY + 1, w - 2, tabH - 5, surf, 14);
        } else if (i && i - 1 != tab)
            box(x, tabY + 14, 2, 30, border);
        int offset = max(10, (w - 39 - measure(tabs[i].title, 24)) / 2);
        symbol(tabIcon(i), x + offset + 13, tabY + 28, fg, surf);
        label(x + offset + 39, tabY + 16, w - offset - 43, tabs[i].title, 24, fg, false, active);
    }
}
static int selectionOffset() {
#ifndef HARBOR_PREVIEW
    static int oldTab = -1, oldRow = -1;
    static u64 start = 0;
    u64 now = armGetSystemTick();
    if (oldTab != tab || oldRow != row) {
        oldTab = tab;
        oldRow = row;
        start = now;
    }
    float t = min(1.f, 8.f * float(now - start) / armGetSystemTickFreq());
    return int(9 * (1 - t) * (1 - t));
#else
    return 0;
#endif
}
static void drawList() {
    int shift = selectionOffset();
    for (int i = top; i < min(count(), top + visible); i++) {
        const auto& it = tabs[tab].items[i];
        int y = listY + (i - top) * rowH;
        bool on = i == row;
        Color base = on ? white : 0x19233d;
        int x = listX + (on ? 6 - shift : 0);
        if (on) {
            box(x - 5, y - 2, listW + 10, 78, mix(bg, accent, 80), 17);
            box(x - 3, y, listW + 6, 74, accent, 16);
            box(x, y + 3, listW, 68, ink, 14);
        }
        box(x + 2, y + 5, listW - 4, 64, base, 12);
        Icon icon = rowIcon(it, i);
        Color tint = on ? accent : mix(base, accent, 35);
        box(x + 13, y + 12, 50, 50, tint, 12);
        symbol(icon, x + 38, y + 37, on ? ink : accent, tint);
        int edge = x + listW - (on ? 43 : 16);
        int tag = it.badge.empty() ? 0 : min(139, measure(it.badge, 18) + 19);
        int tw = edge - (x + 78) - tag - (tag ? 10 : 0);
        label(x + 78, y + 10, tw, it.title, 25, on ? ink : white, false, on);
        label(x + 78, y + 41, edge - x - 78, it.subtitle, 19, on ? 0x3c4b66 : dim);
        if (tag) {
            box(edge - tag, y + 12, tag, 27, on ? ink : 0x2b3857, 8);
            label(edge - tag + 4, y + 16, tag - 8, it.badge, 18, on ? white : 0xd3deef, true);
        }
        if (on) {
            int tip = x + listW - 17;
            line(tip - 9, y + 28, tip, y + 37, 2, ink);
            line(tip, y + 37, tip - 9, y + 46, 2, ink);
        }
    }
    if (count() > visible) {
        constexpr int track = 455;
        int thumb = max(21, track * visible / count());
        box(611, 170, 4, track, border, 2);
        box(610, 170 + (track - thumb) * top / (count() - visible), 6, thumb, accent, 3);
    }
    if (!count()) {
        symbol(tabIcon(tab), 314, 364, accent, bg);
        label(listX, 396, listW, "暂无项目", 24, dim, true);
    }
}
#ifndef HARBOR_PREVIEW
extern "C" const unsigned char harborBanner[];
#else
static unsigned char harborBanner[620 * 132 * 4];
#endif
static void banner(const string& title, const string& category) {
    for (int j = 0; j < 132; j++) {
        int margin = j >= 20 ? 0 : 20 - int(sqrtf(float(j * (40 - j))) + .5f);
        memcpy(pixels + (panelY + j) * stride + panelX + margin, harborBanner + (620 * j + margin) * 4,
               (620 - 2 * margin) * 4);
    }
    stripe(panelX + 23, panelY + 22, 6, 17, accent);
    stripe(panelX + 33, panelY + 22, 6, 17, accent);
    label(panelX + 52, panelY + 20, 297, category, 19, accent, false, true);
    int sz = 33;
    if (measure(title, sz) > 347)
        sz = 28;
    if (measure(title, sz) <= 347)
        label(panelX + 23, panelY + 57, 350, title, sz, white, false, true);
    else {
        auto parts = lines(title, 342, sz);
        if (!parts.empty())
            label(panelX + 23, panelY + 48, 351, parts[0], sz, white, false, true);
        if (parts.size() > 1)
            label(panelX + 23, panelY + 82, 351, parts[1] + (parts.size() > 2 ? "…" : ""), sz, white, false,
                  true);
    }
}
static const Action& actionFor(const Item& it, int which) {
    return which == 0 ? it.a : which == 1 ? it.x : it.y;
}
// Lay out the physical A button on the right, keeping optional actions next to it.
static Rect actionRect(const Item& it, int which) {
    int n = 1 + bool(it.x.run) + bool(it.y.run);
    int col = which == 2 ? 1 + bool(it.x.run) : which;
    int width = n == 1 ? 257 : n == 2 ? 256 : 186;
    return {panelX + 600 - width - col * (width + 11), controlY, width, 62};
}
#if MODULE == 2
static void graph(const vector<float>& g) {
    auto bounds = std::minmax_element(g.begin(), g.end());
    float lo = *bounds.first, hi = *bounds.second;
    constexpr int x = 731, y = 438, w = 471, h = 78;
    box(648, 423, 571, 108, bg, 13);
    for (int i = 0; i <= 2; i++)
        box(x, y + i * h / 2, w, 1, border);
    label(652, y - 8, 73, fmt("%.1f", hi), 17, dim, true);
    label(652, y + h - 10, 73, fmt("%.1f", lo), 17, dim, true);
    auto gx = [&](int i) { return g.size() == 1 ? x + w : x + w * i / (int(g.size()) - 1); };
    auto gy = [&](int i) { return y + (hi == lo ? h / 2 : h - int(h * (g[i] - lo) / (hi - lo))); };
    for (int i = 1; i < int(g.size()); i++) {
        int x0 = gx(i - 1), x1 = gx(i), y0 = gy(i - 1), y1 = gy(i);
        for (int xx = x0; xx < x1; ++xx) {
            int yy = y0 + (xx - x0) * (y1 - y0) / (x1 - x0);
            box(xx, yy, 1, y + h - yy, mix(bg, accent, 38));
        }
    }
    for (int i = 1; i < int(g.size()); i++)
        line(gx(i - 1), gy(i - 1), gx(i), gy(i), 1, accent);
    disc(x + w, gy(int(g.size() - 1)), 6, accent);
    disc(x + w, gy(int(g.size() - 1)), 3, white);
}
#endif
static void detailPanel() {
    maxScroll = 0;
    box(panelX, panelY, 620, 469, 0x060915, 20);
    box(panelX, panelY, 620, 465, pane, 20);
    if (!count()) {
        banner(tabs[tab].title, names[MODULE]);
        label(647, 375, 573, "请切换栏目查看其他内容", 22, dim, true);
        return;
    }
    const auto& it = tabs[tab].items[row];
    const auto& title = it.heading.empty() ? it.title : it.heading;
    const auto& category = !it.title.empty() && title.rfind(it.title, 0) != 0 ? it.title
                           : it.title == title && !it.badge.empty()           ? it.badge
                                                                              : tabs[tab].title;
    banner(title, category);
    int step = it.graph.empty() ? 31 : 27;
    maxScroll = paragraph(649, 312, 575, it.graph.empty() ? 7 : 4, step, 22, scroll, it.detail);
#if MODULE == 2
    if (!it.graph.empty())
        graph(it.graph);
#endif
    box(panelX + 21, 537, 578, 1, border);
    for (int j = 0; j < 3; j++) {
        const auto& a = actionFor(it, j);
        if (a.run || !j)
            control(actionRect(it, j), j == 0 ? "A" : j == 1 ? "X" : "Y", a.run ? a.label : "查看详情", !j);
    }
}
static void footer() {
    box(0, 641, 1280, 79, 0x10172c);
    box(35, 641, 1210, 1, border);
    label(34, 668, 109, fmt("%d / %d", count() ? row + 1 : 0, count()), 23, accent, true, true);
    control(pageUp, "ZL", "上一页");
    control(pageDown, "ZR", "下一页");
    symbol(Icon::LeftStick, 536, 679, white, bg);
    label(563, 668, 210, "方向键 / 左摇杆选择", 20, dim);
    symbol(Icon::RightStick, 832, 679, maxScroll ? accent : white, bg);
    label(858, 668, 183, "右摇杆滚动详情", 20, maxScroll ? accent : dim);
    control(backKey, "B", "返回");
}
static constexpr Rect guideDone{898, 552, 226, 61};
static Rect dialogNo() {
    return {551, 539 - dlg.inset, 212, 60};
}
static Rect dialogYes() {
    return {783, 539 - dlg.inset, 242, 60};
}
static void showGuide() {
    dialogLimit = 0;
    box(105, 72, 1070, 588, 0x030712, 30);
    box(105, 65, 1070, 587, border, 30);
    box(107, 67, 1066, 583, pane, 28);
    symbol(Icon::Pad, 168, 121, accent, pane);
    label(203, 104, 356, "手柄与触屏操作", 32, white, false, true);
    if (count()) {
        const string context = tabs[tab].title + "    /    " + tabs[tab].items[row].title;
        label(max(531, 1125 - measure(context, 21)), 109, 594, context, 21, accent);
    }
    box(151, 164, 977, 1, border);
    // The two halves keep the same physical button positions as the handheld.
    for (int side : {-1, 1}) {
        int x = 640 + side * 72;
        Color tint = side < 0 ? 0x47d0ff : 0xff747d;
        box(x - 50, 194, 100, 42, ink, 23);
        box(x - 49, 196, 98, 40, border, 23);
        box(x - 53, 206, 106, 265, 0x090d1e, 49);
        box(x - 53, 202, 106, 260, mix(tint, ink, 98), 48);
        box(x - 53, 202, 106, 254, mix(tint, white, 118), 48);
        box(x - 53, 206, 106, 250, tint, 48);
        int inner = x - side * 26;
        box(inner - 8, 229, 17, 4, ink, 2);
        if (side > 0)
            box(inner - 2, 223, 4, 16, ink, 2);
        int stick = side < 0 ? 281 : 373;
        disc(x, stick + 3, 31, mix(tint, ink, 110));
        disc(x, stick, 30, ink);
        disc(x, stick - 2, 25, 0x42506d);
        disc(x, stick - 1, 22, 0x1a253f);
        disc(x, stick - 2, 18, 0x2c3953);
        int buttons = side < 0 ? 367 : 284;
        int dx[] = {25, 0, 0, -25}, dy[] = {0, 25, -25, 0};
        for (int i = 0; i < 4; i++) {
            int a = x + dx[i], b = buttons + dy[i];
            disc(a, b + 2, 14, ink);
            disc(a, b - 1, 13, 0x2a3652);
            if (side > 0)
                label(a - 13, b - 10, 26, string(1, "ABXY"[i]), 17, white, true, true);
            else
                for (int j = -4; j <= 4; j++) {
                    if (dx[i])
                        box(a + dx[i] * j / 25, b - 5 + (j + 4) / 2, 1, 9 - (j + 4), dim);
                    else
                        box(a - 4 + (j + 4) / 2, b - 1 + dy[i] * j / 25, 9 - (j + 4), 1, dim);
                }
        }
        if (side == 1) {
            disc(inner, 419, 11, ink);
            disc(inner, 419, 8, dim);
            disc(inner, 419, 6, ink);
        } else {
            box(inner - 8, 410, 17, 17, ink, 3);
            disc(inner, 418, 5, 0x485976);
        }
    }
    for (int i = 0; i < 5; i++) {
        int y = 192 + 57 * i;
        if (i) {
            box(154, y - 9, 308, 1, border);
            box(819, y - 9, 308, 1, border);
        }
        if (i < 2) {
            key(157, y, i ? "ZL" : "L", white, ink);
            key(215, y, i ? "ZR" : "R", white, ink);
        } else if (i < 4)
            symbol(i == 2 ? Icon::LeftStick : Icon::RightStick, 208, y + 17, white, pane);
        else
            key(191, y, "-", white, ink);
        const char* hints[] = {"切换栏目", "每页六项", "移动选择", "滚动详情", "查看操作"};
        label(289, y + 6, 174, hints[i], 22, white);
        bool main = i == 0;
        string text;
        if (i < 3 && count()) {
            const auto& a = actionFor(tabs[tab].items[row], i);
            text = a.run ? a.label : main ? "查看详情" : "";
        } else if (i == 3)
            text = "返回上级";
        else if (i == 4)
            text = "退出应用";
        key(826, y, string(1, "AXYB+"[i]), text.empty() ? border : main ? accent : white, ink);
        label(885, y + 6, 239, text.empty() ? "当前未使用" : text, 22,
              text.empty() ? dim
              : main       ? accent
                           : white,
              false, main);
    }
    box(151, 492, 977, 1, border);
    label(155, 514, 949, "方向键或左摇杆上下选择，左右切换栏目。确认框默认取消，左右选择后按 A。", 20, dim);
    label(155, 556, 725, "轻点列表选中，再点操作键执行。上下滑动浏览，左右滑动换栏目。", 21, white);
    label(155, 593, 720, "按 A 或 B 关闭本页。", 18, dim);
    control(guideDone, "A", "知道了", true);
}
static void showDialog() {
    for (int y = 0; y < 720; y++)
        for (int x = 0; x < 1280; x++) {
            auto& p = pixels[y * stride + x];
            p = 0xff000000 | ((p >> 2) & 0x3f3f3f);
        }
    if (dlg.guide) {
        showGuide();
        return;
    }
    int d = dlg.inset;
    box(212, 96 + d, 856, 540 - 2 * d, 0x030712, 22);
    box(212, 90 + d, 856, 540 - 2 * d, border, 22);
    box(214, 92 + d, 852, 536 - 2 * d, pane, 20);
    for (int i = 0; i < 3; i++)
        stripe(252 + i * 12, 126 + d, 7, 28, mix(accent, pane, 50 * i));
    label(308, 124 + d, 725, dlg.title, 30, white, false, true);
    box(253, 174 + d, 772, 1, border);
    dialogLimit = paragraph(255, 192 + d, 771, 9, 34, 22, dlg.offset, dlg.body);
    if (dialogLimit)
        label(253, 505, 708, "右摇杆或上下滑动查看更多", 18, dim);
    if (dlg.accept) {
        label(254, 556 - d, 260, "左右选择  ·  B 取消", 21, dim);
        control(dialogNo(), dlg.positive ? "B" : "A", "取消", !dlg.positive);
    }
    control(dialogYes(), dlg.positive ? "A" : "", dlg.yes, dlg.positive);
}
static void draw() {
    beginFrame();
#if MODULE >= 3
    if (playing())
        drawPlayer();
    else
#endif
    {
        background();
        titleBar();
        drawList();
        detailPanel();
        footer();
    }
    if (noteLife > 0 && !dlg.active) {
        // Keep every touch target visible while a notification is on screen.
        box(97, 10, 839, 65, bg, 16);
        box(102, 17, 822, 56, white, 12);
        label(117, 33, 792, note, 22, ink, true);
        --noteLife;
    }
    if (dlg.active) {
        paintingDialog = true;
        showDialog();
        paintingDialog = false;
    }
    endFrame();
}
static bool hit(int x, int y, int left, int topY, int w, int h) {
    return x >= left && x < left + w && y >= topY && y < topY + h;
}
static void touch(int x, int y) {
    if (dlg.active) {
        if ((dlg.guide ? guideDone : dialogYes()).contains(x, y))
            dismiss(true);
        else if (dlg.accept && dialogNo().contains(x, y))
            dismiss(false);
        return;
    }
#if MODULE >= 3
    if (playing()) {
        touchPlayer(x, y);
        return;
    }
#endif
    if (guideKey.contains(x, y))
        help();
    else if (exitKey.contains(x, y))
        confirm("退出" + string(names[MODULE]) + "？", "返回自制软件菜单。", "退出", [] { quit = true; });
    else if (y >= tabY && y < tabY + tabH && x >= 34 && x < 1246) {
        if (tabs.size() < 2)
            return;
        if (x < 100)
            nextTab(-1);
        else if (x >= 1180)
            nextTab(1);
        else if ((x - 100) / tabW() < int(tabs.size())) {
            int i = (x - 100) / tabW();
            select(i, memory[i]);
        }
    } else if (hit(x, y, listX - 3, listY, listW + 13, rowH * visible)) {
        int i = top + (y - listY) / rowH;
        if (i < count()) {
            row = i;
            scroll = 0;
            focus();
        }
    } else if (pageUp.contains(x, y))
        stepRow(-visible);
    else if (pageDown.contains(x, y))
        stepRow(visible);
    else if (backKey.contains(x, y))
        back();
    else if (count() && y >= controlY) {
        const auto& it = tabs[tab].items[row];
        for (int j = 0; j < 3; j++)
            if ((!j || actionFor(it, j).run) && actionRect(it, j).contains(x, y)) {
                trigger(j);
                return;
            }
    }
}
static void detailStep(int n) {
    if (dlg.active)
        dlg.offset = clamp(dlg.offset + n, 0, dialogLimit);
    else
        scroll = clamp(scroll + n, 0, maxScroll);
}
#ifndef HARBOR_PREVIEW
static void inputs(PadState& pad) {
    padUpdate(&pad);
    u64 k = padGetButtonsDown(&pad), held = padGetButtons(&pad);
    constexpr u64 up = HidNpadButton_Up | HidNpadButton_StickLUp,
                  down = HidNpadButton_Down | HidNpadButton_StickLDown;
    constexpr u64 left = HidNpadButton_Left | HidNpadButton_StickLLeft,
                  right = HidNpadButton_Right | HidNpadButton_StickLRight;
    constexpr u64 scrollUp = HidNpadButton_StickRUp, scrollDown = HidNpadButton_StickRDown;
    static u64 prev = 0, again = 0;
    u64 now = armGetSystemTick(),
        move = held & (up | down | scrollUp | scrollDown | HidNpadButton_ZL | HidNpadButton_ZR);
    if (move != prev) {
        again = now + armGetSystemTickFreq() / 3;
        prev = move;
    } else if (move && now >= again) {
        k |= move;
        again = now + armGetSystemTickFreq() / 10;
    }
    HidTouchScreenState ts{};
    hidGetTouchScreenStates(&ts, 1);
    static bool touching = false, cancel = false, dragged = false;
    static int x = 0, y = 0, lastx = 0, lasty = 0, lastStep = 0;
    static bool startModal = false, startPlayer = false;
    pressedX = pressedY = -1;
    if (k || ts.count > 1 || (touching && (startModal != dlg.active || startPlayer != playing())))
        cancel = true;
    if (ts.count == 1) {
        int xx = ts.touches[0].x, yy = ts.touches[0].y;
        if (!touching) {
            x = xx;
            y = yy;
            lastStep = 0;
            touching = true;
            cancel = bool(k);
            dragged = false;
            startModal = dlg.active;
            startPlayer = playing();
        }
        lastx = xx;
        lasty = yy;
        if (abs(xx - x) >= 20 || abs(yy - y) >= 20)
            dragged = true;
        if (!cancel && !dragged) {
            pressedX = x;
            pressedY = y;
        }
        if (!cancel && (!playing() || dlg.active) && y >= listY && y < listY + visible * rowH &&
            abs(yy - y) > abs(xx - x) && abs(yy - y) >= 25) {
            bool details = dlg.active || x >= panelX;
            int delta = (y - yy) / (details ? 31 : 55);
            if (delta != lastStep) {
                if (details)
                    detailStep(delta - lastStep);
                else
                    stepRow(delta - lastStep);
                lastStep = delta;
            }
        }
    } else if (ts.count == 0 && touching) {
        touching = false;
        if (!cancel) {
#if MODULE >= 3
            if (playing() && !dlg.active) {
                if (!player.fullscreen && y >= 573 && y <= 632)
                    touchPlayer(lastx, y);
                else if (!dragged)
                    touchPlayer(x, y);
            } else
#endif
                if (!dlg.active && lastStep == 0 && abs(lastx - x) > 90 && abs(lasty - y) < 65)
                nextTab(lastx < x ? 1 : -1);
            else if (!dragged)
                touch(x, y);
        }
    }
    if (!k)
        return;
    if (dlg.active) {
        if (k & HidNpadButton_B || (dlg.guide && (k & HidNpadButton_Minus)))
            dismiss(false);
        else if (k & HidNpadButton_A)
            dismiss(dlg.positive);
        else if (k & (up | scrollUp))
            detailStep(-1);
        else if (k & (down | scrollDown))
            detailStep(1);
        else if (dlg.accept && k & (left | right))
            dlg.positive = bool(k & right);
        return;
    }
#if MODULE >= 3
    if (playing()) {
        if (k & HidNpadButton_B)
            playKey(6);
        else if (k & HidNpadButton_A)
            playKey(2);
        else if (k & HidNpadButton_L)
            playKey(0);
        else if (k & HidNpadButton_R)
            playKey(4);
        else if (k & (left | HidNpadButton_ZL))
            playKey(1);
        else if (k & (right | HidNpadButton_ZR))
            playKey(3);
        else if (k & HidNpadButton_Y)
            playKey(5);
        else if (k & HidNpadButton_Minus)
            playerHelp();
        else if (k & HidNpadButton_Plus)
            confirm("退出" + string(names[MODULE]) + "？", "将停止当前播放。", "退出", [] { quit = true; });
        return;
    }
#endif
    if (k & HidNpadButton_B)
        back();
    else if (k & HidNpadButton_Plus)
        confirm("退出" + string(names[MODULE]) + "？", "返回自制软件菜单。", "退出", [] { quit = true; });
    else if (k & HidNpadButton_Minus)
        help();
    else if (k & (HidNpadButton_L | left))
        nextTab(-1);
    else if (k & (HidNpadButton_R | right))
        nextTab(1);
    else if (k & HidNpadButton_ZL)
        stepRow(-visible);
    else if (k & HidNpadButton_ZR)
        stepRow(visible);
    else if (k & up)
        stepRow(-1);
    else if (k & down)
        stepRow(1);
    else if (k & scrollUp)
        detailStep(-1);
    else if (k & scrollDown)
        detailStep(1);
    else if (k & HidNpadButton_A)
        trigger(0);
    else if (k & HidNpadButton_X)
        trigger(1);
    else if (k & HidNpadButton_Y)
        trigger(2);
}
static int run() {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad{};
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    if (R_FAILED(plInitialize(PlServiceType_User)))
        return 1;
    for (auto id : {PlSharedFontType_ChineseSimplified, PlSharedFontType_Standard,
                    PlSharedFontType_ExtChineseSimplified}) {
        PlFontData data{};
        if (R_SUCCEEDED(plGetSharedFontByType(&data, id)) && data.address) {
            auto* buf = (unsigned char*)data.address;
            int off = stbtt_GetFontOffsetForIndex(buf, 0);
            if (off >= 0 && stbtt_InitFont(&fonts[fontCount], buf, off))
                ++fontCount;
        }
    }
    if (!fontCount ||
        R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), 1280, 720, PIXEL_FORMAT_RGBA_8888, 2))) {
        plExit();
        return 1;
    }
    if (R_FAILED(framebufferMakeLinear(&fb))) {
        framebufferClose(&fb);
        plExit();
        return 1;
    }
    busy("正在打开" + string(names[MODULE]));
    app::init();
    focus();
    padUpdate(&pad);
    while (!quit && appletMainLoop()) {
        inputs(pad);
        if (quit)
            break;
        focus();
        app::tick();
        focus();
        draw();
    }
    app::stop();
    framebufferClose(&fb);
    plExit();
    return 0;
}
#endif
} // namespace ui
#ifndef HARBOR_PREVIEW
int main(int, char**) {
    return ui::run();
}
#endif
