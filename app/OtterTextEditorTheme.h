#pragma once
// ============================================================
//  EditorTheme — 编辑器配色与排版常量
//
//  延续登录界面的浅灰 Mac 风格，正文区略微偏暖以便长时间阅读。
//  颜色一律用 constexpr uint32_t 十六进制，取用时经
//  Otter::Color::from_rgb_hex(hex[, alpha]) 转换。
// ============================================================
#include <cstdint>

namespace Otter::Text::Theme
{
    // ── 布局尺寸 ──
    constexpr float kToolbarHeight   = 46.f;   // 工具栏高度
    constexpr float kStatusHeight    = 30.f;   // 状态栏高度
    constexpr float kOutlineWidth    = 250.f;  // 大纲侧栏宽度
    constexpr float kScrollbarWidth  = 10.f;   // 自绘滚动条宽度
    // 查找浮层：两行布局（第 1 行查找 + 导航，第 2 行替换 + 替换按钮）。
    // 挤成一行会让"N处匹配"压在输入框上、替换按钮溢出浮层右边
    constexpr float kFindBarWidth    = 468.f;  // 查找替换浮层宽度
    constexpr float kFindBarHeight   = 88.f;   // 查找替换浮层高度
    constexpr float kFindPadX        = 14.f;   // 浮层左右内边距
    constexpr float kFindRowH        = 28.f;   // 输入框 / 按钮行高
    constexpr float kFindInputW      = 232.f;  // 输入框宽度

    // 正文排版：限制单行宽度，超过就左右留白（长行不利于阅读）
    constexpr float kMaxMeasureWidth = 760.f;  // 正文最大排版宽度
    constexpr float kPagePadX        = 56.f;   // 纸面左右内边距
    constexpr float kPagePadY        = 44.f;   // 纸面上下内边距
    constexpr float kPageRadius      = 10.f;   // 纸面圆角

    // ── 正文字体 ──
    constexpr float kFontSizeDefault = 18.f;
    constexpr float kFontSizeMin     = 12.f;
    constexpr float kFontSizeMax     = 40.f;
    constexpr float kLineHeightRatio = 1.85f;  // 行高 = 字号 × 此比例（写作偏宽松）
    constexpr float kParaSpacing     = 6.f;    // 段间额外间距

    // ── 浅色主题 ──
    namespace Light
    {
        constexpr uint32_t kWindowBg      = 0xECECEC;  // 窗口底色
        constexpr uint32_t kPageBg        = 0xFCFBF7;  // 纸面（偏米白，护眼）
        constexpr uint32_t kPageShadow    = 0x000000;
        constexpr uint32_t kText          = 0x2B2B2B;  // 正文
        constexpr uint32_t kTextDim       = 0x9A9A9A;  // 专注模式下变暗的正文
        constexpr uint32_t kCaret         = 0x2B6FD4;  // 光标
        constexpr uint32_t kSelection     = 0x8AB8E8;  // 选区底色
        constexpr uint32_t kCurrentLine   = 0xF0EDE4;  // 当前段落底色
        constexpr uint32_t kFindHighlight = 0xFFE28A;  // 查找匹配高亮
        constexpr uint32_t kFindCurrent   = 0xFFA940;  // 当前匹配高亮

        constexpr uint32_t kToolbarBg     = 0xE8E8E8;
        constexpr uint32_t kStatusBg      = 0xE4E4E4;
        constexpr uint32_t kOutlineBg     = 0xF2F1EE;
        constexpr uint32_t kSeparator     = 0xD2D2D2;
        constexpr uint32_t kIcon          = 0x5A5A5A;
        constexpr uint32_t kIconHover     = 0x1F1F1F;
        constexpr uint32_t kBtnHoverBg    = 0xD8D8D8;
        constexpr uint32_t kBtnActiveBg   = 0xC8DCF0;  // 开关类按钮激活底色
        constexpr uint32_t kStatusText    = 0x6A6A6A;
        constexpr uint32_t kAccent        = 0x2B6FD4;  // 强调色（进度条等）
        constexpr uint32_t kScrollThumb   = 0x9A9A9A;
        constexpr uint32_t kOutlineActive = 0xDCE8F6;
    }

    // ── 深色主题（备选，Phase 3 接入切换） ──
    namespace Dark
    {
        constexpr uint32_t kWindowBg      = 0x1E1E20;
        constexpr uint32_t kPageBg        = 0x252528;
        constexpr uint32_t kPageShadow    = 0x000000;
        constexpr uint32_t kText          = 0xD8D6D0;
        constexpr uint32_t kTextDim       = 0x5E5C58;
        constexpr uint32_t kCaret         = 0x6AA8F0;
        constexpr uint32_t kSelection     = 0x33517A;
        constexpr uint32_t kCurrentLine   = 0x2C2C30;
        constexpr uint32_t kFindHighlight = 0x6E5A20;
        constexpr uint32_t kFindCurrent   = 0xB07820;

        constexpr uint32_t kToolbarBg     = 0x2A2A2D;
        constexpr uint32_t kStatusBg      = 0x232326;
        constexpr uint32_t kOutlineBg     = 0x222225;
        constexpr uint32_t kSeparator     = 0x3A3A3E;
        constexpr uint32_t kIcon          = 0x9A9A9A;
        constexpr uint32_t kIconHover     = 0xE8E8E8;
        constexpr uint32_t kBtnHoverBg    = 0x38383C;
        constexpr uint32_t kBtnActiveBg   = 0x2E4664;
        constexpr uint32_t kStatusText    = 0x8A8A8A;
        constexpr uint32_t kAccent        = 0x6AA8F0;
        constexpr uint32_t kScrollThumb   = 0x6A6A6A;
        constexpr uint32_t kOutlineActive = 0x30455E;
    }

    // ============================================================
    //  运行时调色板 —— 支持浅色/深色切换
    // ============================================================
    struct Palette
    {
        uint32_t windowBg      = Light::kWindowBg;
        uint32_t pageBg        = Light::kPageBg;
        uint32_t pageShadow    = Light::kPageShadow;
        uint32_t text          = Light::kText;
        uint32_t textDim       = Light::kTextDim;
        uint32_t caret         = Light::kCaret;
        uint32_t selection     = Light::kSelection;
        uint32_t currentLine   = Light::kCurrentLine;
        uint32_t findHighlight = Light::kFindHighlight;
        uint32_t findCurrent   = Light::kFindCurrent;
        uint32_t toolbarBg     = Light::kToolbarBg;
        uint32_t statusBg      = Light::kStatusBg;
        uint32_t outlineBg     = Light::kOutlineBg;
        uint32_t separator     = Light::kSeparator;
        uint32_t icon          = Light::kIcon;
        uint32_t iconHover     = Light::kIconHover;
        uint32_t btnHoverBg    = Light::kBtnHoverBg;
        uint32_t btnActiveBg   = Light::kBtnActiveBg;
        uint32_t statusText    = Light::kStatusText;
        uint32_t accent        = Light::kAccent;
        uint32_t scrollThumb   = Light::kScrollThumb;
        uint32_t outlineActive = Light::kOutlineActive;
        bool     isDark        = false;
    };

    inline Palette make_light()
    {
        Palette p;   // 默认成员即浅色
        return p;
    }

    inline Palette make_dark()
    {
        Palette p;
        p.windowBg      = Dark::kWindowBg;
        p.pageBg        = Dark::kPageBg;
        p.pageShadow    = Dark::kPageShadow;
        p.text          = Dark::kText;
        p.textDim       = Dark::kTextDim;
        p.caret         = Dark::kCaret;
        p.selection     = Dark::kSelection;
        p.currentLine   = Dark::kCurrentLine;
        p.findHighlight = Dark::kFindHighlight;
        p.findCurrent   = Dark::kFindCurrent;
        p.toolbarBg     = Dark::kToolbarBg;
        p.statusBg      = Dark::kStatusBg;
        p.outlineBg     = Dark::kOutlineBg;
        p.separator     = Dark::kSeparator;
        p.icon          = Dark::kIcon;
        p.iconHover     = Dark::kIconHover;
        p.btnHoverBg    = Dark::kBtnHoverBg;
        p.btnActiveBg   = Dark::kBtnActiveBg;
        p.statusText    = Dark::kStatusText;
        p.accent        = Dark::kAccent;
        p.scrollThumb   = Dark::kScrollThumb;
        p.outlineActive = Dark::kOutlineActive;
        p.isDark        = true;
        return p;
    }

    // ============================================================
    //  手感参数（毫秒/秒，与计划书一致）
    // ============================================================
    namespace Feel
    {
        constexpr float kCaretBlinkPeriod  = 1.06f;  // 光标闪烁周期（秒）
        constexpr float kCaretIdleDelay    = 0.5f;   // 停手多久后恢复闪烁
        constexpr float kCaretMoveNav      = 0.09f;  // 方向键导航时光标移动时长
        constexpr float kCaretMoveClick    = 0.12f;  // 鼠标点击时光标移动时长
        constexpr float kScrollLerpRate    = 14.f;   // 平滑滚动指数逼近速率
        constexpr float kScrollOffLines    = 3.f;    // 光标距视口边缘保留行数
        constexpr float kTypewriterAnchor  = 0.42f;  // 打字机模式光标锁定位置（视口高度比例）
        constexpr float kScrollbarFadeIn   = 0.12f;
        constexpr float kScrollbarHold     = 0.9f;
        constexpr float kScrollbarFadeOut  = 0.35f;
        constexpr float kFocusDimRamp      = 0.22f;  // 专注模式变暗过渡
        constexpr float kHoverRamp         = 0.14f;  // 悬停过渡
        constexpr float kFocusDimAmount    = 0.72f;  // 专注模式非当前段落的变暗程度
        constexpr float kWheelLinesPerNotch = 3.f;   // 每格滚轮滚动行数
        constexpr float kAutosaveInterval  = 30.f;   // 自动保存间隔（秒）
    }
}
