// HarborPerf — read-only monitoring. No external UI, CPU/GPU settings,
// service-control commands or unattended writes to the SD card.
#include "ui.hpp"
#include <switch.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <ctime>
#include <deque>

namespace {
using namespace ui;
enum Page { Dashboard, Trends, History, Logs, Sources };
enum Field {
    Soc,
    Pcb,
    Skin,
    BattTemp,
    Charge,
    Voltage,
    CpuLoad,
    GpuLoad,
    RamLoad,
    Core0,
    Core1,
    Core2,
    Core3,
    Cpu,
    Gpu,
    Ram,
    ActualCpu,
    ActualGpu,
    ActualRam,
    SystemUsed,
    SystemTotal,
    AppUsed,
    AppTotal,
    Count
};
struct Label {
    const char* name;
    const char* unit;
};
constexpr Label fields[] = {
    {"芯片温度", "°C"},      {"主板温度", "°C"},      {"机表温度", "°C"},        {"电池温度", "°C"},
    {"电量", "%"},           {"电池电压", "V"},       {"可测核心平均负载", "%"}, {"GPU 负载", "%"},
    {"内存负载", "%"},       {"核心 0 负载", "%"},    {"核心 1 负载", "%"},      {"核心 2 负载", "%"},
    {"核心 3 负载", "%"},    {"CPU 目标频率", "MHz"}, {"GPU 目标频率", "MHz"},   {"内存目标频率", "MHz"},
    {"CPU 实际频率", "MHz"}, {"GPU 实际频率", "MHz"}, {"内存实际频率", "MHz"},   {"系统已用内存", "MiB"},
    {"系统内存配额", "MiB"}, {"助手已用内存", "MiB"}, {"助手内存配额", "MiB"}};
static_assert(std::size(fields) == Count);
constexpr unsigned capacity = 3600;
constexpr unsigned windows[] = {60, 300, 900, capacity};
unsigned windowIndex = 0;
struct Sample {
    std::array<float, Count> values;
    std::time_t recorded{};
    u64 stamp{};
    bool marked{}, dock{};
    const char* supply = "未读取";
    Sample() {
        values.fill(NAN);
    }
    float& operator[](int f) {
        return values[f];
    }
    float operator[](int f) const {
        return values[f];
    }
};

std::deque<Sample> samples;
bool paused = false, dirty = false, drilling = false;
unsigned marked = 0;
int parentRow = 0, lastPage = -1;
string report, lastExport, pools;
bool tsOk, tcOk, psmOk, clkOk, nvOk, gpuOk;
Service telemetry{};
u32 gpuFd;

string timeLabel(std::time_t t, const char* format = "%H:%M:%S") {
    std::tm local{};
    char buf[48]{};
    return localtime_r(&t, &local) && std::strftime(buf, sizeof buf, format, &local) ? buf : "";
}
string display(int f, float value, bool unit = true) {
    if (!std::isfinite(value))
        return "未读取";
    return fmt(f == Voltage  ? "%.3f"
               : f == Charge ? "%.0f"
                             : "%.1f",
               double(value)) +
           (unit ? string(" ") + fields[f].unit : "");
}

// IdleTickCount is local to the requesting core on Horizon. Observe only
// cores in this application's allowed mask, never report the others as idle.
struct Probe {
    Thread thread{};
    unsigned id{};
    bool active{};
    std::atomic<int> tenths{-1};
};
Probe probes[4];
std::atomic<bool> running{true};
void observe(void* arg) {
    auto& p = *static_cast<Probe*>(arg);
    u64 previous = 0, tick = 0;
    while (running.load()) {
        u64 idle = 0, now = armGetSystemTick();
        if (svcGetCurrentProcessorNumber() != p.id ||
            R_FAILED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, p.id)))
            break;
        if (tick && now > tick && idle >= previous && now - tick < 2 * armGetSystemTickFreq())
            p.tenths = 1000 - int(std::min<u64>(1000, 1000 * (idle - previous) / (now - tick)));
        else
            p.tenths = -1;
        previous = idle;
        tick = now;
        svcSleepThread(250000000);
    }
    p.tenths = -1;
}
void startCores() {
    u64 mask = 0;
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)))
        return;
    for (unsigned i = 0; i < 4; i++)
        if (mask & (1U << i)) {
            auto& p = probes[i];
            p.id = i;
            if (R_FAILED(threadCreate(&p.thread, observe, &p, nullptr, 0x4000, 0x2C, i)))
                continue;
            p.active = R_SUCCEEDED(threadStart(&p.thread));
            if (!p.active)
                threadClose(&p.thread);
        }
}
void readLoad(Sample& s) {
    unsigned count = 0;
    float sum = 0;
    for (int i = 0; i < 4; i++) {
        int v = probes[i].tenths.load();
        if (v < 0)
            continue;
        s[Core0 + i] = v / 10.f;
        sum += v / 10.f;
        ++count;
    }
    if (count)
        s[CpuLoad] = sum / count;
    u32 gpu = 0;
    // NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD, read-only, units are per mille.
    if (gpuOk && R_SUCCEEDED(nvIoctl(gpuFd, 0x80044715, &gpu)) && gpu <= 1000)
        s[GpuLoad] = gpu / 10.f;
}

void probeTelemetry() {
    if (serviceIsActive(&telemetry))
        serviceClose(&telemetry);
    report = "系统没有报告大气层环境";
    if (!hosversionIsAtmosphere())
        return;
    SmServiceName name = smEncodeName("sys:clk");
    u8 available = 0;
    report = "无法确认频率服务状态";
    if (R_FAILED(tipcDispatchInOut(smGetServiceSessionTipc(), 65100, name, available)))
        return;
    if (!available) {
        report = "未检测到频率服务";
        return;
    }
    report = "已注册，无法连接";
    if (R_FAILED(smGetService(&telemetry, "sys:clk")))
        return;
    u32 api = 0;
    if (R_FAILED(serviceDispatchOut(&telemetry, 0, api)))
        report = "无法读取接口版本";
    else if (api != 4)
        report = fmt("接口版本 %u，未读取扩展数据", unsigned(api));
    else {
        report = "接口 4 已连接";
        return;
    }
    serviceClose(&telemetry);
}
void readTelemetry(Sample& s) {
    if (!serviceIsActive(&telemetry))
        return;
    // sys-clk 2.0.2, API 4, read-only context. Measured clocks are at
    // bytes 32..43, and memory controller utilization at 76..79.
    struct V4Context {
        u32 words[22];
    } data{};
    if (R_FAILED(serviceDispatchOut(&telemetry, 2, data))) {
        report = "连接已断开，按 A 重新检测";
        serviceClose(&telemetry);
        return;
    }
    for (unsigned i = 0; i < 3; i++)
        if (data.words[8 + i])
            s[ActualCpu + i] = data.words[8 + i] / 1e6f;
    if (data.words[19] <= 1000)
        s[RamLoad] = data.words[19] / 10.f;
}

void readTemp(TsDeviceCode id, float& value) {
    TsSession session{};
    if (!tsOk || R_FAILED(tsOpenSession(&session, id)))
        return;
    float temp = 0;
    if (R_SUCCEEDED(tsSessionGetTemperature(&session, &temp)) && std::isfinite(temp))
        value = temp;
    tsSessionClose(&session);
}
void readClock(PcvModuleId id, float& value) {
    ClkrstSession session{};
    if (!clkOk || R_FAILED(clkrstOpenSession(&session, id, 3)))
        return;
    u32 hz{};
    if (R_SUCCEEDED(clkrstGetClockRate(&session, &hz)) && hz)
        value = hz / 1e6f;
    clkrstCloseSession(&session);
}
void readBattery(Sample& s) {
    if (!psmOk)
        return;
    u32 pct;
    if (R_SUCCEEDED(psmGetBatteryChargePercentage(&pct)) && pct <= 100)
        s[Charge] = pct;
    PsmChargerType charger;
    if (R_SUCCEEDED(psmGetChargerType(&charger))) {
        switch (charger) {
        case PsmChargerType_Unconnected:
            s.supply = "电池供电";
            break;
        case PsmChargerType_EnoughPower:
            s.supply = "外接供电";
            break;
        case PsmChargerType_LowPower:
            s.supply = "低功率供电";
            break;
        case PsmChargerType_NotSupported:
            s.supply = "不支持的电源";
            break;
        default:
            break;
        }
    }
    PsmBatteryChargeInfoFields details{};
    if (R_SUCCEEDED(psmGetBatteryChargeInfoFields(&details))) {
        if (details.battery_charge_milli_voltage)
            s[Voltage] = details.battery_charge_milli_voltage / 1000.f;
        if (details.temperature_celcius > 0 && details.temperature_celcius < 150000)
            s[BattTemp] = details.temperature_celcius / 1000.f;
    }
}
void readMemory(Sample& s) {
    constexpr float MiB = 1048576.f;
    u64 n = 0, t = 0;
    if (R_SUCCEEDED(svcGetInfo(&n, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
        R_SUCCEEDED(svcGetInfo(&t, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) && n <= t && t) {
        s[AppUsed] = n / MiB;
        s[AppTotal] = t / MiB;
    }
    pools = "未获全部内存池数据";
    if (!envIsSyscallHinted(0x6F) || hosversionBefore(5, 0, 0))
        return;
    static const char* poolNames[] = {"应用", "小程序", "系统", "系统共享"};
    u64 used = 0, total = 0;
    string detail;
    for (unsigned i = 0; i < 4; ++i) {
        if (R_FAILED(svcGetSystemInfo(&t, SystemInfoType_TotalPhysicalMemorySize, INVALID_HANDLE, i)) ||
            R_FAILED(svcGetSystemInfo(&n, SystemInfoType_UsedPhysicalMemorySize, INVALID_HANDLE, i)) || n > t)
            return;
        used += n;
        total += t;
        detail += string(poolNames[i]) + "   " + bytes(n) + " / " + bytes(t) + "\n";
    }
    if (total) {
        s[SystemUsed] = used / MiB;
        s[SystemTotal] = total / MiB;
        pools = detail + "剩余   " + bytes(total - used);
    }
}
void sample() {
    Sample s;
    s.stamp = armGetSystemTick();
    s.recorded = std::time(nullptr);
    s.dock = appletGetOperationMode() == AppletOperationMode_Console;
    readLoad(s);
    readBattery(s);
    readMemory(s);
    readTelemetry(s);
    readTemp(TsDeviceCode_LocationExternal, s[Soc]);
    readTemp(TsDeviceCode_LocationInternal, s[Pcb]);
    s32 skin = 0;
    if (tcOk && R_SUCCEEDED(tcGetSkinTemperatureMilliC(&skin)))
        s[Skin] = skin / 1000.f;
    readClock(PcvModuleId_CpuBus, s[Cpu]);
    readClock(PcvModuleId_GPU, s[Gpu]);
    readClock(PcvModuleId_EMC, s[Ram]);
    if (samples.size() >= capacity) {
        if (samples.front().marked)
            --marked;
        samples.pop_front();
    }
    samples.push_back(s);
    dirty = true;
}

string counts() {
    return fmt("共 %u 条   ·   已标记 %u 条", unsigned(samples.size()), marked);
}
void exportFile(bool onlyMarked) {
    if (onlyMarked && !marked) {
        toast("先标记需要保留的读数");
        return;
    }
    busy("正在整理传感器读数");
    string csv = "\xEF\xBB\xBF本地时间,标记,主机模式,供电";
    for (auto& f : fields)
        csv += "," + string(f.name) + " (" + f.unit + ")";
    csv += "\r\n";
    unsigned rows = 0;
    for (const auto& s : samples) {
        if (onlyMarked && !s.marked)
            continue;
        csv += timeLabel(s.recorded, "%Y-%m-%d %H:%M:%S") + "," + (s.marked ? "1" : "0") + "," +
               (s.dock ? "电视" : "掌机") + "," + s.supply;
        for (int i = 0; i < Count; i++) {
            csv += ",";
            if (std::isfinite(s[i]))
                csv += display(i, s[i], false);
        }
        csv += "\r\n";
        ++rows;
    }
    const string root = "sdmc:/config/HarborPerf/logs/" + timeLabel(std::time(nullptr), "%Y%m%d-%H%M%S");
    string path;
    for (int i = 0; i < 1000; i++) {
        auto p = root + fmt("-%03d.csv", i);
        if (!exists(p) && !exists(p + ".tmp") && !exists(p + ".prev")) {
            path = p;
            break;
        }
    }
    if (path.empty() || !writeFile(path, csv) || readFile(path, csv.size()) != csv) {
        alert("未确认导出成功", "检查 SD 卡空间与写入权限。采样仍保留在内存中。");
        return;
    }
    lastExport = path;
    dirty = true;
    alert("已导出并回读校验", fmt("%u 条读数，空白单元格表示未读到数据。\n", rows) + path);
}

void toggle() {
    paused = !paused;
    if (!paused)
        sample();
    dirty = true;
    toast(paused ? "记录已暂停" : "已继续记录");
}
void mark(u64 stamp) {
    for (auto& s : samples)
        if (s.stamp == stamp) {
            s.marked = !s.marked;
            if (s.marked)
                ++marked;
            else
                --marked;
            toast(s.marked ? "已标记这次读数" : "标记已取消");
            dirty = true;
            return;
        }
    toast("这条记录已超出保留范围");
}

string summary(const Sample& s) {
    auto show = [&](int f) { return display(f, s[f]); };
    return "芯片   " + show(Soc) + "      电池   " + show(Charge) + "\nCPU   " + show(CpuLoad) +
           "      GPU   " + show(GpuLoad) + "\n目标频率（MHz）\nCPU   " + display(Cpu, s[Cpu], false) +
           "     GPU   " + display(Gpu, s[Gpu], false) + "\n系统内存   " + show(SystemUsed);
}

vector<float> series(int f, unsigned limit) {
    vector<float> line;
    u64 previous = 0;
    for (auto it = samples.rbegin(); it != samples.rend() && line.size() < limit; ++it) {
        if (!std::isfinite((*it)[f]) || (previous && previous - it->stamp > armGetSystemTickFreq() * 2))
            break;
        line.push_back((*it)[f]);
        previous = it->stamp;
    }
    std::reverse(line.begin(), line.end());
    return line;
}
void dashboard() {
    const auto& s = samples.back();
    auto show = [&](int f) { return display(f, s[f]); };
    const string state = paused ? "已暂停" : "实时";
    const string title = (s.dock ? "电视模式   " : "掌机模式   ") + timeLabel(s.recorded);
    auto& cards = tabs[Dashboard].items;
    cards.clear();
    auto card = [&](string name, string sub, string heading, string detail, int f) {
        cards.push_back({name,
                         sub,
                         state,
                         heading,
                         detail,
                         {paused ? "继续" : "暂停", toggle},
                         {"看趋势", [f] { select(Trends, f); }},
                         {s.marked ? "取消标记" : "标记", [id = s.stamp] { mark(id); }}});
    };
    card("主机概况", title + "   ·   " + s.supply, title,
         summary(s) + "\n\n" + counts() + "\n" + (paused ? "暂停记录中" : "每秒记录一次，退出前可导出"), Soc);
    card("实时负载", "CPU " + show(CpuLoad) + "   ·   GPU " + show(GpuLoad), "可测核心平均负载",
         "处理器   " + show(CpuLoad) + "      图形   " + show(GpuLoad) + "\n内存访问   " + show(RamLoad) +
             "\n核心 0   " + show(Core0) + "       核心 1   " + show(Core1) + "\n核心 2   " + show(Core2) +
             "       核心 3   " + show(Core3) + "\n下图为可测核心平均值（%）",
         CpuLoad);
    card("温度与散热", "芯片 " + show(Soc) + "   ·   机表 " + show(Skin), "芯片温度（°C）",
         "芯片   " + show(Soc) + "      主板   " + show(Pcb) + "\n机表   " + show(Skin) + "      电池   " +
             show(BattTemp) + "\n\n未开放的传感器不计入统计。",
         Soc);
    card("频率对照", "目标   CPU " + show(Cpu) + "   ·   GPU " + show(Gpu), "CPU 目标频率（MHz）",
         "组件           目标（MHz） / 实测（MHz）\nCPU          " + display(Cpu, s[Cpu], false) + "   /   " +
             display(ActualCpu, s[ActualCpu], false) + "\nGPU          " + display(Gpu, s[Gpu], false) +
             "   /   " + display(ActualGpu, s[ActualGpu], false) + "\n内存          " +
             display(Ram, s[Ram], false) + "   /   " + display(ActualRam, s[ActualRam], false) + "\n" +
             report,
         Cpu);
    card("电池与供电", string(s.supply) + "   ·   " + show(Charge), "电池电压（V）",
         "供电   " + string(s.supply) + "      电量   " + show(Charge) + "\n电压   " + show(Voltage) +
             "      温度   " + show(BattTemp) + "\n\n供电类型由系统报告。",
         Voltage);
    const int mem = std::isfinite(s[SystemUsed]) ? SystemUsed : AppUsed;
    card("内存分配", string(fields[mem].name) + "   " + show(mem), "已用内存 / 配额",
         pools + "\n助手进程   " + show(AppUsed) + " / " + show(AppTotal) +
             "\n\n访问负载和容量占用分开统计。",
         mem);
    for (auto pair : {std::pair<int, int>{1, CpuLoad}, {2, Soc}, {3, Cpu}, {4, Voltage}})
        cards[pair.first].graph = series(pair.second, 60);
}
void trends() {
    auto& rows = tabs[Trends].items;
    rows.clear();
    auto limit = windows[windowIndex];
    unsigned total = std::min(limit, unsigned(samples.size()));
    for (int f = 0; f < Count; f++) {
        unsigned valid = 0;
        double sum = 0;
        float lo = 0, hi = 0;
        for (unsigned i = 0; i < total; i++) {
            float n = samples[samples.size() - 1 - i][f];
            if (!std::isfinite(n))
                continue;
            lo = valid ? std::min(lo, n) : n;
            hi = valid ? std::max(hi, n) : n;
            sum += n;
            ++valid;
        }
        auto line = series(f, limit);
        string value = display(f, samples.back()[f]);
        string detail = fmt("最近 %u 条   ·   有效 %u 条", total, valid);
        if (valid)
            detail += "\n当前   " + value + "      平均   " + display(f, float(sum / valid)) + "\n最低   " +
                      display(f, lo) + "      最高   " + display(f, hi) + "\n" +
                      (line.size() > 1 ? fmt("图示最近 %u 条连续读数", unsigned(line.size()))
                                       : string("连续采样两次后绘图"));
        else
            detail += "\n暂无有效读数。可在「数据来源」查看采集条件。";
        rows.push_back({fields[f].name,
                        "最近 " + fmt("%u", limit) + " 条   ·   " + value,
                        valid ? "统计" : "未读取",
                        string(fields[f].name) + "（" + fields[f].unit + "）",
                        detail,
                        {paused ? "继续" : "暂停", toggle},
                        {"换范围",
                         [] {
                             windowIndex = (windowIndex + 1) % std::size(windows);
                             dirty = true;
                         }},
                        {"导出全部", [] { exportFile(false); }},
                        std::move(line)});
    }
}

vector<Sample> view;
void history();
void refreshHistory() {
    view.assign(samples.rbegin(), samples.rend());
    drilling = false;
    history();
    select(History);
}
void history() {
    auto& rows = tabs[History].items;
    rows.clear();
    const Action newest = {"取最新", refreshHistory};
    const Action all = {"导出全部", [] { exportFile(false); }};
    if (drilling) {
        unsigned begin = unsigned(parentRow) * 60;
        for (unsigned i = begin; i < view.size() && i < begin + 60; ++i) {
            const auto& s = view[i];
            string title = timeLabel(s.recorded, "%m-%d  %H:%M:%S");
            rows.push_back(
                {title,
                 "芯片 " + display(Soc, s[Soc]) + "   ·   CPU " + display(CpuLoad, s[CpuLoad]),
                 s.marked ? "已标记" : "",
                 title,
                 summary(s) + "\n\n图形目标频率   " + display(Gpu, s[Gpu]) + "\n供电   " + s.supply,
                 {s.marked ? "取消标记" : "标记",
                  [i] {
                      if (view[i].stamp < samples.front().stamp) {
                          toast("已超出保留范围，请获取最新记录");
                          return;
                      }
                      mark(view[i].stamp);
                      view[i].marked = !view[i].marked;
                      history();
                  }},
                 newest,
                 all});
        }
        return;
    }
    for (unsigned begin = 0; begin < view.size(); begin += 60) {
        unsigned end = std::min(begin + 60, unsigned(view.size())), flags = 0;
        float peak = 0;
        bool valid = false;
        for (unsigned j = begin; j < end; ++j) {
            if (view[j].marked)
                ++flags;
            if (std::isfinite(view[j][Soc])) {
                peak = valid ? std::max(peak, view[j][Soc]) : view[j][Soc];
                valid = true;
            }
        }
        string time = timeLabel(view[end - 1].recorded) + " – " + timeLabel(view[begin].recorded);
        rows.push_back({time,
                        fmt("共 %u 条   ·   已标记 %u 条", end - begin, flags),
                        begin ? "历史" : "最新",
                        "分组回看",
                        timeLabel(view[begin].recorded, "%Y-%m-%d") + "   " + time + "\n芯片最高温   " +
                            display(Soc, valid ? peak : NAN) +
                            "\n\n按 A 逐条查看和标记。\n回看时冻结本页列表，采样状态不变。按 X "
                            "载入最新记录。\n导出全部以当前保留的数据为准。",
                        {"逐条查看",
                         [begin] {
                             parentRow = begin / 60;
                             drilling = true;
                             history();
                             select(History);
                         }},
                        newest,
                        all});
    }
}
void logs() {
    const Action all = {"导出全部", [] { exportFile(false); }};
    const Action flag = {"导出标记", [] { exportFile(true); }};
    const Action pause = {paused ? "继续" : "暂停", toggle};
    tabs[Logs].items = {
        {"导出传感器记录", counts(), "CSV", "保存到 SD 卡",
         "开始   " + timeLabel(samples.front().recorded, "%m-%d %H:%M:%S") + "\n结束   " +
             timeLabel(samples.back().recorded, "%m-%d %H:%M:%S") +
             "\n\n包含时间、标记和各项读数。未采到的项目留空。\n文件按主机时间命名，保留旧文件。\n/config/"
             "HarborPerf/logs/",
         all, flag, pause},
        {"标记的读数",
         fmt("已选 %u 条", marked),
         "CSV",
         "单独导出关注的数据",
         "在实时监控按 Y 标记最新读数，或进入历史回看逐条标记。\n\n导出前先确认数据仍在保留范围内。",
         flag,
         {"回看", [] { select(History); }},
         pause},
        {"记录状态", paused ? "已暂停" : "每秒记录一次", "", "仅在助手打开时记录",
         "保留最近 3600 条，超出后从最早开始移除，包括已标记项。退出后清空内存数据。\n\n" + counts() +
             "\n\n最近一次导出\n" + (lastExport.empty() ? "尚未导出" : lastExport),
         pause, all},
        {"重新开始",
         "清空内存记录，已导出文件保留",
         "",
         "开始新的一组记录",
         "未导出的读数和标记会清空。重置后恢复每秒记录。",
         {"重置",
          [] {
              confirm("重新开始记录？", "将清空内存中的读数和标记，已导出的文件会保留。", "重置", [] {
                  samples.clear();
                  view.clear();
                  marked = 0;
                  paused = false;
                  sample();
                  toast("已开始新一组记录");
              });
          }},
         all}};
}
void sources() {
    auto state = [](bool ok) { return ok ? "可用" : "未连接"; };
    const auto& r = samples.back();
    const u32 v = hosversionGet();
    const string os = v ? fmt("HOS %u.%u.%u", unsigned(HOSVER_MAJOR(v)), unsigned(HOSVER_MINOR(v)),
                              unsigned(HOSVER_MICRO(v)))
                        : "系统版本未知";
    tabs[Sources].items = {
        {"系统与采样",
         os,
         appMode() ? "完整应用" : "小程序",
         "数据范围",
         "此页显示助手前台的系统状态，助手自身也会产生负载。\n\n" + os + "\n" +
             (hosversionIsAtmosphere() ? "大气层环境" : "未识别大气层") +
             "\n不调整频率、电源或风扇。\n未读取的项目不计入统计。",
         {"看概况", [] { select(Dashboard); }}},
        {"核心与图形负载",
         "按系统授予的核心权限采集",
         "",
         "负载与频率分开记录",
         "核心负载由空闲时钟差分计算，只平均可读取的核心。按最近一个采样区间显示。\n\n图形驱动   " +
             string(state(gpuOk)) + "\nGPU 负载由驱动报告。内存负载指控制器访问忙碌程度。",
         {"看负载", [] { select(Dashboard, 1); }}},
        {"频率与内存访问",
         report,
         "只读",
         "频率服务接口",
         "系统目标值   " + string(state(clkOk)) + "\n实测来源   sys-clk\n" + report +
             "\n\n仅在后台支持接口 4 时读取实测频率和内存负载。不会启动服务。",
         {"重新检测",
          [] {
              probeTelemetry();
              dirty = true;
              toast(report);
          }},
         {"看频率", [] { select(Dashboard, 3); }}},
        {"温度、电源与内存",
         std::isfinite(r[SystemUsed]) ? "系统内存池可读" : "仅显示可用内存统计",
         "",
         "系统传感器",
         "芯片和主板   " + string(state(tsOk)) + "\n机表温度   " + state(tcOk) + "\n电源服务   " +
             state(psmOk) + "\n\n服务连接成功后仍可能缺少个别传感器读数。无权限时分开显示进程和系统数据。",
         {"看温度", [] { select(Dashboard, 2); }}}};
}
void render() {
    dashboard();
    trends();
    logs();
    sources();
    dirty = false;
}
} // namespace

namespace app {
void init() {
    ui::tabs = {{"实时监控", {}}, {"趋势统计", {}}, {"历史回看", {}}, {"记录导出", {}}, {"数据来源", {}}};
    psmOk = R_SUCCEEDED(psmInitialize());
    tsOk = hosversionAtLeast(10, 0, 0) && R_SUCCEEDED(tsInitialize());
    tcOk = hosversionAtLeast(5, 0, 0) && R_SUCCEEDED(tcInitialize());
    clkOk = hosversionAtLeast(8, 0, 0) && R_SUCCEEDED(clkrstInitialize());
    nvOk = R_SUCCEEDED(nvInitialize());
    gpuOk = nvOk && R_SUCCEEDED(nvOpen(&gpuFd, "/dev/nvhost-ctrl-gpu"));
    startCores();
    probeTelemetry();
    sample();
    render();
    view.push_back(samples.back());
    history();
}
void tick() {
    if (!paused && armGetSystemTick() - samples.back().stamp >= armGetSystemTickFreq())
        sample();
    if (ui::tab == History && lastPage != History)
        refreshHistory();
    lastPage = ui::tab;
    if (dirty)
        render();
}
bool back() {
    if (ui::tab != History || !drilling)
        return false;
    drilling = false;
    history();
    ui::select(History, parentRow);
    return true;
}
void stop() {
    running = false;
    for (auto& p : probes)
        if (p.active) {
            threadWaitForExit(&p.thread);
            threadClose(&p.thread);
        }
    if (serviceIsActive(&telemetry))
        serviceClose(&telemetry);
    if (gpuOk)
        nvClose(gpuFd);
    if (nvOk)
        nvExit();
    if (clkOk)
        clkrstExit();
    if (tcOk)
        tcExit();
    if (tsOk)
        tsExit();
    if (psmOk)
        psmExit();
}
} // namespace app
