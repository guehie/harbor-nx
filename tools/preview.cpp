#define HARBOR_PREVIEW
#include "../src/ui.cpp"
#include <fstream>
#include <cstdarg>
namespace ui {
bool appMode() {
    return true;
}
bool quit = false;
string fmt(const char* f, ...) {
    va_list a;
    va_start(a, f);
    char buf[500]{};
    vsnprintf(buf, sizeof buf, f, a);
    va_end(a);
    return buf;
}
} // namespace ui
using namespace ui;
void renderPpm(string name) {
    std::ofstream f(name + ".ppm", std::ios::binary);
    f << "P6\n1280 720\n255\n";
    for (int i = 0; i < 1280 * 720; i++)
        f.write((char*)&pixels[i], 3);
}
int main() {
    static uint32_t buf[1280 * 720];
    pixels = buf;
    stride = 1280;
    std::ifstream font("/System/Library/Fonts/STHeiti Medium.ttc", std::ios::binary);
    vector<unsigned char> raw((std::istreambuf_iterator<char>(font)), {});
    if (!stbtt_InitFont(&fonts[0], raw.data(), stbtt_GetFontOffsetForIndex(raw.data(), 0)))
        return 2;
    fontCount = 1;
    const char* artwork[] = {"Apps", "Games", "Perf", "Media", "Sports"};
    std::ifstream art(string("assets/Harbor") + artwork[MODULE] + ".rgba", std::ios::binary);
    if (!art.read((char*)harborBanner, sizeof harborBanner))
        return 3;
    tabs = {{"本机软件", {}}, {"检查更新", {}}, {"文件", {}}, {"连接传输", {}}, {"程序备份", {}}};
    Fn no = [] {};
    if (MODULE == 0) {
        tabs[3].items = {{"USB 文件传输",
                          "MTP   ·   /Transfer",
                          "已停止",
                          "USB 文件传输",
                          "电脑端选择 Harbor Transfer。只共享 "
                          "/Transfer，可从电脑取出文件或传入新文件，拒绝删除和覆盖。\n\n本次已接收 0 "
                          "个文件。\n传输完毕请先断开电脑端连接，再停止 USB。",
                          {"开启 USB", no},
                          {"传输目录", no}},
                         {"局域网传输", "浏览器上传与下载", "已关闭"},
                         {"传输目录", "/Transfer", "收件箱"}};
        select(3);
    } else if (MODULE == 1) {
        tabs = {{"游戏库", {}}, {"存档", {}}, {"模组", {}}, {"玩家", {}}, {"统计", {}}};
        tabs[1].items = {{"海岛漫游", "2 份本机存档  ·  2 份快照", "全部"},
                         {"小海",
                          "海岛漫游  ·  32.0 MiB",
                          "本机存档",
                          "备份存档",
                          "海岛漫游\n小海   槽位 0\n系统分配  32.0 MiB\n存档 ID  "
                          "0000000000000001\n可先查看真实文件。每次备份创建独立快照，完成后自动回读核对。",
                          {"新建备份", no},
                          {"文件列表", no},
                          {"切换玩家", no}},
                         {"阿宁", "海岛漫游  ·  32.0 MiB", "本机存档"},
                         {"2026-12-04 18:35", "快照 · 小海", "校验通过"},
                         {"2026-11-26 12:01", "快照 · 小海", "待校验"}};
        select(1, 1);
    } else if (MODULE == 2) {
        tabs = {{"实时监控", {}}, {"趋势统计", {}}, {"历史回看", {}}, {"记录导出", {}}, {"数据来源", {}}};
        tabs[1].items = {
            {"芯片温度",
             "最近 60 条   ·   39.8 °C",
             "统计",
             "芯片温度（°C）",
             "最近 24 条   ·   有效 24 条\n当前   39.8 °C      平均   38.8 °C\n最低   37.2 °C      最高   "
             "40.1 °C\n图示最近 24 条连续读数",
             {"暂停", no},
             {"换范围", no},
             {"导出全部", no},
             {37.2f, 37.5f, 37.5f, 37.6f, 37.8f, 38.1f, 38.5f, 38.6f, 38.4f, 38.3f, 38.6f, 38.8f,
              39.1f, 39.4f, 39.3f, 39.2f, 39.4f, 39.6f, 39.8f, 40.0f, 40.1f, 39.9f, 39.7f, 39.8f}},
            {"主板温度", "最近 60 条   ·   34.2 °C", "统计"},
            {"机表温度", "最近 60 条   ·   32.4 °C", "统计"},
            {"电池温度", "最近 60 条   ·   31.8 °C", "统计"},
            {"电量", "最近 60 条   ·   84%", "统计"},
            {"电池电压", "最近 60 条   ·   3.975 V", "统计"}};
        select(1);
    } else if (MODULE == 3) {
        tabs = {{"媒体库", {}},   {"播放列表", {}}, {"我的收藏", {}},
                {"最近播放", {}}, {"局域网", {}},   {"B 站", {}}};
        tabs[0].items = {
            {"旅途", "1 个文件夹  ·  2 首音乐  ·  2 个视频", "目录"},
            {"海边", "sdmc:/旅途", "文件夹"},
            {"01 远行.flac", "21.7 MiB", "音乐"},
            {"02 山野.wav", "29.5 MiB", "音乐"},
            {"落日延时.mp4",
             "152.0 MiB  ·  续播 01:21",
             "视频",
             "落日延时.mp4",
             "152.0 MiB  ·  续播 01:21\nsdmc:/旅途/落日延时.mp4\n\nA 暂停或继续，L / R 切换媒体。ZL / ZR "
             "跳转 10 秒，触摸进度条定位。视频按 Y 或点画面切换全屏。B 保存进度并返回，－ 查看按键。",
             {"续播", no},
             {"收藏", no},
             {"加入列表", no}},
            {"沿海公路.mkv", "93.2 MiB", "视频"}};
        select(0, 4);
        tabs[5].items = {{"哔哩哔哩",
                          "输入 BV 号或完整视频链接",
                          "B 站",
                          "选择想看的视频",
                          "A 输入 BV 号或带分 P 的网址。\nX 浏览「入站必刷」，Y "
                          "在官网搜索。\n\n内置播放器支持公开 MP4。\n本机收藏  3 项",
                          {"输入 BV", no},
                          {"入站必刷", no},
                          {"网页搜索", no}},
                         {"球场边的第一排", "周末比赛日    12:02", "已收藏"},
                         {"海边骑行日记", "沿海旅行    08:20", "已收藏"},
                         {"用相机记录一场日落", "镜头笔记    05:32", "已收藏"}};
    } else {
        tabs = {{"直播", {}}, {"赛程", {}}, {"收藏", {}}, {"回看", {}}, {"片源", {}}};
        tabs[0].items = {{"海星体育",
                          "足球  ·  篮球  ·  直播间",
                          "在线",
                          "选一场直播",
                          "按 A 查看足球直播，X 查看篮球直播。\n已有房间号或分享链接时，按 Y "
                          "进入。\n\n选中直播间后按 X 收藏，下次可以直接进房间。",
                          {"足球直播", no},
                          {"篮球直播", no},
                          {"输入房间", no}},
                         {"周末联赛", "海星体育  ·  网页房间", "已收藏"},
                         {"社区杯直播", "HTTPS", "频道"},
                         {"校园篮球赛", "局域网 MP4", "频道"}};
        tabs[1].items = {
            {"足球热门赛程", "第 1 页    ·    4 项", "海星"},
            {"海湾联  VS  远航",
             "周六  19:30   城市联赛",
             "下半场",
             "海湾联  VS  远航",
             "周六  19:30   城市联赛\n下半场\n\n选中对阵后按 A 查找已开播的房间。比赛开始前可能没有直播。",
             {"找直播", no},
             {"刷新", no},
             {"网页赛程", no}},
            {"北城  VS  林原", "周六  20:00   城市联赛", "上半场"},
            {"蓝港  VS  新桥", "周日  15:30   周末杯", "未开赛"},
            {"南岸  VS  东山", "周日  18:00   周末杯", "未开赛"}};
        select(0);
    }
    auto demo = [&](string path) {
        draw();
        box(606, 29, 120, 34, border, 9);
        label(612, 37, 108, "示例数据", 17, white, true);
        renderPpm(".build/" + path);
    };
    demo("screen" + std::to_string(MODULE));
    if (MODULE == 0) {
        help();
        demo("keys");
    }
#if MODULE == 3
    select(5);
    demo("bili");
    playback("1 / 4   01 远行.flac", 73., 192., false, no, no, no, no, [](double) {});
    demo("player");
#elif MODULE == 4
    select(1, 1);
    demo("fixtures");
#endif
}
