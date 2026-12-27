#pragma once
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <utility>

namespace ui {
using std::string;
using std::vector;
using Fn = std::function<void()>;
struct Action {
    string label;
    Fn run;
};
struct Item {
    string title, subtitle, badge; // 3 strings in left row. title <= 17 Chinese chars, badge <= 6
    string heading,
        detail; // right panel headline + <= 9 full lines (approx 21 Chinese chars/line, wraps, scrollable)
    Action a{}, x{}, y{};  // actions shown on right as touch buttons and controller keys
    vector<float> graph{}; // optional series of measured values
};
struct Tab {
    string title;
    vector<Item> items;
}; // <= 6 tabs, short names
extern vector<Tab> tabs;
extern bool quit;
extern int tab, row;                                              // selected tab & row
void select(int t, int r = 0);                                    // resets focus and scroll (clamped by UI)
void toast(const string& msg);                                    // short nonblocking notification
void alert(string title, string body);                            // modal, A/B dismiss
void confirm(string title, string body, string yes, Fn accepted); // defaults to cancel
string keyboard(string hint, string initial = "", int maxChars = 100); // empty = cancel
bool exists(const string& path);
bool isDir(const string& path);
vector<string> listDir(const string& path); // basename strings, excludes . and .., sorted, includes hidden
string readFile(const string& path, size_t limit = 65536); // empty on missing/oversize
string version(const string& path);
string programName(const string& path);
bool writeFile(const string& path, const string& data); // own config, makes parent dirs, temporary rename
string fmt(const char* f, ...);
string bytes(uint64_t n);
void busy(string msg); // draws immediate busy status (call only from UI thread)
bool appMode();
bool modalOpen();
} // namespace ui
namespace app {
// define in each cpp; compiled separately with common UI. tick every frame (even during dialogs).
void init();
void tick();
bool back(); // optional, true if B was consumed by an app-specific subpage
void stop();
} // namespace app
