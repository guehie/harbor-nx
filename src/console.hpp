// Shared console controls. All draw coordinates are in the 1280 x 720 touch space.
static Color mix(Color a, Color b, unsigned t) {
    unsigned u = 256 - t;
    return (((a & 0xff00ff) * u + (b & 0xff00ff) * t) >> 8 & 0xff00ff) |
           (((a & 0xff00) * u + (b & 0xff00) * t) >> 8 & 0xff00);
}
static void disc(int x, int y, int r, Color c) {
    box(x - r, y - r, r * 2 + 1, r * 2 + 1, c, r);
}
static void stripe(int x, int y, int w, int h, Color c) {
    for (int i = 0; i < h; ++i)
        box(x + (h - i) / 3, y + i, w, 1, c);
}
static void background() {
    for (int y = 0; y < 720; y += 2)
        box(0, y, 1280, 2, mix(mix(bg, accent, 24), bg, min(256, y / 2)), 0);
    for (int x = 230; x <= 1280; x += 46)
        stripe(x, 0, 17, 88, mix(bg, accent, 20));
}
enum class Icon {
    Apps,
    Update,
    Folder,
    Usb,
    Archive,
    Pad,
    Save,
    Layers,
    Person,
    Stats,
    Wave,
    Chart,
    Clock,
    Export,
    Chip,
    Movie,
    TV,
    Queue,
    Heart,
    Network,
    Music,
    File,
    Temp,
    Bolt,
    Battery,
    Check,
    Search,
    Console,
    Sd,
    Plug,
    LeftStick,
    RightStick
};
static void symbol(Icon kind, int x, int y, Color fg, Color cut) {
    // Icons are drawn around their centre, with dark cut-outs matching the surface.
    auto ln = [&](int a, int b, int d, int e) { line(x + a, y + b, x + d, y + e, 1, fg); };
    auto dot = [&](int a, int b, int r) { disc(x + a, y + b, r, fg); };
    auto v = [&](int a, int b, int w, int h, int r = 1) { box(x + a, y + b, w, h, fg, r); };
    auto gap = [&](int a, int b, int w, int h, int r = 1) { box(x + a, y + b, w, h, cut, r); };
    using I = Icon;
    switch (kind) {
    case I::Apps:
        for (int i = 0; i < 4; i++)
            v(-12 + i % 2 * 14, -12 + i / 2 * 14, 11, 11, i == 1 ? 5 : 3);
        break;
    case I::Update:
        for (int s : {-1, 1}) {
            ln(-10 * s, 1 * s, -8 * s, 7 * s);
            ln(-8 * s, 7 * s, -3 * s, 10 * s);
            ln(-3 * s, 10 * s, 4 * s, 10 * s);
            ln(4 * s, 10 * s, 10 * s, 5 * s);
            ln(11 * s, 11 * s, 11 * s, 4 * s);
            ln(11 * s, 4 * s, 4 * s, 4 * s);
        }
        break;
    case I::Folder:
        v(-13, -10, 12, 10, 3);
        v(-13, -7, 26, 17, 3);
        gap(-11, -5, 22, 2);
        break;
    case I::Usb:
        ln(0, 10, 0, -8);
        dot(0, 10, 3);
        for (int i = 0; i < 5; ++i)
            v(-i, -13 + i, 2 * i + 1, 2);
        ln(0, 5, -9, -1);
        ln(-9, -1, -9, -5);
        dot(-9, -6, 3);
        ln(0, 1, 9, -5);
        v(7, -9, 6, 6);
        break;
    case I::Archive:
        v(-13, -11, 26, 6, 2);
        v(-11, -3, 22, 14, 2);
        gap(-5, 0, 10, 4);
        break;
    case I::Pad:
        v(-14, -9, 28, 17, 6);
        dot(-10, 7, 4);
        dot(10, 7, 4);
        gap(-11, -2, 9, 3);
        gap(-8, -5, 3, 9);
        disc(x + 5, y + 1, 2, cut);
        disc(x + 9, y - 3, 2, cut);
        break;
    case I::Save:
        v(-11, -12, 22, 25, 3);
        gap(-6, -12, 12, 8);
        v(1, -11, 3, 6);
        gap(-7, 2, 14, 11);
        v(-4, 5, 8, 2);
        break;
    case I::Layers:
        for (int i = 0; i < 7; ++i)
            v(-2 * i, -11 + i, 4 * i + 1, 1);
        for (int i = 0; i < 7; ++i)
            v(-12 + 2 * i, -4 + i, 25 - 4 * i, 1);
        for (int j : {1, 7}) {
            ln(-12, j, 0, j + 6);
            ln(0, j + 6, 12, j);
        }
        break;
    case I::Person:
        dot(0, -6, 6);
        v(-11, 2, 23, 10, 5);
        break;
    case I::Stats:
        for (int i = 0; i < 3; ++i)
            v(-11 + i * 8, 1 - i * 6, 6, 10 + i * 6, 2);
        break;
    case I::Wave:
        ln(-13, 1, -7, 1);
        ln(-7, 1, -3, -10);
        ln(-3, -10, 3, 11);
        ln(3, 11, 7, -2);
        ln(7, -2, 13, -2);
        break;
    case I::Chart:
        ln(-12, 8, -4, -2);
        ln(-4, -2, 2, 3);
        ln(2, 3, 12, -8);
        ln(12, -8, 12, 0);
        ln(12, -8, 4, -8);
        break;
    case I::Clock:
        dot(0, 0, 12);
        disc(x, y, 9, cut);
        ln(0, -6, 0, 0);
        ln(0, 0, 5, 3);
        break;
    case I::Export:
        ln(0, -12, 0, 4);
        ln(-6, -2, 0, 4);
        ln(0, 4, 6, -2);
        v(-11, 8, 23, 4);
        v(-11, 4, 3, 7);
        v(9, 4, 3, 7);
        break;
    case I::Chip:
        v(-9, -9, 19, 19, 3);
        gap(-6, -6, 13, 13, 2);
        v(-3, -3, 7, 7);
        for (int j : {-7, -1, 5})
            for (int s : {-1, 1}) {
                ln(j, s * 9, j, s * 12);
                ln(s * 9, j, s * 12, j);
            }
        break;
    case I::TV:
        ln(-7, -13, 0, -7);
        ln(7, -13, 0, -7);
        v(-13, -8, 27, 20, 5);
        gap(-10, -5, 21, 14, 3);
        v(-6, -1, 3, 6);
        v(4, -1, 3, 6);
        break;
    case I::Movie:
        v(-13, -10, 27, 21, 4);
        for (int i = 0; i < 10; ++i)
            gap(-4 + i, -6 + i * 2 / 3, 1, 13 - i * 4 / 3);
        break;
    case I::Queue:
        for (int j : {-9, -2, 5})
            v(-12, j, j > 0 ? 10 : 20, 3);
        for (int i = 0; i < 9; ++i)
            v(3 + i, 1 + i * 2 / 3, 1, 12 - i * 4 / 3);
        break;
    case I::Heart:
        dot(-6, -4, 6);
        dot(6, -4, 6);
        for (int i = 0; i < 13; ++i)
            v(-12 + i, -2 + i, 25 - i * 2, 2);
        break;
    case I::Network:
        dot(0, 9, 3);
        for (int j : {-1, -9}) {
            int w = 8 - j / 2;
            ln(-w, j + 4, -w / 2, j + 1);
            ln(-w / 2, j + 1, w / 2, j + 1);
            ln(w / 2, j + 1, w, j + 4);
        }
        break;
    case I::Music:
        v(-6, -9, 3, 17);
        v(8, -11, 3, 17);
        ln(-5, -9, 9, -11);
        ln(-5, -7, 9, -9);
        dot(-8, 8, 4);
        dot(6, 6, 4);
        break;
    case I::File:
        v(-9, -12, 19, 25, 3);
        for (int i : {-6, -1, 4})
            gap(-5, i, i > 0 ? 8 : 11, 2);
        break;
    case I::Temp:
        dot(-2, 7, 6);
        v(-6, -13, 9, 21, 4);
        gap(-3, -10, 3, 11);
        for (int j : {-10, -5, 0})
            v(5, j, 5, 2);
        break;
    case I::Bolt:
        for (int i = 0; i < 13; ++i) {
            v(1 - i * 3 / 4, -12 + i, 6 + i / 3, 2);
            v(-2 - i / 3, i, 10 - i / 3, 2);
        }
        break;
    case I::Battery:
        v(-13, -8, 24, 17, 3);
        gap(-10, -5, 18, 11);
        v(-8, -3, 12, 7);
        v(12, -3, 3, 7);
        break;
    case I::Check:
        ln(-10, 0, -3, 7);
        ln(-3, 7, 11, -7);
        break;
    case I::Search:
        dot(-3, -3, 9);
        disc(x - 3, y - 3, 6, cut);
        line(x + 4, y + 4, x + 11, y + 11, 2, fg);
        break;
    case I::Console:
        v(-16, -10, 33, 21, 5);
        gap(-10, -8, 21, 17);
        gap(-15, -3, 3, 3);
        gap(13, 2, 3, 3);
        break;
    case I::Sd:
        v(-10, -12, 20, 25, 3);
        for (int i = 0; i < 4; ++i)
            gap(-7 + i * 4, -10, 2, 8);
        gap(-6, 4, 12, 4);
        break;
    case I::Plug:
        v(-10, -5, 21, 11, 3);
        v(-7, -12, 4, 10);
        v(3, -12, 4, 10);
        v(-2, 3, 5, 10);
        break;
    case I::LeftStick:
    case I::RightStick:
        dot(0, 2, 14);
        disc(x, y, 12, cut);
        disc(x, y - 1, 10, fg);
        label(x - 10, y - 8, 21, kind == I::LeftStick ? "L" : "R", 14, cut, true, true);
        break;
    }
}
static Icon tabIcon(int i) {
    using I = Icon;
    static constexpr I icons[2][6] = {{I::Movie, I::Queue, I::Heart, I::Clock, I::Network, I::TV},
                                      {I::TV, I::Clock, I::Heart, I::Movie, I::Network}};
    return icons[MODULE][i];
}
static Icon rowIcon(const Item& it, int) {
    using I = Icon;
    const auto& tag = it.badge;
    if (MODULE == 0) {
        if (tab == 5)
            return tag == "已收藏" ? I::Heart : I::TV;
        auto dot = it.title.rfind('.');
        if (dot != string::npos) {
            auto ext = it.title.substr(dot);
            for (char& c : ext)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            if (ext == ".flac" || ext == ".mp3" || ext == ".wav")
                return I::Music;
            if (tag != "文件夹" && tag != "目录")
                return I::Movie;
        }
        if (tag == "目录" || tag == "文件夹" || tag == "已收藏")
            return I::Folder;
    }
    return tabIcon(tab);
}
static int keyWidth(const string& k) {
    return k.size() > 1 ? 48 : k == "L" || k == "R" ? 43 : 34;
}
static void key(int x, int y, const string& k, Color c, Color fg) {
    int w = keyWidth(k), r = w > 34 ? 9 : 17;
    box(x, y + 3, w, 33, mix(c, ink, 108), r);
    box(x, y, w, 32, c, r);
    if (k == "-" || k == "+") {
        box(x + 8, y + 14, 18, 4, fg, 1);
        if (k == "+")
            box(x + 15, y + 7, 4, 18, fg, 1);
    } else
        label(x, y + 5, w, k, k.size() > 1 ? 19 : 21, fg, true, true);
}
static int pressedX = -1, pressedY = -1;
static bool paintingDialog = false;
static void button(int x, int y, int w, int h, string k, string title, bool active = false) {
    Color surface = active ? accent : 0x28344f;
    if (paintingDialog == dlg.active && pressedX >= x && pressedX < x + w && pressedY >= y &&
        pressedY < y + h) {
        y += 3;
        h -= 3;
        surface = mix(surface, white, active ? 64 : 46);
    }
    box(x, y + 3, w, h - 3, active ? mix(accent, ink, 109) : 0x0a0f1e, 15);
    box(x, y, w, h - 4, mix(surface, white, active ? 125 : 26), 15);
    box(x, y + 2, w, h - 6, surface, 14);
    if (k.empty()) {
        label(x, y + (h - 25) / 2, w, title, 21, white, true, true);
        return;
    }
    int cw = keyWidth(k), size = 21;
    while (size > 16 && measure(title, size) > w - cw - 24)
        --size;
    int off = max(7, (w - cw - 9 - measure(title, size)) / 2);
    key(x + off, y + (h - 38) / 2, k, active ? ink : white, active ? accent : ink);
    label(x + off + cw + 9, y + (h - 4 - size) / 2, w - off - cw - 15, title, size, active ? ink : white,
          false, true);
}
