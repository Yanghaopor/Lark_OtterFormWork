// ============================================================
//  android_main.cpp —— 日历行程 App(安卓 NativeActivity 入口)
// ============================================================
// 用 Otter 框架 + ES 文字渲染实现的月历：
//   - 显示当前年月、星期表头、日期网格
//   - 高亮今天、点选某天
//   - 有行程的日期显示圆点标记，点击日期查看/添加行程
//   - 上/下月切换
// 行程持久化到 app 私有目录。
// ============================================================

#include "OtterWindowFactory.h"
#include "CalendarApp.h"

#include <android_native_app_glue.h>
#include <ctime>
#include <string>

using namespace Otter;
using namespace OtterCal;

namespace
{
    // 取今天的年月日(本地时间)
    void today(int& y, int& m, int& d)
    {
        std::time_t t = std::time(nullptr);
        std::tm lt{};
#if defined(_WIN32)
        localtime_s(&lt, &t);
#else
        localtime_r(&t, &lt);
#endif
        y = lt.tm_year + 1900;
        m = lt.tm_mon + 1;
        d = lt.tm_mday;
    }

    const char* kWeekdays[7] = { "日", "一", "二", "三", "四", "五", "六" };
    const char* kMonths[12] = { "1月","2月","3月","4月","5月","6月",
                                "7月","8月","9月","10月","11月","12月" };
}

void android_main(struct android_app* app)
{
    auto win = Otter::create_android_window(app);
    win->set_clear_color(Color::from_rgb_hex(0x14161c));

    // ── 行程存储(app 私有目录)──────────────────────────────
    static ScheduleStore store;
    if (app->activity && app->activity->internalDataPath)
        store.set_path(std::string(app->activity->internalDataPath) + "/schedules.txt");
    store.load();

    // ── 视图状态 ────────────────────────────────────────────
    static int ty, tm, td;
    today(ty, tm, td);
    static int view_y = ty;     // 当前显示的年
    static int view_m = tm;     // 当前显示的月
    static int sel_d = td;      // 选中的日(默认今天)

    Layer& root = win->canvas();

    // 上一月 / 下一月 命中区(顶部左右角)
    root.on_render([win = win.get()](PaintChain& c, float) -> bool
    {
        const float W = static_cast<float>(win->width());
        const float H = static_cast<float>(win->height());

        // 颜色
        const Color kText   = Color::from_rgb_hex(0xEAF3FF);
        const Color kDim    = Color::from_rgb_hex(0x8595AC);
        const Color kAccent = Color::from_rgb_hex(0x3B82F6);
        const Color kToday  = Color::from_rgb_hex(0x39D0FF);
        const Color kCard   = Color::from_rgb_hex(0x1E2430);
        const Color kSel    = Color::from_rgb_hex(0x2A3346);

        // ── 顶部标题栏 ──────────────────────────────────────
        TextStyle title;
        title.font_size = 48.f;
        title.color = kText;
        title.h_align = TextStyle::HAlign::Center;
        title.v_align = TextStyle::VAlign::Middle;
        std::string head = std::to_string(view_y) + " 年 " + kMonths[view_m - 1];
        c.text(head, 0, 60, W, 70, title);

        // 上/下月箭头
        TextStyle arrow;
        arrow.font_size = 44.f;
        arrow.color = kAccent;
        arrow.h_align = TextStyle::HAlign::Center;
        arrow.v_align = TextStyle::VAlign::Middle;
        c.text(std::string("<"), 40, 60, 80, 70, arrow);
        c.text(std::string(">"), W - 120, 60, 80, 70, arrow);

        // ── 星期表头 ────────────────────────────────────────
        const float grid_top = 180.f;
        const float cell_w = W / 7.f;
        const float cell_h = (H - grid_top - 40.f) / 7.f;  // 1 行表头 + 6 行日期

        TextStyle wd;
        wd.font_size = 30.f;
        wd.h_align = TextStyle::HAlign::Center;
        wd.v_align = TextStyle::VAlign::Middle;
        for (int i = 0; i < 7; ++i)
        {
            wd.color = (i == 0 || i == 6) ? kAccent : kDim;
            c.text(std::string(kWeekdays[i]), i * cell_w, grid_top, cell_w, 40.f, wd);
        }

        // ── 日期网格 ────────────────────────────────────────
        const int fw = first_weekday(view_y, view_m);
        const int dim = days_in_month(view_y, view_m);
        const float days_top = grid_top + 50.f;

        TextStyle dayst;
        dayst.font_size = 34.f;
        dayst.h_align = TextStyle::HAlign::Center;
        dayst.v_align = TextStyle::VAlign::Middle;

        for (int day = 1; day <= dim; ++day)
        {
            int idx = fw + day - 1;
            int row = idx / 7;
            int col = idx % 7;
            float cx = col * cell_w;
            float cy = days_top + row * cell_h;

            bool is_today = (view_y == ty && view_m == tm && day == td);
            bool is_sel   = (day == sel_d);
            int key = date_key(view_y, view_m, day);

            // 选中底色 / 今天圈
            if (is_sel)
                c.fill_round_rect(cx + cell_w*0.12f, cy + cell_h*0.08f,
                                  cell_w*0.76f, cell_h*0.76f,
                                  cell_h*0.38f, kSel);
            if (is_today)
                c.fill_round_rect(cx + cell_w*0.12f, cy + cell_h*0.08f,
                                  cell_w*0.76f, cell_h*0.76f,
                                  cell_h*0.38f, Color{kToday.r,kToday.g,kToday.b,0.20f});

            // 日期数字
            if (is_today)       dayst.color = kToday;
            else if (col==0||col==6) dayst.color = kAccent;
            else                dayst.color = kText;
            c.text(std::to_string(day), cx, cy, cell_w, cell_h * 0.66f, dayst);

            // 行程标记圆点
            if (store.has(key))
            {
                float dotx = cx + cell_w * 0.5f;
                float doty = cy + cell_h * 0.74f;
                c.fill_round_rect(dotx - 5, doty - 5, 10, 10, 5, kAccent);
            }
        }

        // ── 底部：选中日的行程列表 ──────────────────────────
        const float panel_y = H - 0.f;  // 列表画在网格区内，见下
        int selkey = date_key(view_y, view_m, sel_d);
        const std::vector<std::string>* items = store.get(selkey);
        TextStyle info;
        info.font_size = 28.f;
        info.color = kDim;
        info.h_align = TextStyle::HAlign::Center;
        std::string tip = std::to_string(sel_d) + " 日：";
        if (items && !items->empty())
            tip += std::to_string(items->size()) + " 条行程";
        else
            tip += "点按日期添加行程";
        c.text(tip, 0, H - 60, W, 40, info);

        return true;
    });

    // ── 触摸：切换月份 / 选中日期 ────────────────────────────
    root.on_mouse_down([win = win.get()](const MouseEvent& e) -> bool
    {
        const float W = static_cast<float>(win->width());
        const float H = static_cast<float>(win->height());

        // 顶部箭头区(与渲染几何一致)
        if (e.y >= 60.f && e.y <= 130.f)
        {
            if (e.x <= 120.f)            // 上一月
            {
                if (--view_m < 1) { view_m = 12; --view_y; }
                sel_d = 1;
                return true;
            }
            if (e.x >= W - 120.f)        // 下一月
            {
                if (++view_m > 12) { view_m = 1; ++view_y; }
                sel_d = 1;
                return true;
            }
        }

        // 日期网格命中
        const float grid_top = 180.f;
        const float cell_w = W / 7.f;
        const float cell_h = (H - grid_top - 40.f) / 7.f;
        const float days_top = grid_top + 50.f;
        if (e.y >= days_top)
        {
            int col = static_cast<int>(e.x / cell_w);
            int row = static_cast<int>((e.y - days_top) / cell_h);
            if (col >= 0 && col < 7 && row >= 0 && row < 6)
            {
                int fw = first_weekday(view_y, view_m);
                int dim = days_in_month(view_y, view_m);
                int day = row * 7 + col - fw + 1;
                if (day >= 1 && day <= dim)
                {
                    sel_d = day;
                    return true;
                }
            }
        }
        return false;
    });

    win->run();
}
