#pragma once
#include "ui.hpp"
#include <switch.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <sys/stat.h>

// Save files are read using Horizon's read-only user-space interface. All
// writes go to newly created paths on the SD, never to a mounted game save.
namespace vault {
using namespace ui;
using Path = std::array<char, FS_MAX_PATH>;
inline Path padded(const string& s) {
    Path p{};
    if (s.size() < p.size())
        std::memcpy(p.data(), s.data(), s.size());
    return p;
}
inline string hex(u64 n) {
    return fmt("%016llX", (unsigned long long)n);
}
inline string root(u64 id) {
    return "/HarborGames/backups/" + hex(id);
}
inline bool component(const string& s) {
    if (s.empty() || s == "." || s == ".." || s.find_first_of("\\:/") != string::npos)
        return false;
    for (unsigned char c : s)
        if (c < 32 || c == 127)
            return false;
    return true;
}
inline bool parseHex(const string& s, u64& out) {
    if (s.size() != 16)
        return false;
    out = 0;
    for (char c : s) {
        unsigned d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 16;
        if (d > 15)
            return false;
        out = out * 16 + d;
    }
    return true;
}
struct Entry {
    string rel;
    s64 length;
}; // relative to root, begins with /
struct Tree {
    vector<Entry> items;
    u64 total{};
    unsigned files{};
};
// Iterate rather than recurse so nested folders do not exhaust the NRO stack.
// A partial listing is never accepted as a complete backup.
inline string scan(FsFileSystem* fs, const string& root, Tree& out, size_t limit = 8192) {
    out = {};
    if (!fs)
        return "无法访问文件系统。";
    vector<string> pending{""};
    static FsDirectoryEntry batch[16];
    while (!pending.empty()) {
        string folder = std::move(pending.back());
        pending.pop_back();
        string p = root + folder;
        if (p.empty())
            p = "/";
        if (p.size() >= FS_MAX_PATH)
            return "目录路径过长。";
        FsDir dir{};
        Result rc =
            fsFsOpenDirectory(fs, padded(p).data(), FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir);
        if (R_FAILED(rc))
            return fmt("目录读取失败 0x%X", rc);
        string error;
        while (error.empty()) {
            s64 count = 0;
            rc = fsDirRead(&dir, &count, 16, batch);
            if (R_FAILED(rc) || count < 0 || count > 16) {
                error = fmt("读取目录中断 0x%X", rc);
                break;
            }
            if (!count)
                break;
            for (int i = 0; i < count; ++i) {
                const auto& e = batch[i];
                string name(e.name, strnlen(e.name, sizeof e.name));
                string path = folder + "/" + name;
                if (!component(name) || root.size() + path.size() >= FS_MAX_PATH) {
                    error = "文件名无效或过长。";
                    break;
                }
                if (out.items.size() >= limit) {
                    error = fmt("条目超过 %u 个，已停止。", (unsigned)limit);
                    break;
                }
                if (e.type == FsDirEntryType_Dir) {
                    pending.push_back(path);
                    out.items.push_back({path, -1});
                } else if (e.type == FsDirEntryType_File && e.file_size >= 0) {
                    ++out.files;
                    out.total += e.file_size;
                    out.items.push_back({path, e.file_size});
                } else {
                    error = "无法识别的文件类型。";
                    break;
                }
            }
        }
        fsDirClose(&dir);
        if (!error.empty())
            return error;
    }
    std::sort(out.items.begin(), out.items.end(), [](const auto& a, const auto& b) { return a.rel < b.rel; });
    return {};
}
struct Source {
    FsFileSystem fs{};
    bool opened{};
    ~Source() {
        close();
    }
    void close() {
        if (opened)
            fsFsClose(&fs);
        opened = false;
    }
    string open(const FsSaveDataInfo& s) {
        close();
        if (!s.application_id || s.save_data_space_id != FsSaveDataSpaceId_User ||
            s.save_data_rank != FsSaveDataRank_Primary || s.system_save_data_id ||
            (s.save_data_type != FsSaveDataType_Device && s.save_data_type != FsSaveDataType_Account) ||
            (s.save_data_type == FsSaveDataType_Account) != accountUidIsValid(&s.uid))
            return "只支持本机用户空间的主要玩家存档和设备共享存档。";
        FsSaveDataAttribute a{};
        a.application_id = s.application_id;
        a.uid = s.uid;
        a.save_data_type = s.save_data_type;
        a.save_data_rank = s.save_data_rank;
        a.save_data_index = s.save_data_index;
        Result rc = fsOpenReadOnlySaveDataFileSystem(&fs, FsSaveDataSpaceId_User, &a);
        opened = R_SUCCEEDED(rc);
        return opened ? string{} : fmt("只读打开失败 0x%X。请关闭相关游戏后，以完整应用模式重试。", rc);
    }
};
struct File {
    FsFile f{};
    bool opened{};
    ~File() {
        close();
    }
    void close() {
        if (opened)
            fsFileClose(&f);
        opened = false;
    }
    bool open(FsFileSystem* fs, const string& p, s64 length, bool write = false) {
        close();
        if (!fs || p.size() >= FS_MAX_PATH || length < 0)
            return false;
        auto path = padded(p);
        if (write && R_FAILED(fsFsCreateFile(fs, path.data(), length, 0)))
            return false;
        opened = R_SUCCEEDED(fsFsOpenFile(fs, path.data(), write ? FsOpenMode_Write : FsOpenMode_Read, &f));
        s64 size = 0;
        return opened && R_SUCCEEDED(fsFileGetSize(&f, &size)) && length == size;
    }
    bool read(u64 offset, u8* buf, size_t n) {
        u64 got = 0;
        return R_SUCCEEDED(fsFileRead(&f, offset, buf, n, FsReadOption_None, &got)) && got == n;
    }
};
inline string finishHash(Sha256Context& ctx) {
    u8 out[SHA256_HASH_SIZE];
    sha256ContextGetHash(&ctx, out);
    string result;
    for (auto b : out)
        result += fmt("%02X", (unsigned)b);
    return result;
}
// Metadata is fixed-width uppercase hex, independent of locale or account
// nickname. Paths are generated locally and are never taken from a record.
struct Record {
    FsSaveDataInfo info{};
    u64 time{}, files{}, bytes{};
    string checksum;
    string header() const {
        return "HarborSave1\n" + hex(info.application_id) + hex(info.save_data_type) + hex(info.uid.uid[0]) +
               hex(info.uid.uid[1]) + hex(info.save_data_index) + hex(info.save_data_id) + hex(time) +
               hex(files) + hex(bytes) + "\n";
    }
    string text() const {
        return header() + checksum + "\n";
    }
    bool parse(u64 game, const string& base) {
        string data = readFile("sdmc:" + base + "/manifest.txt", 512);
        if (data.size() != 12 + 9 * 16 + 1 + 64 + 1 || data.compare(0, 12, "HarborSave1\n"))
            return false;
        u64 v[9]{};
        for (int i = 0; i < 9; i++)
            if (!parseHex(data.substr(12 + i * 16, 16), v[i]))
                return false;
        if (v[0] != game || (v[1] != FsSaveDataType_Account && v[1] != FsSaveDataType_Device) ||
            (v[1] == FsSaveDataType_Account) != bool(v[2] || v[3]) || v[4] > 65535 || !v[7] || v[7] > 8192)
            return false;
        info.application_id = game;
        info.save_data_type = (u8)v[1];
        info.uid.uid[0] = v[2];
        info.uid.uid[1] = v[3];
        info.save_data_index = (u16)v[4];
        info.save_data_id = v[5];
        time = v[6];
        files = v[7];
        bytes = v[8];
        checksum = data.substr(12 + 9 * 16 + 1, 64);
        return checksum.find_first_not_of("0123456789ABCDEF") == string::npos && data == text();
    }
};

// Work is advanced by app::tick. The same canonical sequence of metadata,
// relative names, lengths and file contents is hashed at export and readback.
struct Job {
    Source source;
    File in, out;
    FsFileSystem* sd = fsdevGetDeviceFileSystem("sdmc");
    Tree tree;
    Record record;
    string base, finalPath, error;
    Sha256Context hash{};
    size_t current{};
    u64 offset{}, done{};
    bool writing{}, finished{}, staged{};
    int returnRow{};
    void close() {
        in.close();
        out.close();
        source.close();
    }
    ~Job() {
        close();
    }
    void reset() {
        current = offset = done = 0;
        sha256ContextCreate(&hash);
        auto header = record.header();
        sha256ContextUpdate(&hash, header.data(), header.size());
    }
    string prepare(const FsSaveDataInfo& info) {
        auto problem = source.open(info);
        if (problem.empty())
            problem = scan(&source.fs, "", tree);
        if (!problem.empty())
            return problem;
        if (!tree.files || !tree.total)
            return "存档没有有效文件，没有写入备份。";
        u64 now = 0;
        if (R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &now)) || !now)
            return "无法读取系统时间。";
        record.info = info;
        record.time = now;
        record.files = tree.files;
        record.bytes = tree.total;
        s64 available = 0;
        if (!sd || R_FAILED(fsFsGetFreeSpace(sd, padded("/").data(), &available)) || available <= 0 ||
            tree.total + 1024 * 1024 > (u64)available)
            return "SD 卡空间不足或不可用。";
        const string home = root(info.application_id);
        for (auto& e : tree.items) {
            if (home.size() + 32 + e.rel.size() >= FS_MAX_PATH ||
                e.rel.find_first_of("*?\"<>|") != string::npos || e.rel.back() == '.' || e.rel.back() == ' ')
                return "存档含 SD 卡不支持的路径，已中止导出。";
        }
        for (const string& d : {string("/HarborGames"), string("/HarborGames/backups"), home})
            if (!isDir("sdmc:" + d) && R_FAILED(fsFsCreateDirectory(sd, padded(d).data())))
                return "无法创建备份目录。";
        for (unsigned i = 0; i < 1000; ++i) {
            string stamp = hex(now) + fmt("-%03u", i);
            base = home + "/." + stamp + ".part";
            finalPath = home + "/" + stamp;
            if (exists("sdmc:" + base) || exists("sdmc:" + finalPath))
                continue;
            if (R_FAILED(fsFsCreateDirectory(sd, padded(base).data())))
                return "创建独立目录失败。";
            staged = true;
            break;
        }
        if (!staged || R_FAILED(fsFsCreateDirectory(sd, padded(base + "/data").data())))
            return "无法建立独立备份。";
        writing = true;
        reset();
        return {};
    }
    string verify(u64 game, string folder) {
        base = std::move(folder);
        if (!record.parse(game, base))
            return "清单无效，无法确认归属。";
        auto problem = scan(sd, base + "/data", tree);
        if (!problem.empty())
            return problem;
        if (tree.files != record.files || tree.total != record.bytes)
            return "文件数或内容长度与清单不符。";
        writing = false;
        reset();
        return {};
    }
    void completePass() {
        string result = finishHash(hash);
        if (writing) {
            source.close();
            record.checksum = result;
            string data = record.text();
            if (!out.open(sd, base + "/manifest.txt", (s64)data.size(), true) ||
                R_FAILED(fsFileWrite(&out.f, 0, data.data(), data.size(), FsWriteOption_Flush))) {
                error = "保存清单失败。";
                return;
            }
            out.close();
            if (readFile("sdmc:" + base + "/manifest.txt", 512) != data) {
                error = "清单回读不一致。";
                return;
            }
            error = verify(record.info.application_id, base);
        } else {
            if (result != record.checksum) {
                error = "文件内容、路径或清单不一致。";
                return;
            }
            if (staged) {
                if (exists("sdmc:" + finalPath) ||
                    R_FAILED(fsFsRenameDirectory(sd, padded(base).data(), padded(finalPath).data()))) {
                    error = "无法完成备份目录改名。";
                    return;
                }
                staged = false;
                base = finalPath;
            }
            finished = true;
        }
    }
    void tick() {
        alignas(4096) static u8 data[128 * 1024];
        u64 start = armGetSystemTick();
        for (int step = 0; step < 8 && error.empty(); ++step) {
            if (current == tree.items.size()) {
                completePass();
                return;
            }
            auto& entry = tree.items[current];
            const string dest = base + "/data" + entry.rel;
            if (!offset) {
                string label = entry.rel + "\t" + hex((u64)entry.length) + "\n";
                sha256ContextUpdate(&hash, label.data(), label.size());
                if (entry.length < 0) {
                    if (writing && R_FAILED(fsFsCreateDirectory(sd, padded(dest).data()))) {
                        error = "无法在 SD 卡新建子目录。";
                        return;
                    }
                    ++current;
                    continue;
                }
                if (!in.open(writing ? &source.fs : sd, writing ? entry.rel : dest, entry.length) ||
                    (writing && !out.open(sd, dest, entry.length, true))) {
                    error = "文件打开失败\n" + entry.rel;
                    return;
                }
            }
            const size_t n = std::min<u64>(sizeof data, (u64)entry.length - offset);
            if (n) {
                if (!in.read(offset, data, n) ||
                    (writing && R_FAILED(fsFileWrite(&out.f, offset, data, n, FsWriteOption_None)))) {
                    error = "文件读写失败\n" + entry.rel;
                    return;
                }
                sha256ContextUpdate(&hash, data, n);
            }
            offset += n;
            done += n;
            if (offset == (u64)entry.length) {
                if (writing && R_FAILED(fsFileFlush(&out.f))) {
                    error = "存储卡写入未完成。";
                    return;
                }
                in.close();
                out.close();
                ++current;
                offset = 0;
            }
            if (armTicksToNs(armGetSystemTick() - start) > 10000000ULL)
                break;
        }
    }
};
} // namespace vault
