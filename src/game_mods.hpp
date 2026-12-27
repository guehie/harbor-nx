#pragma once
#include "game_vault.hpp"
#include <map>
#include <set>

namespace mods {
using namespace ui;
enum Comparison { Match, Different, Unknown };
struct Pack {
    string name, root;
    unsigned inputs{}, matched{}, different{}, missing{}, uncertain{}, conflicts{}, duplicates{};
    vector<string> details;
};
struct Candidate {
    int owner;
    string path;
    s64 size;
};
struct Report {
    vector<Pack> packs;
    vector<string> problems;
    vector<string> duplicates;
    unsigned conflicts{}, uncertain{}, deployed{};
    bool partial{};
};
inline string key(string p) {
    for (auto& c : p)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return p;
}
inline bool asset(const string& path) {
    return (path.find("/romfs/") == 0 || path.find("/exefs/") == 0 || path == "/romfs.bin" ||
            path == "/exefs.nsp") &&
           path.find("/.") == string::npos;
}
// Equal sizes alone never count as equality. A bounded scan returns Unknown
// for data that could not be read in full, including files above the budget.
inline Comparison compare(const Candidate& a, const Candidate& b, u64& budget) {
    if (a.size != b.size)
        return Different;
    if ((u64)a.size > budget)
        return Unknown;
    budget -= a.size;
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    vault::File left, right;
    if (!left.open(sd, a.path, a.size) || !right.open(sd, b.path, b.size))
        return Unknown;
    alignas(4096) static u8 x[128 * 1024], y[128 * 1024];
    for (s64 pos = 0; pos < a.size;) {
        auto n = (size_t)std::min<s64>(sizeof x, a.size - pos);
        if (!left.read(pos, x, n) || !right.read(pos, y, n))
            return Unknown;
        if (std::memcmp(x, y, n))
            return Different;
        pos += (s64)n;
    }
    return Match;
}
inline Report analyze(u64 game) {
    Report out;
    const string id = vault::hex(game), deploy = "/atmosphere/contents/" + id;
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) {
        out.partial = true;
        return out;
    }
    std::map<string, Candidate> installed;
    if (isDir("sdmc:" + deploy)) {
        vault::Tree active;
        out.partial = !vault::scan(sd, deploy, active).empty();
        for (const auto& e : active.items)
            if (e.length >= 0 && asset(key(e.rel)))
                installed.emplace(key(e.rel), Candidate{-1, deploy + e.rel, e.length});
    }
    out.deployed = (unsigned)installed.size();
    std::map<string, vector<Candidate>> grouped;
    int remaining = 1024;
    size_t files = 0;
    for (const string& title : listDir("sdmc:/mods")) {
        if (!vault::component(title) || title[0] == '.')
            continue;
        const auto dir = "/mods/" + title;
        for (const string& name : listDir("sdmc:" + dir)) {
            if (!vault::component(name) || name[0] == '.')
                continue;
            if (--remaining < 0 || files >= 8192) {
                out.partial = true;
                break;
            }
            string root = dir + "/" + name + "/contents/" + id;
            if (!isDir("sdmc:" + root))
                continue;
            vault::Tree tree;
            if (!vault::scan(sd, root, tree, 8192 - files).empty())
                out.partial = true;
            Pack p;
            p.name = name;
            p.root = root;
            for (const auto& e : tree.items)
                if (e.length >= 0 && asset(key(e.rel))) {
                    grouped[key(e.rel)].push_back({(int)out.packs.size(), root + e.rel, e.length});
                    ++p.inputs;
                    ++files;
                }
            if (p.inputs)
                out.packs.push_back(std::move(p));
        }
        if (remaining < 0 || files >= 8192)
            break;
    }
    u64 budget = 64 * 1024 * 1024;
    unsigned compared = 0;
    // Resolve competing destinations first. If A=B and A=C then B=C.
    for (const auto& entry : grouped) {
        const auto& list = entry.second;
        if (list.size() < 2)
            continue;
        bool differs = false, unchecked = false;
        string names;
        for (auto& a : list) {
            if (names.size() < 160)
                names += (names.empty() ? "" : " / ") + out.packs[a.owner].name;
            if (a.owner == list.front().owner)
                continue;
            auto result = compare(a, list.front(), budget);
            differs |= result == Different;
            unchecked |= result == Unknown;
            if (++compared % 64 == 0)
                busy(fmt("核对模组  %u 项", compared));
        }
        if (differs)
            ++out.conflicts;
        else if (unchecked)
            ++out.uncertain;
        string verdict = differs ? "文件不同" : unchecked ? "未核实" : "内容一致";
        auto& lines = (differs || unchecked) ? out.problems : out.duplicates;
        if (lines.size() < 40)
            lines.push_back(verdict + "  " + entry.first + "\n" + names);
        for (const auto& a : list) {
            auto& p = out.packs[a.owner];
            if (differs)
                ++p.conflicts;
            else if (!unchecked)
                ++p.duplicates;
            if (p.details.size() < 40)
                p.details.push_back("同路径 · " + verdict + "  " + entry.first);
        }
    }
    for (const auto& entry : grouped) {
        auto found = installed.find(entry.first);
        for (const auto& a : entry.second) {
            auto& p = out.packs[a.owner];
            string label;
            if (found == installed.end()) {
                if (out.partial) {
                    ++p.uncertain;
                    label = "未确认";
                } else {
                    ++p.missing;
                    label = "目标未找到";
                }
            } else {
                auto result = compare(a, found->second, budget);
                if (result == Match) {
                    ++p.matched;
                    label = "目标一致";
                } else if (result == Different) {
                    ++p.different;
                    label = "目标不同";
                } else {
                    ++p.uncertain;
                    label = "未核实";
                }
                if (++compared % 64 == 0)
                    busy(fmt("核对模组  %u 项", compared));
            }
            if (p.details.size() < 40)
                p.details.push_back(label + "  " + entry.first);
        }
    }
    return out;
}
} // namespace mods
