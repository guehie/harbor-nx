#include "ui.hpp"
#include <switch.h>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <strings.h>
namespace ui {
bool quit = false;
bool exists(const string& p) {
    struct stat s;
    return stat(p.c_str(), &s) == 0;
}
bool isDir(const string& p) {
    struct stat s;
    return stat(p.c_str(), &s) == 0 && S_ISDIR(s.st_mode);
}
vector<string> listDir(const string& p) {
    vector<string> entries;
    if (DIR* d = opendir(p.c_str())) {
        while (auto* e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                entries.emplace_back(e->d_name);
        closedir(d);
    }
    std::sort(entries.begin(), entries.end(),
              [](const string& a, const string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    return entries;
}
string fmt(const char* f, ...) {
    va_list a, b;
    va_start(a, f);
    va_copy(b, a);
    int n = vsnprintf(nullptr, 0, f, a);
    va_end(a);
    string s(n > 0 ? n : 0, '\0');
    if (n > 0)
        vsnprintf(s.data(), n + 1, f, b);
    va_end(b);
    return s;
}
string bytes(uint64_t n) {
    double x = n;
    const char* u[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int i = 0;
    while (x >= 1024 && i < 4) {
        x /= 1024;
        ++i;
    }
    return fmt(i ? "%.1f %s" : "%.0f %s", x, u[i]);
}
string readFile(const string& p, size_t limit) {
    struct stat st{};
    if (stat(p.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > limit)
        return {};
    FILE* f = fopen(p.c_str(), "rb");
    if (!f)
        return {};
    string s((size_t)st.st_size, 0);
    if (fread(s.data(), 1, s.size(), f) != s.size())
        s.clear();
    fclose(f);
    return s;
}
bool writeFile(const string& p, const string& data) {
    if (p.find("/../") != string::npos || p.find('\0') != string::npos)
        return false;
    for (size_t i = p.find('/', p.find(":/") != string::npos ? 7 : 1); i != string::npos;
         i = p.find('/', i + 1)) {
        auto d = p.substr(0, i);
        if (!isDir(d) && mkdir(d.c_str(), 0755))
            return false;
    }
    string tmp = p + ".tmp", old = p + ".prev";
    if (exists(old) && !exists(p) && rename(old.c_str(), p.c_str()))
        return false;
    if (exists(tmp) || isDir(p) || exists(old))
        return false;
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    if (fclose(f) || !ok) {
        remove(tmp.c_str());
        return false;
    }
    bool had = exists(p);
    if (had && rename(p.c_str(), old.c_str())) {
        remove(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), p.c_str())) {
        if (had)
            rename(old.c_str(), p.c_str());
        remove(tmp.c_str());
        return false;
    }
    if (had)
        remove(old.c_str());
    return true;
}
bool appMode() {
    auto a = appletGetAppletType();
    return a == AppletType_Application || a == AppletType_SystemApplication;
}
string keyboard(string hint, string initial, int maxChars) {
    SwkbdConfig c{};
    if (R_FAILED(swkbdCreate(&c, 0))) {
        toast("无法打开系统键盘");
        return {};
    }
    swkbdConfigMakePresetDefault(&c);
    swkbdConfigSetHeaderText(&c, hint.c_str());
    swkbdConfigSetInitialText(&c, initial.c_str());
    swkbdConfigSetStringLenMax(&c, std::clamp(maxChars, 1, 500));
    char buf[2048]{};
    Result rc = swkbdShow(&c, buf, sizeof buf);
    swkbdClose(&c);
    return R_SUCCEEDED(rc) ? string(buf) : string{};
}
struct Meta {
    string name, author, ver;
    bool valid = false;
};
static Meta parse(const string& p) {
    Meta m;
    struct stat st{};
    if (stat(p.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 128)
        return m;
    FILE* f = fopen(p.c_str(), "rb");
    if (!f)
        return m;
    auto get = [&](uint64_t pos, void* x, size_t n) {
        return pos <= (uint64_t)st.st_size && n <= (uint64_t)st.st_size - pos &&
               !fseeko(f, (off_t)pos, SEEK_SET) && fread(x, 1, n, f) == n;
    };
    uint32_t h[3]{};
    uint64_t aset[7]{};
    char data[768]{}, ver[16]{};
    if (get(16, h, sizeof h) && h[0] == 0x304f524e && h[2] >= 128 && h[2] <= (uint64_t)st.st_size) {
        m.valid = true;
        if (get(h[2], aset, sizeof aset) && !memcmp(aset, "ASET", 4) && aset[3] >= 56 && aset[4] >= 0x3070 &&
            aset[3] <= (uint64_t)st.st_size - h[2] && aset[4] <= (uint64_t)st.st_size - h[2] - aset[3] &&
            get(h[2] + aset[3], data, sizeof data) && get(h[2] + aset[3] + 0x3060, ver, sizeof ver)) {
            m.name.assign(data, strnlen(data, 512));
            m.author.assign(data + 512, strnlen(data + 512, 256));
            m.ver.assign(ver, strnlen(ver, 16));
        }
    }
    fclose(f);
    return m;
}
string version(const string& p) {
    return parse(p).ver;
}
string programName(const string& p) {
    return parse(p).name;
}
} // namespace ui
