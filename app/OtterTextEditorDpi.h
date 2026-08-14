#pragma once
// ============================================================
//  DpiScale — DPI 缩放单位制
//
//  为什么需要这个文件（读之前先明白，否则很容易改错）：
//
//  Otter 在注册窗口类前调 SetProcessDpiAwarenessContext(
//  PER_MONITOR_AWARE_V2)（OtterWindow.h:1635），渲染目标固定
//  96 DPI —— 1 DIP = 1 物理像素（OtterRenderer.h:137），字号
//  单位也是物理像素（:761）。也就是说 Windows 不做任何位图拉伸，
//  应用拿到的是原始物理像素，**缩放 100% 由应用自己负责**。
//
//  为什么不用 Layer::scale()：
//  scale() 只作用于渲染路径（flush 里传给 push_transform），而
//  事件分发（dispatch_wheel OtterLayer.h:2594、dispatch_mouse_down
//  :2485、dispatch_mouse_move :2432）只做 le.x -= world_tx_，
//  **从不除以 scale**。用它做缩放会让画面放大而所有点击热区停在
//  原位，全应用级别地"看到的和点到的不是一处"。
//
//  所以走缩放单位制：每个长度常量乘一个运行期倍率。
//  倍率 = 用户覆盖值 ?: (窗口 DPI / 96)。
//
//  ── 换算规则（唯一需要判断的地方，改代码时照这张表） ──
//    长度/坐标/字号/圆角/间距  → S()
//    边框/分隔线/1px 发丝      → Spx()   取整保底 1px，否则被抗锯齿糊成灰带
//    比例/alpha/0.5f 之类系数  → 不动
//    Feel:: 全部 15 项（秒）    → 不动    时间不随分辨率变
//    kLineHeightRatio          → 不动    它是比例，字号已经缩过了
//    kFocusDimAmount           → 不动    变暗程度
//    kScrollOffLines           → 不动    行数
//    kWheelLinesPerNotch       → 不动    行数
// ============================================================
#include "OtterTextEditorTheme.h"

#include <Windows.h>

namespace Otter::Text::Theme
{
    // ============================================================
    //  预算好的常用尺寸
    //
    //  高频常量（每帧都要用的布局尺寸）预先乘一次存这里，
    //  省掉每帧几百次乘法。低频的直接调 S() 就行。
    // ============================================================
    struct Metrics
    {
        // ── 外壳布局 ──
        float toolbarHeight   = kToolbarHeight;
        float statusHeight    = kStatusHeight;
        float outlineWidth    = kOutlineWidth;
        float scrollbarWidth  = kScrollbarWidth;

        // ── 查找浮层 ──
        float findBarWidth    = kFindBarWidth;
        float findBarHeight   = kFindBarHeight;
        float findPadX        = kFindPadX;
        float findRowH        = kFindRowH;
        float findInputW      = kFindInputW;

        // ── 正文纸面 ──
        float maxMeasureWidth = kMaxMeasureWidth;
        float pagePadX        = kPagePadX;
        float pagePadY        = kPagePadY;
        float pageRadius      = kPageRadius;
        float paraSpacing     = kParaSpacing;

        // 注意：kLineHeightRatio 故意不在这里 —— 它是比例，永不缩放
    };

    // ============================================================
    //  缩放倍率 —— 全应用唯一真源
    //
    //  单窗口应用，所以用进程级全局。将来若真开第二个窗口，
    //  必须改成每窗口一份，否则两个窗口在不同 DPI 屏上会互相踩
    // ============================================================
    namespace detail
    {
        inline float  g_scale   = 1.f;
        inline Metrics g_metrics;   // 默认成员即 1.0 倍
    }

    inline float scale() { return detail::g_scale; }

    // ── S = Scaled。长度换算，全项目几百处字面量靠它 ──
    inline float S(float px) { return px * detail::g_scale; }

    // 整数版，给 min_size 之类要 int 的 Win32 接口
    inline int Si(float px)
    {
        return static_cast<int>(px * detail::g_scale + 0.5f);
    }

    // ============================================================
    //  Spx —— 发丝线专用
    //
    //  1px 分隔线在 1.25 倍下变成 1.25px，跨越两个像素，D2D 抗锯齿
    //  会把它糊成一条半透明灰带（看起来"脏"）。取整到整像素并保底
    //  1px，边框和分隔线一律走这个而不是 S()
    // ============================================================
    inline float Spx(float px)
    {
        float v = px * detail::g_scale;
        float r = static_cast<float>(static_cast<int>(v + 0.5f));
        return r < 1.f ? 1.f : r;
    }

    inline const Metrics& M() { return detail::g_metrics; }

    // ── 重算预算尺寸 ──
    inline Metrics make_metrics(float s)
    {
        Metrics m;
        m.toolbarHeight   = kToolbarHeight   * s;
        m.statusHeight    = kStatusHeight    * s;
        m.outlineWidth    = kOutlineWidth    * s;
        m.scrollbarWidth  = kScrollbarWidth  * s;

        m.findBarWidth    = kFindBarWidth    * s;
        m.findBarHeight   = kFindBarHeight   * s;
        m.findPadX        = kFindPadX        * s;
        m.findRowH        = kFindRowH        * s;
        m.findInputW      = kFindInputW      * s;

        m.maxMeasureWidth = kMaxMeasureWidth * s;
        m.pagePadX        = kPagePadX        * s;
        m.pagePadY        = kPagePadY        * s;
        m.pageRadius      = kPageRadius      * s;
        m.paraSpacing     = kParaSpacing     * s;
        return m;
    }

    // ── 缩放倍率的上下限 ──
    //  下限 1.0：不做缩小。低 DPI 屏（<96）极少见，缩小只会让
    //  字挤成一团，不如保持原尺寸
    constexpr float kScaleMin = 1.f;
    constexpr float kScaleMax = 4.f;   // 400%，比 Windows 面板上限还宽一档

    inline void set_scale(float s)
    {
        if (s < kScaleMin) s = kScaleMin;
        if (s > kScaleMax) s = kScaleMax;
        detail::g_scale   = s;
        detail::g_metrics = make_metrics(s);
    }

    // ============================================================
    //  查询系统 DPI
    //
    //  GetDpiForWindow 是 Win10 1607+ 的符号，直接调会让程序在更老
    //  的系统上加载失败，所以动态取（探针 tests/test_dpi_probe.cpp
    //  已经验证过这个写法）。取不到就退回 GDI 的 LOGPIXELSX ——
    //  进程已经是 PER_MONITOR_AWARE_V2，GDI 也会报真实 DPI
    // ============================================================
    inline float dpi_scale_of_window(HWND hwnd)
    {
        if (!hwnd) return 1.f;

        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        if (u32) {
            GetDpiForWindowFn fn = reinterpret_cast<GetDpiForWindowFn>(
                GetProcAddress(u32, "GetDpiForWindow"));
            if (fn) {
                UINT dpi = fn(hwnd);
                if (dpi > 0u) return static_cast<float>(dpi) / 96.f;
            }
        }

        HDC dc = GetDC(hwnd);
        if (!dc) return 1.f;
        int lpx = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(hwnd, dc);
        return lpx > 0 ? static_cast<float>(lpx) / 96.f : 1.f;
    }

    // 从 WM_DPICHANGED 的 wParam 取（LOWORD 是 X 轴 DPI）
    inline float dpi_scale_of_wparam(WPARAM wp)
    {
        UINT dpi = LOWORD(wp);
        return dpi > 0u ? static_cast<float>(dpi) / 96.f : 1.f;
    }

    // ============================================================
    //  用户覆盖
    //
    //  0 = 跟随系统，其余是锁定的百分比。生效倍率：
    //      有覆盖 → 覆盖值 / 100
    //      无覆盖 → 系统 DPI / 96
    //  用户已确认的两个算例（实现完必须对得上）：
    //    125% 跟随系统       → 工具栏 46→57.5px，正文 18→22.5px
    //    200% 屏 + 锁 150%   → 工具栏 46→69px，  正文 18→27px
    // ============================================================
    constexpr int kScaleFollowSystem = 0;

    // 设置面板里可选的档位
    constexpr int kScaleChoices[] = { 0, 100, 125, 150, 175, 200 };
    constexpr int kScaleChoiceCount =
        static_cast<int>(sizeof(kScaleChoices) / sizeof(kScaleChoices[0]));

    inline float effective_scale(int overridePercent, float systemScale)
    {
        if (overridePercent == kScaleFollowSystem) return systemScale;
        return static_cast<float>(overridePercent) / 100.f;
    }

    // 覆盖 + 系统值 一次算完并生效
    inline void apply_scale(int overridePercent, float systemScale)
    {
        set_scale(effective_scale(overridePercent, systemScale));
    }
}
