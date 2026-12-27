// Included in ui.cpp inside the UI namespace. Frame storage belongs to the decoder.
struct Player {
    string title;
    double pos = 0, duration = 0;
    bool paused = false, fullscreen = false, live = false, buffering = false, movie = false;
    Fn toggle, prev, next, stop;
    std::function<void(double)> seek;
    const uint32_t* frame = nullptr;
    int width = 0, height = 0, pitch = 0;
};
static Player player;
static bool playing() {
    return bool(player.stop);
}
void playback(string title, double pos, double duration, bool paused, Fn toggle, Fn prev, Fn next, Fn stop,
              std::function<void(double)> seek, bool live, bool buffering, bool video) {
    player.live = live;
    player.buffering = buffering;
    player.movie = video;
    player.title = std::move(title);
    player.pos = pos;
    player.duration = duration;
    player.paused = paused;
    player.toggle = std::move(toggle);
    player.prev = std::move(prev);
    player.next = std::move(next);
    player.stop = std::move(stop);
    player.seek = std::move(seek);
}
void videoFrame(const uint32_t* data, int w, int h, int pitch) {
    player.frame = data;
    player.width = w;
    player.height = h;
    player.pitch = pitch;
    if (!data)
        player.fullscreen = false;
}
void endPlayback() {
    player = Player{};
}
static void seekTo(double at) {
    auto fn = player.seek;
    if (fn && player.duration > 0)
        fn(clamp(at, 0.0, max(0., player.duration - .1)));
    else
        toast(player.live ? "直播不支持跳转" : "此片源不支持跳转");
}
static void playKey(int key) {
    if (!player.toggle && key != 6)
        return;
    Fn fn;
    switch (key) {
    case 0:
        fn = player.prev;
        break;
    case 1:
        seekTo(player.pos - 10);
        return;
    case 2:
        fn = player.toggle;
        break;
    case 3:
        seekTo(player.pos + 10);
        return;
    case 4:
        fn = player.next;
        break;
    case 5:
        if (player.frame)
            player.fullscreen = !player.fullscreen;
        return;
    case 6:
        fn = player.stop;
        break;
    }
    if (fn)
        fn();
}
static string clockText(double seconds) {
    int t = int(clamp(seconds, 0., 1.e9));
    return t >= 3600 ? fmt("%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60) : fmt("%02d:%02d", t / 60, t % 60);
}

// Light on the grooves is stationary. Only the printed label rotates.
static void vinyl(int cx, int cy, double seconds) {
    constexpr int r = 156, n = 2 * r + 1;
    static const auto disc = [] {
        vector<Color> bitmap(n * n);
        for (int y = -r; y <= r; ++y)
            for (int x = -r; x <= r; ++x) {
                float d = std::sqrt(float(x * x + y * y));
                float u = (.86f * x + .51f * y) / max(1.f, d);
                float lobe = max(0.f, 1.f - u * u);
                lobe *= lobe;
                lobe *= lobe;
                lobe *= lobe;
                int rings = d < 62 ? 1 : (int(d) % 4 == 0 ? 16 : 4);
                if (int(d) % 30 == 0)
                    rings = 0;
                int v = rings + int(56 * lobe + 10 * u * u);
                bitmap[(y + r) * n + x + r] = pack(0x080d21 + Color(v) * 0x010101 + Color(v / 2));
            }
        return bitmap;
    }();
    for (int y = -r; y <= r; ++y) {
        int w = int(std::sqrt(float(r * r - y * y)));
        memcpy(pixels + (cy + y) * stride + cx - w, disc.data() + (r + y) * n + r - w,
               (2 * w + 1) * sizeof(Color));
    }
    const float a = float(std::fmod(seconds, 1.8) * 3.4906585); // 33 1/3 RPM
    const float c = std::cos(a), s = std::sin(a);
    for (int y = -53; y <= 53; ++y) {
        int w = int(std::sqrt(float(53 * 53 - y * y)));
        for (int x = -w; x <= w; ++x) {
            float u = x * c + y * s, v = y * c - x * s;
            Color color = v < -17 ? 0xffdb93 : v < -11 ? 0xff946d : v < 8 ? 0xff766e : 0xf25474;
            if ((u - 15) * (u - 15) + (v + 21) * (v + 21) < 225)
                color = 0xfff4d6;
            if (v > min(std::abs(u + 23) - 12.f, std::abs(u - 15) * .7f + 1.f))
                color = 0x68357f;
            if (v > min(std::abs(u + 9) * .6f + 17.f, std::abs(u - 26) * .7f + 8.f))
                color = 0x302961;
            pixels[(cy + y) * stride + cx + x] = pack(color);
        }
    }
    box(cx - 10, cy - 10, 21, 21, 0x161b38, 10);
    box(cx - 6, cy - 6, 13, 13, 0xabbbda, 6);
    box(cx - 5, cy - 6, 10, 8, 0xe9faff, 4);
}
static void drawStereo(const Player& p) {
    constexpr Color deep = 0x080d20, metal = 0x6681b0, light = 0xd2edff;
    auto circle = [](int x, int y, int r, Color color) { box(x - r, y - r, 2 * r + 1, 2 * r + 1, color, r); };
    auto screw = [&](int x, int y) {
        circle(x, y, 5, 0x1d3355);
        circle(x, y - 1, 4, metal);
        line(x - 2, y + 1, x + 2, y - 3, 0, deep);
    };
    // Two bands of a pixel-art skyline frame the turntable.
    for (int y = 0; y < 509; y++) {
        unsigned t = unsigned(min(y, 380) * 64 / 380);
        box(0, y, 1280, 1, 0x0b1022 + t * 0x0101 + (t / 3) * 0x10000);
    }
    for (int i = 0; i < 90; i++) {
        int x = 12 + (i * 593) % 1256, y = 85 + (i * 37) % 195;
        if (i % 6 == 0) {
            box(x - 5, y, 11, 2, accent);
            box(x, y - 5, 2, 11, accent);
        } else
            box(x, y, 2 + i % 2, 2 + i % 2, metal);
    }
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 40; i++) {
            int x = 32 * i + k * 12, y = 287 + k * 66 + (i * 73 + i * i * 7) % 97;
            box(x, y, 30, 475 - y, k ? 0x131c3c : 0x263160);
            for (int j = 0; j < 5; j++)
                box(x + 7, y + 10 + j * 17, 4, 6, j == i % 5 ? 0xfcaa88 : 0x475a96);
        }
    box(0, 461, 1280, 48, 0x141d38);
    box(0, 461, 1280, 2, 0x526799);
    mark(37, 20);
    label(107, 30, 420, "影音中心   /   本地音乐", 27, white, false, true);
    if (p.paused) {
        box(1089, 35, 6, 22, accent, 2);
        box(1100, 35, 6, 22, accent, 2);
    } else
        for (int i = 0; i < 17; i++)
            box(1090 + i, 35 + i * 11 / 16, 1, 23 - i * 22 / 16, accent);
    label(1120, 34, 126, p.paused ? "已暂停" : "正在播放", 23, accent, false, true);

    for (int x : {190, 1090}) {
        box(x - 103, 143, 206, 334, deep, 23);
        box(x - 103, 137, 206, 331, metal, 23);
        box(x - 103, 140, 206, 330, 0x31446e, 23);
        box(x - 95, 148, 190, 313, deep, 18);
        box(x - 92, 151, 184, 307, 0x1b284b, 16);
        for (int dx : {-80, 80})
            for (int y : {163, 445})
                screw(x + dx, y);
        for (int r : {41, 82}) {
            int y = r == 41 ? 211 : 350;
            circle(x, y + 3, r + 2, 0x3e5382);
            circle(x, y, r + 2, deep);
            circle(x, y, r - 4, metal);
            circle(x, y, r - 7, 0x243563);
            circle(x, y, r - 13, deep);
            circle(x, y, r - 16, 0x207cbc);
            circle(x, y, r - 19, accent);
            circle(x, y + 3, r - 21, 0x4775ec);
            circle(x, y + 6, r - 26, 0x4c48bc);
            circle(x, y, r / 3, deep);
            circle(x, y - 2, r / 3 - 3, 0x344370);
            circle(x, y + 2, r / 3 - 5, 0x202d58);
        }
    }
    // Stepped casing, rubber feet and a recessed platter.
    for (int x : {359, 824})
        box(x, 458, 97, 25, deep, 10);
    box(330, 105, 620, 369, 0x15375f, 30);
    box(330, 93, 620, 369, 0x3298c0, 30);
    box(330, 89, 620, 364, light, 30);
    box(330, 94, 620, 359, accent, 30);
    box(339, 103, 602, 342, 0x2391c1, 25);
    box(339, 106, 602, 341, 0x4dbeed, 24);
    for (int x : {358, 922})
        for (int y : {125, 426})
            screw(x, y);
    circle(535, 276, 172, 0x2685b2);
    circle(535, 269, 172, deep);
    circle(535, 269, 168, metal);
    circle(535, 269, 165, light);
    circle(535, 269, 162, deep);
    vinyl(535, 269, p.pos);

    box(720, 122, 184, 297, 0xa5eaff, 22);
    box(720, 118, 184, 297, 0x215b92, 22);
    box(725, 123, 174, 286, 0x18375e, 19);
    for (int i = 0; i < 12; i++)
        box(750 + 11 * i, 350, 6, 35, deep, 3);
    circle(811, 204, 56, deep);
    circle(811, 201, 51, metal);
    circle(811, 201, 47, 0x283f6e);
    circle(811, 201, 35, deep);
    // A radial pickup advances from the outer groove towards the label.
    double fraction = p.duration > 0 ? clamp(p.pos / p.duration, 0., 1.) : 0.;
    int x = 650 - int(61 * fraction), y = 349 - int(33 * fraction);
    for (int i = 0; i < 3; i++) {
        Color tone = i == 0 ? deep : i == 1 ? 0x889fca : light;
        int off = i == 0 ? 6 : i == 1 ? 0 : -3, r = i == 0 ? 11 : i == 1 ? 8 : 4;
        line(811, 201 + off, x + 48, y - 13 + off, r, tone);
        line(x + 48, y - 13 + off, x, y + off, r, tone);
    }
    circle(811, 201, 28, metal);
    circle(811, 199, 24, light);
    circle(811, 199, 15, 0x223967);
    circle(811, 197, 12, metal);
    circle(811, 196, 7, deep);
    line(x - 9, y + 9, x + 20, y, 15, deep);
    line(x - 9, y, x + 20, y - 9, 14, 0xef5677);
    line(x - 10, y - 6, x + 19, y - 15, 5, 0xffaf95);
    circle(860, 307, 10, deep);
    circle(860, 306, 6, p.paused ? 0xffad86 : 0x69f6cb);
}
static int keyOrder(int* order) {
    int n = 0;
    if (player.prev)
        order[n++] = 0;
    if (player.seek)
        order[n++] = 1;
    order[n++] = 2;
    if (player.seek)
        order[n++] = 3;
    if (player.next)
        order[n++] = 4;
    order[n++] = 5;
    order[n++] = 6;
    return n;
}
static void drawPlayer() {
    auto& p = player;
    if (!p.toggle) {
        background();
        mark(614, 213);
        label(80, 295, 1120, "正在连接片源", 30, white, true, true);
        label(80, 344, 1120, p.title, 23, dim, true);
        button(530, 415, 220, 64, "B", "取消连接", true);
        return;
    }
    if (p.frame) {
        box(0, 0, 1280, 720, 0);
        int h = p.fullscreen ? 720 : 509;
        double scale = min(1280. / p.width, double(h) / p.height);
        int w = max(1, int(scale * p.width)), height = max(1, int(scale * p.height));
        int columns[1280];
        for (int i = 0; i < w; i++)
            columns[i] = i * p.width / w;
        for (int y = 0; y < height; y++) {
            auto src = p.frame + (y * p.height / height) * p.pitch;
            auto dst = pixels + ((h - height) / 2 + y) * stride + (1280 - w) / 2;
            if (w == p.width)
                memcpy(dst, src, w * 4);
            else
                for (int x = 0; x < w; x++)
                    dst[x] = src[columns[x]];
        }
        if (p.fullscreen) {
            if (p.paused)
                button(40, 38, 154, 54, "A", "继续", true);
            else if (p.buffering) {
                box(40, 38, 154, 54, pane, 12);
                label(40, 51, 154, "缓冲中", 24, accent, true);
            }
            return;
        }
    } else if (p.movie) {
        box(0, 0, 1280, 509, 0);
        label(40, 231, 1200, "正在准备画面", 27, accent, true);
    } else
        drawStereo(p);
    box(0, 509, 1280, 211, bg);
    box(0, 509, 1280, 2, border);
    auto split = p.title.find("   ");
    int start = 44;
    if (split != string::npos && split < 20) {
        string track = p.title.substr(0, split);
        int width = measure(track, 21) + 40;
        box(44, 528, width, 42, pane, 12);
        label(44, 538, width, track, 21, accent, true, true);
        start += width + 19;
    } else
        split = string::npos;
    label(start, 533, 899 - start, split == string::npos ? p.title : p.title.substr(split + 3), 30, white,
          false, true);
    string time = clockText(p.pos);
    if (p.duration > 0)
        time += "  /  " + clockText(p.duration);
    if (p.buffering)
        time = "缓冲中    " + time;
    else if (p.live)
        time = (p.paused ? "已暂停    " : "直播    ") + time;
    label(1236 - measure(time, 25), 536, 340, time, 25, accent, false, true);
    if (p.seek) {
        int w = p.duration > 0 ? int(clamp(p.pos / p.duration, 0., 1.) * 1192) : 0;
        box(44, 598, 1192, 12, border, 6);
        box(44, 598, w, 12, accent, 6);
        box(30 + w, 590, 28, 28, white, 14);
        box(37 + w, 597, 14, 14, 0x2282c3, 7);
    } else {
        disc(53, 602, 7, p.live ? 0xff6374 : accent);
        label(77, 590, 640, p.live ? "直播  ·  暂停后从缓冲处继续" : "顺序播放  ·  此片源不支持跳转", 21,
              dim);
        box(500, 602, 730, 2, border);
    }
    const char* keys[] = {"L", "ZL", "A", "ZR", "R", "Y", "B"};
    const char* actions[] = {"上一项", "退 10 秒", p.paused ? "继续" : "暂停", "进 10 秒", "下一项",
                             "全屏",   "停止"};
    int order[7], n = keyOrder(order), w = 1218 / n;
    for (int j = 0; j < n; j++) {
        int i = order[j], x = 35 + w * j;
        if (i == 5 && !p.movie)
            button(x, 641, w - 10, 60, "-", "按键");
        else
            button(x, 641, w - 10, 60, keys[i], actions[i], i == 2);
    }
}
static void playerHelp() {
    if (!player.toggle) {
        alert("连接中", "B 取消连接，＋ 退出应用。");
        return;
    }
    string help = "A 播放或暂停，B 停止并返回。\n";
    if (player.prev)
        help += "L 上一项。";
    if (player.next)
        help += "R 下一项。";
    if (player.prev || player.next)
        help += "\n";
    if (player.seek)
        help += "ZL / ZR 或左右方向键快退、快进 10 秒。\n点按或拖动进度条可定位。\n";
    else
        help += "此片源只支持顺序播放。\n";
    help += player.movie ? "Y 或轻点视频切换全屏，再点画面恢复按钮。\n" : "轻点唱片暂停或继续。\n";
    alert("播放控制", help + "－ 查看按键，＋ 退出应用。");
}
static void touchPlayer(int x, int y) {
    if (!player.toggle) {
        if (x >= 530 && x < 750 && y >= 415 && y < 479)
            playKey(6);
        return;
    }
    if (player.fullscreen && player.paused && x >= 40 && x < 194 && y >= 38 && y < 92) {
        playKey(2);
        return;
    }
    if (player.fullscreen || y < 509) {
        playKey(player.movie ? 5 : 2);
        return;
    }
    if (y >= 573 && y <= 632 && player.seek) {
        seekTo((x - 44) * player.duration / 1192.);
        return;
    }
    if (x < 35 || y < 641 || y >= 701)
        return;
    int order[7], n = keyOrder(order), w = 1218 / n, j = (x - 35) / w;
    if (j >= n || (x - 35) % w >= w - 10)
        return;
    if (order[j] == 5 && !player.movie)
        playerHelp();
    else
        playKey(order[j]);
}
