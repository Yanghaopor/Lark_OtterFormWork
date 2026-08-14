#pragma once
// ============================================================
//  DocumentEditor — 正文视图：渲染 + 键鼠输入 + 手感动画
//
//  设计要点：
//   1. 图层在构造时一次建好，on_render 里只画不建（框架铁律）
//   2. 只测量、只绘制【可见视觉行】，与文档规模解耦
//   3. 键盘走 set_keyboard_target 的原生 4 参重载 —— Otter::Key
//      没有 Home/End/Delete/PageUp/PageDown 与修饰键
//   4. 滚动自己管（不用 Layer::enable_scroll），因为框架的
//      scroll_to/scroll_by 不做钳制，且打字机模式需要精确控制
// ============================================================
#include <OtterWindow.h>
#include <OtterWidget.h>
#include <Windows.h>

#include "OtterTextDocument.h"
#include "OtterTextLayout.h"
#include "OtterTextEditorTheme.h"
#include "OtterTextEditorDpi.h"
#include "OtterTextInput.h"

#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <functional>
#include <cmath>
#include <cwchar>

namespace Otter::Text
{

class DocumentEditor;

// Window callbacks can outlive a focus transition. The bridge makes an
// already-destroyed editor inert without retaining it through the window.
struct DocumentEditorImeBridge
{
    DocumentEditor* editor = nullptr;
};

// ============================================================
//  视图状态
// ============================================================
struct DocumentEditorState
{
    // ── 滚动 ──
    float scrollY       = 0.f;   // 当前滚动位置（像素，平滑逼近 target）
    float scrollTargetY = 0.f;   // 目标滚动位置

    // ── 光标动画 ──
    float caretX        = 0.f;   // 当前绘制位置（平滑逼近 target）
    float caretY        = 0.f;
    float caretTargetX  = 0.f;
    float caretTargetY  = 0.f;
    float caretAnimTime = 0.f;   // 本次移动已进行的时长
    float caretAnimDur  = 0.f;   // 本次移动总时长（0 = 瞬移）
    float caretFromX    = 0.f;
    float caretFromY    = 0.f;
    float blinkTimer    = 0.f;
    float idleTimer     = 0.f;   // 距上次输入的时间
    bool  caretInit     = false;

    // ── 选区拖动 ──
    bool  dragging      = false;
    Pos   dragAnchor;

    // ── 上下移动时保持的目标 x ──
    float desiredX      = 0.f;
    bool  desiredXValid = false;

    // ── 滚动条 ──
    float scrollbarAlpha    = 0.f;
    float scrollbarHoldTime = 0.f;
    bool  scrollbarHover    = false;
    bool  scrollbarDragging = false;
    float scrollbarDragOffY = 0.f;

    // ── 焦点 ──
    bool focused = false;

    // ── 模式 ──
    bool focusMode      = false;   // 专注模式：非当前段落变暗
    bool typewriterMode = false;   // 打字机模式：光标锁定视口中部
    float focusDim      = 0.f;     // 专注模式变暗程度（平滑过渡）

    // ── 查找 ──
    bool               findActive = false;
    std::wstring       findNeedle;
    std::vector<Range> findHits;
    int                findCurrent = -1;
    bool               findCaseSensitive = false;

    // ============================================================
    //  IME 内联预编辑
    //
    //  组字串**不进 TextDocument** —— 它还没上屏，进文档就会被撤销栈
    //  记一笔、被字数统计算进去、被查找匹配到，全是错的。只在光标处
    //  画一层，上屏时才走 insert_text
    // ============================================================
    std::wstring imePreedit;         // 当前组字串（空 = 没在组字）
    int          imeCaret       = 0; // 串内光标（字符偏移）
    int          imeTargetBegin = 0; // 正在转换的那一节，画得更重
    int          imeTargetEnd   = 0;

    bool composing() const { return !imePreedit.empty(); }
};

// ============================================================
//  编辑器视图
// ============================================================
class DocumentEditor
{
public:
    DocumentEditor(Otter::otterwindow* win, Otter::Layer* parent, TextDocument* doc)
        : win_(win), doc_(doc)
    {
        vs_ = std::make_shared<DocumentEditorState>();
        imeBridge_ = std::make_shared<DocumentEditorImeBridge>();
        imeBridge_->editor = this;
        pal_ = Theme::make_light();

        layout_.attach(win, doc);
        layout_.set_font_family_only(L"Microsoft YaHei");

        // IDC_* 是整数资源 ID，宏展开成 LPSTR，要显式转成宽字符版
        beamCursor_  = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_IBEAM));
        arrowCursor_ = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        // 类光标清空推迟到 take_cursor_ownership()（编辑器真正显示时）：
        // 清空后系统不再自动恢复光标，谁清空谁就得负责每次 SetCursor。
        // 构造期就清会让登录界面没人管光标，停在启动时的忙等转圈上

        // ── 正文视口图层 ──
        page_ = parent->creat("editor_page");
        page_->clip_content(true)
              .auto_hit_area(true);

        // 必须在 page_ 建好之后 —— apply_metrics 内部要重算 set_bounds，
        // 而 set_bounds 会写 page_ 的 layer_bounds
        apply_metrics();   // 按当前 DPI 倍率把基准字号换成物理像素

        bind_render();
        bind_mouse();
    }

    ~DocumentEditor()
    {
        if (imeBridge_)
            imeBridge_->editor = nullptr;
    }

    // ============================================================
    //  接管鼠标指针 —— 编辑器显示时才调
    //
    //  框架窗口类硬编码 IDC_ARROW（OtterWindow.h:1641），类光标非空时
    //  系统每次 WM_SETCURSOR 都会重置回箭头，SetCursor 立刻被冲掉。
    //  清空类光标是唯一办法，代价是此后光标完全由我们负责 ——
    //  所以只在编辑器可见时接管，登录界面留给系统默认箭头
    // ============================================================
    void take_cursor_ownership()
    {
        if (cursorOwned_) return;
        if (!win_ || !win_->hwnd()) return;
        SetClassLongPtrW(win_->hwnd(), GCLP_HCURSOR, 0);
        cursorOwned_ = true;
        SetCursor(arrowCursor_);   // 先给个确定状态，避免沿用上一个（可能是转圈）
    }

    // ── 几何 ──
    void set_bounds(float x, float y, float w, float h)
    {
        boundsX_ = x;
        boundsY_ = y;
        boundsW_ = w;
        boundsH_ = h;

        page_->layer_bounds(0.f, 0.f, w, h)
              .hit_area(0.f, 0.f, w, h);
        page_->translate(x, y);

        // 正文排版宽度：受最大宽度限制，居中留白
        float avail = w - Theme::M().pagePadX * 2.f;
        float maxW  = Theme::S(userPageWidth_);
        float mw = avail < maxW ? avail : maxW;
        float minW = Theme::S(80.f);
        if (mw < minW) mw = minW;
        layout_.set_measure_width(mw);
        textOriginX_ = (w - mw) * 0.5f;
    }

    Otter::Layer* layer() const { return page_; }
    TextLayout&   layout()      { return layout_; }
    std::shared_ptr<DocumentEditorState> state() const { return vs_; }

    void set_palette(const Theme::Palette& p) { pal_ = p; }
    const Theme::Palette& palette() const { return pal_; }

    // ============================================================
    //  DPI / 排版参数换算
    //
    //  userFontSize_ 等是【基准单位】（96 DPI 下的像素数），存进配置
    //  文件的也是它 —— 这样"字号 18"在任何缩放下都是同一个视觉大小，
    //  换台机器打开配置不会突然变大变小。
    //  真正喂给排版引擎的是乘过倍率的物理像素
    // ============================================================
    void apply_metrics()
    {
        float phys = Theme::S(userFontSize_);
        layout_.set_font(layout_.font_family(), phys);
        // 行高比例不缩放 —— 字号已经缩过了，再缩一次就是平方
        layout_.set_line_height(phys * userLineRatio_);
        layout_.invalidate_all();
        // 排版宽度依赖倍率，边界没变也要重算
        set_bounds(boundsX_, boundsY_, boundsW_, boundsH_);
        clamp_scroll();
        vs_->caretInit = false;   // 光标像素位置全变了，下一帧重新解析
    }

    // ── 字号（基准单位） ──
    void set_user_font_size(float size)
    {
        if (size < Theme::kFontSizeMin) size = Theme::kFontSizeMin;
        if (size > Theme::kFontSizeMax) size = Theme::kFontSizeMax;
        if (userFontSize_ == size) return;
        userFontSize_ = size;
        apply_metrics();
    }

    float user_font_size() const { return userFontSize_; }

    // ── 行距比例 ──
    void set_line_ratio(float r)
    {
        if (r < 1.2f) r = 1.2f;
        if (r > 3.0f) r = 3.0f;
        userLineRatio_ = r;
        apply_metrics();
    }

    float line_ratio() const { return userLineRatio_; }

    // ── 页宽（基准单位） ──
    void set_page_width(float w)
    {
        if (w < 360.f)  w = 360.f;
        if (w > 1400.f) w = 1400.f;
        userPageWidth_ = w;
        apply_metrics();
    }

    float page_width() const { return userPageWidth_; }

    // ── 输入智能（中文输入体验的四项开关） ──
    // 实际行为在 TextInput.h —— 决策与执行都在那边，这里只是存开关。
    // §2.2 设置面板落地时整组读写并进配置
    TextInput::Options input_options() const { return inputOpt_; }
    void set_input_options(const TextInput::Options& o) { inputOpt_ = o; }

    // ============================================================
    //  全 / 半角标点批量转换
    //
    //  有选区只转选区，没有转全文。走 replace_range = 单条撤销记录，
    //  撤销精确回到原文。工具栏/设置面板的入口后续接上
    // ============================================================
    void convert_punct_selection(bool toFullWidth)
    {
        if (!doc_) return;
        Range scope = doc_->has_selection()
                        ? doc_->selection()
                        : Range(doc_->doc_begin(), doc_->doc_end());
        std::wstring t = TextInput::convert_punct(
            doc_->text_in_range(scope), toFullWidth);
        doc_->replace_range(scope, t);
        mark_edited(true);
        scroll_to_cursor();
    }

    // 兼容既有调用：传物理像素，换算回基准单位
    void set_font_size(float physSize)
    {
        set_user_font_size(physSize / Theme::scale());
    }

    float font_size() const { return layout_.font_size(); }

    // 物理行高（已含倍率）—— 滚动步长、命中测试取整都按它走
    float line_height() const { return layout_.line_height(); }

    // ============================================================
    //  焦点
    // ============================================================
    void focus()
    {
        if (!win_) return;

        std::shared_ptr<DocumentEditorState> vs = vs_;
        DocumentEditor* self = this;

        win_->set_keyboard_target(
            [self](WCHAR ch) -> bool { return self->handle_char(ch); },
            [self](WPARAM vk, LPARAM lp) -> bool { return self->handle_key(vk, lp); },
            {},
            [vs, self]() {
                vs->focused = false;
                self->clear_preedit();
            }
        );

        // ⚠ 置位必须在 set_keyboard_target **之后**
        //
        //  框架会先回调**上一个**目标的 defocus_cb 再换人
        //  （OtterWindow.h:704）。先置 true 的话，连续两次 focus()
        //  会被自己上一轮留下的 [vs]{ focused=false } 立刻抹掉 ——
        //  于是"明明刚聚焦却是失焦态"，光标不闪、IME 也不内联
        vs_->focused = true;

        // clear_keyboard_target 会连 IME 回调一起清，每次聚焦都要重注册
        std::weak_ptr<DocumentEditorImeBridge> weak_bridge = imeBridge_;
        win_->set_ime_cursor_callback([weak_bridge]() -> std::pair<float, float> {
            std::shared_ptr<DocumentEditorImeBridge> bridge = weak_bridge.lock();
            if (!bridge || !bridge->editor)
                return std::pair<float, float>(0.f, 0.f);
            return bridge->editor->caret_window_pos();
        });
        win_->on_ime_composition([weak_bridge](const Otter::ImeComposition& composition) {
            std::shared_ptr<DocumentEditorImeBridge> bridge = weak_bridge.lock();
            if (!bridge || !bridge->editor) return;
            bridge->editor->set_preedit(composition.text, composition.caret,
                                        composition.target_begin, composition.target_end);
        });
        win_->on_ime_result([weak_bridge](const std::wstring& text) {
            std::shared_ptr<DocumentEditorImeBridge> bridge = weak_bridge.lock();
            if (bridge && bridge->editor) bridge->editor->commit_ime_text(text);
        });
        win_->on_ime_end([weak_bridge]() {
            std::shared_ptr<DocumentEditorImeBridge> bridge = weak_bridge.lock();
            if (bridge && bridge->editor) bridge->editor->clear_preedit();
        });
        win_->on_ime_inline_enabled([weak_bridge]() -> bool {
            std::shared_ptr<DocumentEditorImeBridge> bridge = weak_bridge.lock();
            return bridge && bridge->editor && bridge->editor->is_focused();
        });
    }

    void defocus()
    {
        vs_->focused = false;
        clear_preedit();   // 焦点走了就没人管这串了，留着是幽灵文字
        if (win_)
        {
            win_->cancel_ime_composition();
            win_->clear_keyboard_target();
        }
    }

    bool is_focused() const { return vs_->focused; }

    // ============================================================
    //  IME 内联预编辑 —— 由 WindowHook 驱动
    //
    //  三个入口对应组字的三个阶段：串在变（set_preedit）、
    //  上屏（commit_ime_text）、结束或取消（clear_preedit）。
    //  串本身只存在 DocumentEditorState 里，绝不碰 TextDocument
    // ============================================================
    void set_preedit(const std::wstring& text, int caret,
                     int targetBegin, int targetEnd)
    {
        vs_->imePreedit     = text;
        vs_->imeCaret       = caret;
        vs_->imeTargetBegin = targetBegin;
        vs_->imeTargetEnd   = targetEnd;

        // 组字期间正文光标藏起来，但闪烁计时要清 —— 组完字光标
        // 应当是亮的（刚打完字），不该继承组字前的闪烁相位
        vs_->blinkTimer = 0.f;
        vs_->idleTimer  = 0.f;

        // 组字串会把光标顶到右边，超出视口就跟着滚过去
        scroll_to_cursor();
    }

    void clear_preedit()
    {
        if (vs_->imePreedit.empty()) return;
        vs_->imePreedit.clear();
        vs_->imeCaret       = 0;
        vs_->imeTargetBegin = 0;
        vs_->imeTargetEnd   = 0;
    }

    // ============================================================
    //  组字上屏
    //
    //  WindowHook 吃掉 WM_IME_COMPOSITION 并返回 0 之后系统不再发
    //  WM_CHAR，所以上屏文本只能从这里进文档。走 insert_text 而不是
    //  逐字 handle_char：一次上屏是一次编辑，撤销该退回整串
    // ============================================================
    void commit_ime_text(const std::wstring& text)
    {
        clear_preedit();
        if (!doc_ || text.empty()) return;

        doc_->insert_text(text);
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
    }

    bool composing() const { return vs_->composing(); }

    // ============================================================
    //  光标在窗口客户区里的位置 —— 候选窗就摆在这下面
    //
    //  组字期间要跟着**组字光标**走，不是正文光标：组字串越打越长，
    //  正文光标还停在串的起点，候选窗会一直压在已经打出来的字上面
    // ============================================================
    std::pair<float, float> caret_window_pos()
    {
        float localX = vs_->composing() ? preedit_caret_x()
                                        : textOriginX_ + vs_->caretX;
        float x = boundsX_ + localX;
        float y = boundsY_ + vs_->caretY - vs_->scrollY + layout_.line_height();
        return std::pair<float, float>(x, y);
    }

    // 全局快捷键钩子：返回 true 表示已被吞掉，不再当编辑键处理
    void on_global_key(std::function<bool(WPARAM)> cb) { globalKeyCb_ = std::move(cb); }

    // 选中一段文字后右键的入口。视图只负责把稳定的 Range 与文本快照
    // 交给上层；AI 请求、弹窗和替换确认都属于 EditorPanel 的业务层。
    using SelectionRightClickCallback = std::function<void(const Range& selection,
                                                            const std::wstring& text)>;
    void on_selection_right_click(SelectionRightClickCallback cb)
    {
        selectionRightClickCb_ = std::move(cb);
    }

    // AI 替换候选显示期间，原文仍留在正文里，只把对应选区染成删除
    // 参考的红色。候选本身由上层浮在选区旁边，因此不需要、也绝不能
    // 提前改动 TextDocument。
    void set_ai_rewrite_preview_range(const Range& selection)
    {
        Range normalized = selection.normalized();
        aiRewritePreviewRange_ = normalized;
        aiRewritePreviewActive_ = !normalized.empty();
    }

    void clear_ai_rewrite_preview_range()
    {
        aiRewritePreviewActive_ = false;
        aiRewritePreviewRange_ = Range();
    }

    // 返回当前选区在编辑器根坐标中的包围盒。滚动时它会随正文一起
    // 移动，内联候选卡据此贴在原文下面（空间不足时再翻到上方）。
    bool ai_rewrite_preview_rect(const Range& selection, float& outX, float& outY,
                                 float& outW, float& outH)
    {
        if (!doc_) return false;
        Range normalized = selection.normalized();
        if (normalized.empty()) return false;

        int firstVisual = layout_.visual_index_of_pos(normalized.a.line, normalized.a.col);
        int lastVisual = layout_.visual_index_of_pos(normalized.b.line, normalized.b.col);
        if (firstVisual < 0 || lastVisual < firstVisual) return false;

        float inset = Theme::S(5.f);
        outX = boundsX_ + textOriginX_ - inset;
        outY = boundsY_ + visual_y(firstVisual) - Theme::S(2.f);
        outW = layout_.measure_width() + inset * 2.f;
        outH = static_cast<float>(lastVisual - firstVisual + 1) * layout_.line_height()
             + Theme::S(4.f);
        return outW > 1.f && outH > 1.f;
    }

    // AI 候选确认时唯一的落库入口。expectedOriginal 防止作者在候选生成
    // 期间改了正文后，仍按旧 Range 错位替换；replace_range 保持为单条
    // 原子撤销记录，作者 Ctrl+Z 一次即可回到原文。
    bool apply_ai_rewrite(const Range& selection, const std::wstring& expectedOriginal,
                          const std::wstring& replacement)
    {
        if (!doc_ || replacement.empty()) return false;
        Range current = selection.normalized();
        if (current.empty() || doc_->text_in_range(current) != expectedOriginal) return false;
        doc_->replace_range(current, replacement);
        mark_edited(true);
        refresh_find_hits();
        scroll_to_cursor(true);
        return true;
    }

    // ============================================================
    //  查找
    // ============================================================
    void set_find(const std::wstring& needle, bool caseSensitive)
    {
        vs_->findNeedle        = needle;
        vs_->findCaseSensitive = caseSensitive;
        refresh_find_hits();
    }

    void refresh_find_hits()
    {
        vs_->findHits.clear();
        vs_->findCurrent = -1;
        if (vs_->findNeedle.empty() || !doc_) return;
        vs_->findHits = doc_->find_all(vs_->findNeedle, vs_->findCaseSensitive);
    }

    void find_next_from_cursor()
    {
        if (!doc_ || vs_->findNeedle.empty()) return;
        Range hit;
        if (doc_->find_next(vs_->findNeedle, doc_->cursor(),
                            vs_->findCaseSensitive, true, hit)) {
            doc_->set_selection(hit);
            mark_edited(false);
            scroll_to_cursor(true);
            sync_current_hit(hit);
        }
    }

    void find_prev_from_cursor()
    {
        if (!doc_ || vs_->findNeedle.empty()) return;
        Range hit;
        Pos from = doc_->selection().a;
        if (doc_->find_prev(vs_->findNeedle, from,
                            vs_->findCaseSensitive, true, hit)) {
            doc_->set_selection(hit);
            mark_edited(false);
            scroll_to_cursor(true);
            sync_current_hit(hit);
        }
    }

    void replace_current(const std::wstring& repl)
    {
        if (!doc_ || !doc_->has_selection()) { find_next_from_cursor(); return; }
        doc_->replace_range(doc_->selection(), repl);
        mark_edited(true);
        refresh_find_hits();
        scroll_to_cursor(true);
    }

    int replace_all(const std::wstring& repl)
    {
        if (!doc_) return 0;
        int n = doc_->replace_all(vs_->findNeedle, repl, vs_->findCaseSensitive);
        mark_edited(true);
        refresh_find_hits();
        return n;
    }

    // ============================================================
    //  滚动
    // ============================================================
    float content_height()
    {
        float lh = layout_.line_height();
        return static_cast<float>(layout_.total_visual_lines()) * lh
             + Theme::M().pagePadY * 2.f;
    }

    float max_scroll()
    {
        float m = content_height() - boundsH_;
        return m > 0.f ? m : 0.f;
    }

    void clamp_scroll()
    {
        float m = max_scroll();
        if (vs_->scrollTargetY > m) vs_->scrollTargetY = m;
        if (vs_->scrollTargetY < 0.f) vs_->scrollTargetY = 0.f;
        if (vs_->scrollY > m) vs_->scrollY = m;
        if (vs_->scrollY < 0.f) vs_->scrollY = 0.f;
    }

    void scroll_by_lines(float lines)
    {
        vs_->scrollTargetY += lines * layout_.line_height();
        clamp_scroll();
        wake_scrollbar();
    }

    // 滚动跟随光标；immediate = true 时不做平滑（跳转场景）
    void scroll_to_cursor(bool immediate = false)
    {
        if (!doc_) return;

        Pos c = doc_->cursor();
        int vi = layout_.visual_index_of_pos(c.line, c.col);
        float lh = layout_.line_height();
        float caretTop = Theme::M().pagePadY + static_cast<float>(vi) * lh;

        if (vs_->typewriterMode) {
            // 打字机模式：光标恒定锁在视口的固定高度处
            float anchor = boundsH_ * Theme::Feel::kTypewriterAnchor;
            vs_->scrollTargetY = caretTop - anchor;
        } else {
            float margin = Theme::Feel::kScrollOffLines * lh;
            float top    = vs_->scrollTargetY + margin;
            float bottom = vs_->scrollTargetY + boundsH_ - margin - lh;

            if (caretTop < top)          vs_->scrollTargetY = caretTop - margin;
            else if (caretTop > bottom)  vs_->scrollTargetY = caretTop - boundsH_ + margin + lh;
        }

        clamp_scroll();
        if (immediate) vs_->scrollY = vs_->scrollTargetY;
        wake_scrollbar();
    }

    void wake_scrollbar()
    {
        vs_->scrollbarHoldTime = Theme::Feel::kScrollbarHold;
    }

    // ============================================================
    //  模式开关
    // ============================================================
    void toggle_focus_mode()      { vs_->focusMode = !vs_->focusMode; }
    void toggle_typewriter_mode()
    {
        vs_->typewriterMode = !vs_->typewriterMode;
        if (vs_->typewriterMode) scroll_to_cursor(false);
    }

    // 外部改动文档内容后调用（工具栏撤销、替换等），保留滚动位置
    void on_external_edit()
    {
        layout_.invalidate_all();
        mark_edited(false);
        animate_caret(Theme::Feel::kCaretMoveNav);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
    }

    // 外部替换整篇文档后调用（载入文件等），重置滚动与光标动画
    void on_document_reset()
    {
        layout_.invalidate_all();
        vs_->scrollY = 0.f;
        vs_->scrollTargetY = 0.f;
        vs_->caretInit = false;
        refresh_find_hits();
    }

    // ============================================================
    //  测试探针
    //
    //  命中测试是 private（只该由鼠标回调进）。但"缩放后点击是否
    //  还准"必须能无头验证 —— 这正是当初否掉 Layer::scale 要防的
    //  那类 bug，只靠手测太容易漏
    // ============================================================
    Pos hit_test_for_test(float localX, float localY)
    {
        return hit_test(localX, localY);
    }

    // 某位置的光标像素坐标（正文局部坐标系，与 hit_test 同源）
    void caret_local_for_test(Pos p, float& outX, float& outY)
    {
        outX = textOriginX_ + layout_.x_of_pos_in_sub(
            p.line, layout_.sub_line_of(p.line, p.col), p.col);
        outY = Theme::M().pagePadY
             + static_cast<float>(layout_.visual_index_of_pos(p.line, p.col))
               * layout_.line_height()
             - vs_->scrollY;
    }

private:
    // ============================================================
    //  渲染
    // ============================================================
    void bind_render()
    {
        DocumentEditor* self = this;

        page_->on_render([self](Otter::PaintChain& c, float dt) -> bool {
            self->render(c, dt);
            return true;   // 必须返回 true，否则回调被注销
        });
    }

    void render(Otter::PaintChain& c, float dt)
    {
        if (!doc_) return;

        // 每帧先吸收文档的脏行标记
        layout_.sync_with_document();
        doc_->advance_time(dt);

        update_animations(dt);

        float W = boundsW_;
        float H = boundsH_;
        float lh = layout_.line_height();

        // ── 1. 纸面 ──
        draw_page_bg(c, W, H);

        // 可见视觉行区间
        int total = layout_.total_visual_lines();
        float scroll = vs_->scrollY;
        int firstVisual = static_cast<int>((scroll - Theme::M().pagePadY) / lh) - 1;
        if (firstVisual < 0) firstVisual = 0;
        int visibleCount = static_cast<int>(H / lh) + 3;
        int lastVisual = firstVisual + visibleCount;
        if (lastVisual > total) lastVisual = total;

        Pos cursor = doc_->cursor();
        Range sel = doc_->selection();
        bool hasSel = doc_->has_selection();

        // ── 2. 当前段落高亮（无选区时才画） ──
        if (!hasSel) {
            draw_current_line(c, cursor, firstVisual, lastVisual, W, lh);
        }

        // ── 3. 查找匹配高亮 ──
        if (!vs_->findHits.empty()) {
            draw_find_hits(c, firstVisual, lastVisual, lh);
        }

        // ── 4. 选区 ──
        if (hasSel) {
            draw_selection(c, sel, firstVisual, lastVisual, lh);
        }

        // ── 5. 正文 ──
        draw_text(c, firstVisual, lastVisual, cursor, lh);

        // ── 6. 光标 / IME 预编辑 ──
        //  组字期间正文光标让位给组字光标 —— 两个都画会看到两条竖线，
        //  用户分不清哪个是真的插入点
        if (vs_->composing()) {
            draw_ime_preedit(c, W, lh);
        } else if (vs_->focused && !hasSel) {
            draw_caret(c, lh);
        }

        // ── 7. 滚动条 ──
        draw_scrollbar(c, W, H);
    }

    void draw_page_bg(Otter::PaintChain& c, float W, float H)
    {
        float mw = layout_.measure_width();
        float px = textOriginX_ - Theme::M().pagePadX;
        float pw = mw + Theme::M().pagePadX * 2.f;
        if (px < 0.f) { px = 0.f; pw = W; }

        // 视口底色
        c.fill_rect(0.f, 0.f, W, H, Otter::Color::from_rgb_hex(pal_.windowBg));

        // 纸面阴影（两层叠出柔和感）
        c.fill_round_rect(px + Theme::S(3.f), Theme::S(5.f), pw, H,
                          Theme::M().pageRadius,
                          Otter::Color::from_rgb_hex(pal_.pageShadow, 0.06f));
        c.fill_round_rect(px + Theme::S(1.f), Theme::S(2.f), pw, H,
                          Theme::M().pageRadius,
                          Otter::Color::from_rgb_hex(pal_.pageShadow, 0.04f));
        // 纸面
        c.fill_rect(px, 0.f, pw, H, Otter::Color::from_rgb_hex(pal_.pageBg));
    }

    void draw_current_line(Otter::PaintChain& c, Pos cursor,
                           int firstVisual, int lastVisual, float W, float lh)
    {
        int vi = layout_.visual_index_of_pos(cursor.line, cursor.col);
        if (vi < firstVisual || vi >= lastVisual) return;

        float y = visual_y(vi);
        float mw = layout_.measure_width();
        float pad = Theme::S(10.f);
        c.fill_round_rect(textOriginX_ - pad, y - Theme::S(2.f),
                          mw + pad * 2.f, lh + Theme::S(4.f),
                          Theme::S(5.f),
                          Otter::Color::from_rgb_hex(pal_.currentLine));
    }

    void draw_find_hits(Otter::PaintChain& c, int firstVisual, int lastVisual, float lh)
    {
        for (size_t i = 0; i < vs_->findHits.size(); ++i) {
            const Range& r = vs_->findHits[i];
            int vi = layout_.visual_index_of_pos(r.a.line, r.a.col);
            if (vi < firstVisual || vi >= lastVisual) continue;

            bool isCurrent = (static_cast<int>(i) == vs_->findCurrent);
            uint32_t hex = isCurrent ? pal_.findCurrent : pal_.findHighlight;

            // 匹配串可能跨软换行 —— 高亮只画它落在起始视觉行内的那一段，
            // 末端钳到该视觉行的末尾，否则量出的 x 属于别的视觉行
            int sub = 0;
            int lineIdx = 0;
            layout_.visual_to_line(vi, lineIdx, sub);
            int b = 0;
            int e = 0;
            layout_.visual_line_span(lineIdx, sub, b, e);

            int hitEnd = (r.b.line == r.a.line) ? r.b.col : e;
            if (hitEnd > e) hitEnd = e;

            float x1 = layout_.x_of_pos_in_sub(r.a.line, sub, r.a.col);
            float x2 = layout_.x_of_pos_in_sub(r.a.line, sub, hitEnd);
            if (x2 < x1) x2 = x1;
            float y = visual_y(vi);
            c.fill_round_rect(textOriginX_ + x1, y, x2 - x1, lh,
                              Theme::S(3.f),
                              Otter::Color::from_rgb_hex(hex, 0.75f));
        }
    }

    void draw_selection(Otter::PaintChain& c, Range sel,
                        int firstVisual, int lastVisual, float lh)
    {
        bool rewriteSource = aiRewritePreviewActive_
                          && sel.a == aiRewritePreviewRange_.a
                          && sel.b == aiRewritePreviewRange_.b;
        Otter::Color selColor = rewriteSource
            ? Otter::Color::from_rgb_hex(pal_.isDark ? 0x8A2F32u : 0xE98C8Cu, 0.48f)
            : Otter::Color::from_rgb_hex(pal_.selection, 0.55f);
        float mw = layout_.measure_width();

        int viStart = layout_.visual_index_of_pos(sel.a.line, sel.a.col);
        int viEnd   = layout_.visual_index_of_pos(sel.b.line, sel.b.col);

        int lo = viStart > firstVisual ? viStart : firstVisual;
        int hi = viEnd + 1 < lastVisual ? viEnd + 1 : lastVisual;

        for (int vi = lo; vi < hi; ++vi) {
            int lineIdx = 0;
            int sub = 0;
            layout_.visual_to_line(vi, lineIdx, sub);

            int b = 0;
            int e = 0;
            layout_.visual_line_span(lineIdx, sub, b, e);

            // 该视觉行与选区的交集
            int selB = b;
            int selE = e;
            if (lineIdx == sel.a.line && sel.a.col > selB) selB = sel.a.col;
            if (lineIdx == sel.b.line && sel.b.col < selE) selE = sel.b.col;
            if (lineIdx < sel.a.line || lineIdx > sel.b.line) continue;
            if (selE < selB) continue;

            // 必须传 sub —— 用 x_of_pos 会让它按 col 自己推 sub，
            // selE == e（视觉行末）时推出来是下一个 sub，量出来的 x 归零，
            // 整行选区就塌成一条竖线
            float x1 = layout_.x_of_pos_in_sub(lineIdx, sub, selB);
            float x2 = layout_.x_of_pos_in_sub(lineIdx, sub, selE);
            float y  = visual_y(vi);

            // 选区跨到下一行时画到行尾（含一点余量表示换行）
            bool spansBeyond = (lineIdx < sel.b.line)
                            || (selE >= e && e < doc_->line_length(lineIdx));
            float w = x2 - x1;
            if (spansBeyond) w += layout_.font_size() * 0.4f;   // 0.4 是比例，不缩放
            float minSel = Theme::S(1.5f);
            if (w < minSel) w = minSel;   // 空行选区也要看得见
            if (x1 + w > mw) w = mw - x1;

            c.fill_rect(textOriginX_ + x1, y, w, lh, selColor);
            if (rewriteSource) {
                c.fill_rect(textOriginX_ + x1, y + lh - Theme::Spx(2.f), w,
                            Theme::Spx(2.f),
                            Otter::Color::from_rgb_hex(pal_.isDark ? 0xEE6A70u : 0xC73E43u,
                                                       0.92f));
            }
        }
    }

    void draw_text(Otter::PaintChain& c, int firstVisual, int lastVisual,
                   Pos cursor, float lh)
    {
        Otter::Color normal = Otter::Color::from_rgb_hex(pal_.text);
        Otter::Color dim    = Otter::Color::from_rgb_hex(pal_.textDim);

        float ascentPad = (lh - layout_.font_size()) * 0.5f;

        for (int vi = firstVisual; vi < lastVisual; ++vi) {
            int lineIdx = 0;
            int sub = 0;
            layout_.visual_to_line(vi, lineIdx, sub);

            std::wstring seg = layout_.visual_line_text(lineIdx, sub);
            if (seg.empty()) continue;

            // 专注模式：非当前段落按 focusDim 插值变暗
            Otter::Color col = normal;
            if (vs_->focusDim > 0.01f && lineIdx != cursor.line) {
                col = Otter::Color::lerp(normal, dim, vs_->focusDim);
            }

            Otter::TextStyle ts = layout_.text_style(col);
            c.text(seg, textOriginX_, visual_y(vi) + ascentPad, ts);
        }
    }

    void draw_caret(Otter::PaintChain& c, float lh)
    {
        // 停手后才闪烁；打字时恒亮（跟手感的关键）
        bool visible = true;
        if (vs_->idleTimer > Theme::Feel::kCaretIdleDelay) {
            float phase = std::fmod(vs_->blinkTimer, Theme::Feel::kCaretBlinkPeriod);
            visible = phase < Theme::Feel::kCaretBlinkPeriod * 0.5f;
        }
        if (!visible) return;

        // 光标粗细跟着物理字号走 —— font_size() 已含 DPI 倍率，
        // 所以这里的 24 阈值也要用缩放后的值比
        float caretW = layout_.font_size() >= Theme::S(24.f)
                     ? Theme::S(2.4f) : Theme::S(2.f);
        float y = vs_->caretY - vs_->scrollY;
        float inset = Theme::S(1.f);
        c.fill_round_rect(textOriginX_ + vs_->caretX, y + inset, caretW,
                          lh - inset * 2.f,
                          caretW * 0.5f, Otter::Color::from_rgb_hex(pal_.caret));
    }

    // ============================================================
    //  IME 内联预编辑
    //
    //  ── 几何 ──
    //  串从正文光标处起画，不换行（组字串一般就几个字，换行反而
    //  让人找不到）。超出排版右边界时整串左移贴住右边界；连贴都
    //  贴不下（长拼音串 + 窄窗口）就钳到左边界，宁可右边溢出也
    //  不让串跑到纸面外面去
    //
    //  ── 三层视觉 ──
    //  1. 整串一层淡底 + 下划线   = "这还没上屏"
    //  2. 正在转换的那一节加重     = "左右键在改的是这一段"
    //  3. 组字光标                 = "串里的插入点在这"
    //  正文光标此时不画（见 render 里的分支）
    // ============================================================
    void draw_ime_preedit(Otter::PaintChain& c, float W, float lh)
    {
        (void)W;

        const std::wstring& s = vs_->imePreedit;
        float x = preedit_origin_x();
        float y = vs_->caretY - vs_->scrollY;
        float total = layout_.measure(s);

        Otter::Color accent = Otter::Color::from_rgb_hex(pal_.accent);

        // ── 1. 整串底色 ──
        c.fill_round_rect(x, y, total, lh, Theme::S(3.f),
                          Otter::Color::from_rgb_hex(pal_.accent, 0.10f));

        // ── 2. 当前转换节加重 ──
        int tb = clamp_preedit_index(vs_->imeTargetBegin);
        int te = clamp_preedit_index(vs_->imeTargetEnd);
        if (te > tb) {
            float tx1 = x + layout_.measure(s.substr(0, static_cast<size_t>(tb)));
            float tx2 = x + layout_.measure(s.substr(0, static_cast<size_t>(te)));
            c.fill_round_rect(tx1, y, tx2 - tx1, lh, Theme::S(3.f),
                              Otter::Color::from_rgb_hex(pal_.accent, 0.16f));
            // 转换节下面再压一条粗线，浅色主题下光靠底色区分不够明显
            c.fill_rect(tx1, y + lh - Theme::Spx(2.f),
                        tx2 - tx1, Theme::Spx(2.f), accent);
        }

        // ── 3. 串本身 ──
        //  与正文同一个 TextStyle（同字体同字号），只多一条下划线 ——
        //  换样式测量就会和正文不一致，组字光标会飘
        Otter::TextStyle ts = layout_.text_style(
            Otter::Color::from_rgb_hex(pal_.text));
        ts.underline = true;
        float ascentPad = (lh - layout_.font_size()) * 0.5f;
        c.text(s, x, y + ascentPad, ts);

        // ── 4. 组字光标 ──
        float caretW = Theme::Spx(1.6f);
        float inset  = Theme::S(2.f);
        c.fill_rect(preedit_caret_x(), y + inset, caretW, lh - inset * 2.f, accent);
    }

    // 组字串内的下标钳制 —— 输入法给的偏移偶尔越界，直接 substr 会抛
    int clamp_preedit_index(int i) const
    {
        int n = static_cast<int>(vs_->imePreedit.size());
        if (i < 0) return 0;
        return i > n ? n : i;
    }

    // ============================================================
    //  预编辑串的绘制原点（正文局部坐标 x）
    //
    //  绘制、组字光标、候选窗定位三处共用 —— 各算一遍就会出现
    //  "框画在这里、光标画在那里、候选窗弹在第三个地方"
    // ============================================================
    float preedit_origin_x()
    {
        float anchor = textOriginX_ + vs_->caretX;
        float total  = layout_.measure(vs_->imePreedit);
        float limit  = textOriginX_ + layout_.measure_width();

        if (anchor + total > limit) {
            anchor = limit - total;
            if (anchor < textOriginX_) anchor = textOriginX_;
        }
        return anchor;
    }

    // 组字光标的 x（正文局部坐标）
    float preedit_caret_x()
    {
        int n = clamp_preedit_index(vs_->imeCaret);
        return preedit_origin_x()
             + layout_.measure(vs_->imePreedit.substr(0, static_cast<size_t>(n)));
    }

    void draw_scrollbar(Otter::PaintChain& c, float W, float H)
    {
        if (vs_->scrollbarAlpha < 0.01f) return;

        float m = max_scroll();
        if (m <= 0.f) return;

        float sw = Theme::M().scrollbarWidth;
        float trackX = W - sw - Theme::S(3.f);

        float ratio = H / content_height();
        float thumbH = H * ratio;
        float minThumb = Theme::S(32.f);
        if (thumbH < minThumb) thumbH = minThumb;
        float thumbY = (H - thumbH) * (vs_->scrollY / m);

        float alpha = vs_->scrollbarAlpha;
        float hoverBoost = (vs_->scrollbarHover || vs_->scrollbarDragging) ? 0.25f : 0.f;

        float inset = Theme::S(2.f);
        c.fill_round_rect(trackX + inset, thumbY, sw - inset * 2.f, thumbH,
                          (sw - inset * 2.f) * 0.5f,
                          Otter::Color::from_rgb_hex(pal_.scrollThumb,
                                                     (0.45f + hoverBoost) * alpha));
    }

    // 视觉行号 -> 视口内 y 坐标
    float visual_y(int visualIdx) const
    {
        return Theme::M().pagePadY
             + static_cast<float>(visualIdx) * layout_.line_height()
             - vs_->scrollY;
    }

    // ============================================================
    //  动画推进
    // ============================================================
    void update_animations(float dt)
    {
        // ── 平滑滚动：指数逼近 ──
        float k = dt * Theme::Feel::kScrollLerpRate;
        if (k > 1.f) k = 1.f;
        vs_->scrollY += (vs_->scrollTargetY - vs_->scrollY) * k;
        if (std::fabs(vs_->scrollTargetY - vs_->scrollY) < 0.3f) {
            vs_->scrollY = vs_->scrollTargetY;
        }

        // ── 光标位置 ──
        update_caret_target();

        if (!vs_->caretInit) {
            vs_->caretX = vs_->caretTargetX;
            vs_->caretY = vs_->caretTargetY;
            vs_->caretInit = true;
        } else if (vs_->caretAnimDur > 0.f) {
            vs_->caretAnimTime += dt;
            float t = vs_->caretAnimTime / vs_->caretAnimDur;
            if (t >= 1.f) {
                t = 1.f;
                vs_->caretAnimDur = 0.f;
            }
            float e = Otter::apply_easing(Otter::Easing::EaseOutQuad, t);
            vs_->caretX = vs_->caretFromX + (vs_->caretTargetX - vs_->caretFromX) * e;
            vs_->caretY = vs_->caretFromY + (vs_->caretTargetY - vs_->caretFromY) * e;
        } else {
            vs_->caretX = vs_->caretTargetX;
            vs_->caretY = vs_->caretTargetY;
        }

        // ── 闪烁与空闲计时 ──
        vs_->blinkTimer += dt;
        vs_->idleTimer  += dt;

        // ── 滚动条淡入淡出 ──
        if (vs_->scrollbarHoldTime > 0.f) {
            vs_->scrollbarHoldTime -= dt;
            float rate = dt / Theme::Feel::kScrollbarFadeIn;
            vs_->scrollbarAlpha += rate;
        } else {
            float rate = dt / Theme::Feel::kScrollbarFadeOut;
            vs_->scrollbarAlpha -= rate;
        }
        if (vs_->scrollbarHover || vs_->scrollbarDragging) vs_->scrollbarAlpha = 1.f;
        if (vs_->scrollbarAlpha > 1.f) vs_->scrollbarAlpha = 1.f;
        if (vs_->scrollbarAlpha < 0.f) vs_->scrollbarAlpha = 0.f;

        // ── 专注模式变暗过渡 ──
        float dimTarget = vs_->focusMode ? Theme::Feel::kFocusDimAmount : 0.f;
        float dimRate = dt / Theme::Feel::kFocusDimRamp;
        if (vs_->focusDim < dimTarget) {
            vs_->focusDim += dimRate;
            if (vs_->focusDim > dimTarget) vs_->focusDim = dimTarget;
        } else if (vs_->focusDim > dimTarget) {
            vs_->focusDim -= dimRate;
            if (vs_->focusDim < dimTarget) vs_->focusDim = dimTarget;
        }
    }

    void update_caret_target()
    {
        if (!doc_) return;
        Pos c = doc_->cursor();
        int vi = layout_.visual_index_of_pos(c.line, c.col);
        vs_->caretTargetX = layout_.x_of_pos(c.line, c.col);
        vs_->caretTargetY = Theme::M().pagePadY
                          + static_cast<float>(vi) * layout_.line_height();
    }

    // 启动一次光标平滑移动
    void animate_caret(float duration)
    {
        vs_->caretFromX = vs_->caretX;
        vs_->caretFromY = vs_->caretY;
        vs_->caretAnimTime = 0.f;
        vs_->caretAnimDur = duration;
    }

    // 编辑/移动后的统一收尾
    void mark_edited(bool isEdit)
    {
        vs_->blinkTimer = 0.f;
        vs_->idleTimer  = 0.f;
        if (isEdit) {
            // 打字时光标瞬移，跟手
            vs_->caretAnimDur = 0.f;
            vs_->desiredXValid = false;
        }
    }

    // ============================================================
    //  键盘输入
    // ============================================================
    bool handle_char(WCHAR ch)
    {
        if (!doc_) return false;

        // Ctrl 组合键不当文本输入（避免 Ctrl+A 插入字符）
        if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) return false;

        // 决策与执行都在 TextInput::apply_char —— 成对标点、选区包裹、
        // 中英自动空格、越界跳过、Tab 缩进。这里只做视图收尾
        if (!TextInput::apply_char(*doc_, static_cast<wchar_t>(ch), inputOpt_)) {
            return false;   // 控制字符，交给 handle_key 处理
        }

        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool handle_key(WPARAM vk, LPARAM lp)
    {
        (void)lp;
        if (!doc_) return false;

        // 全局快捷键优先（Ctrl+O/S/F、F11 等由 Panel 统一处理）
        if (globalKeyCb_ && globalKeyCb_(vk)) return true;

        bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;

        switch (vk) {
        case VK_LEFT:   return key_left(ctrl, shift);
        case VK_RIGHT:  return key_right(ctrl, shift);
        case VK_UP:     return key_vertical(-1, shift);
        case VK_DOWN:   return key_vertical(1, shift);
        case VK_HOME:   return key_home(ctrl, shift);
        case VK_END:    return key_end(ctrl, shift);
        case VK_PRIOR:  return key_page(-1, shift);
        case VK_NEXT:   return key_page(1, shift);
        case VK_BACK:   return key_backspace(ctrl);
        case VK_DELETE: return key_delete(ctrl);
        case VK_RETURN: return key_enter();
        case VK_ESCAPE: return key_escape();

        case 'A': if (ctrl) { doc_->select_all(); mark_edited(false); return true; } break;
        case 'C': if (ctrl) { return copy(); } break;
        case 'X': if (ctrl) { return cut(); } break;
        case 'V': if (ctrl) { return paste(); } break;
        case 'Z':
            if (ctrl && shift) return do_redo();
            if (ctrl)          return do_undo();
            break;
        case 'Y': if (ctrl) return do_redo(); break;
        default: break;
        }
        return false;
    }

    // ── 左右移动 ──
    bool key_left(bool ctrl, bool shift)
    {
        Pos c = doc_->cursor();
        // 有选区且不扩选时，左键落到选区左端
        if (!shift && doc_->has_selection()) c = doc_->selection().a;
        else c = ctrl ? doc_->word_start_before(c) : doc_->prev_pos(c);

        doc_->set_cursor(c, shift);
        after_navigate(true);
        return true;
    }

    bool key_right(bool ctrl, bool shift)
    {
        Pos c = doc_->cursor();
        if (!shift && doc_->has_selection()) c = doc_->selection().b;
        else c = ctrl ? doc_->word_end_after(c) : doc_->next_pos(c);

        doc_->set_cursor(c, shift);
        after_navigate(true);
        return true;
    }

    // ── 上下移动（按视觉行，保持目标 x） ──
    bool key_vertical(int dir, bool shift)
    {
        Pos c = doc_->cursor();

        if (!vs_->desiredXValid) {
            vs_->desiredX = layout_.x_of_pos(c.line, c.col);
            vs_->desiredXValid = true;
        }

        Pos target = layout_.move_vertical(c, dir, vs_->desiredX);
        doc_->set_cursor(target, shift);

        // 上下移动要保留 desiredX，所以不能走 after_navigate 的清除逻辑
        animate_caret(Theme::Feel::kCaretMoveNav);
        mark_edited(false);
        scroll_to_cursor();
        return true;
    }

    bool key_home(bool ctrl, bool shift)
    {
        Pos target = ctrl ? doc_->doc_begin() : layout_.visual_line_begin(doc_->cursor());
        doc_->set_cursor(target, shift);
        after_navigate(true);
        return true;
    }

    bool key_end(bool ctrl, bool shift)
    {
        Pos target = ctrl ? doc_->doc_end() : layout_.visual_line_end(doc_->cursor());
        doc_->set_cursor(target, shift);
        after_navigate(true);
        return true;
    }

    bool key_page(int dir, bool shift)
    {
        int lines = static_cast<int>(boundsH_ / layout_.line_height()) - 2;
        if (lines < 1) lines = 1;

        Pos c = doc_->cursor();
        if (!vs_->desiredXValid) {
            vs_->desiredX = layout_.x_of_pos(c.line, c.col);
            vs_->desiredXValid = true;
        }
        Pos target = layout_.move_vertical(c, dir * lines, vs_->desiredX);
        doc_->set_cursor(target, shift);

        animate_caret(Theme::Feel::kCaretMoveNav);
        mark_edited(false);
        scroll_to_cursor();
        return true;
    }

    bool key_backspace(bool ctrl)
    {
        doc_->erase_backward(ctrl);
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool key_delete(bool ctrl)
    {
        doc_->erase_forward(ctrl);
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool key_enter()
    {
        // 段首缩进（开关打开时换行自带两个全角空格）与换行拼成一个串
        // 插入 —— 同一条撤销记录，撤销退行时不会留下半个缩进
        doc_->insert_text(TextInput::newline_text(inputOpt_));
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool key_escape()
    {
        if (doc_->has_selection()) {
            doc_->set_cursor(doc_->cursor(), false);
            mark_edited(false);
            return true;
        }
        return false;
    }

    bool do_undo()
    {
        if (!doc_->undo()) return true;
        layout_.invalidate_all();
        mark_edited(false);
        animate_caret(Theme::Feel::kCaretMoveNav);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool do_redo()
    {
        if (!doc_->redo()) return true;
        layout_.invalidate_all();
        mark_edited(false);
        animate_caret(Theme::Feel::kCaretMoveNav);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool copy()
    {
        if (!doc_->has_selection()) return true;
        Otter::clipboard_set(doc_->selected_text());
        return true;
    }

    bool cut()
    {
        if (!doc_->has_selection()) return true;
        Otter::clipboard_set(doc_->selected_text());
        doc_->erase_selection();
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    bool paste()
    {
        std::wstring t = Otter::clipboard_get();
        if (t.empty()) return true;
        doc_->insert_text(t);
        layout_.invalidate_all();
        mark_edited(true);
        scroll_to_cursor();
        if (!vs_->findNeedle.empty()) refresh_find_hits();
        return true;
    }

    // 导航后的统一收尾
    void after_navigate(bool clearDesiredX)
    {
        if (clearDesiredX) vs_->desiredXValid = false;
        animate_caret(Theme::Feel::kCaretMoveNav);
        mark_edited(false);
        scroll_to_cursor();
    }

    // ============================================================
    //  鼠标输入
    // ============================================================
    void bind_mouse()
    {
        DocumentEditor* self = this;

        page_->on_mouse_down([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_down(e);
        });

        page_->on_mouse_move([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_move(e);
        });

        page_->on_mouse_up([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_up(e);
        });

        page_->on_double_click([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_double(e);
        });

        page_->on_right_click([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_right_click(e);
        });

        page_->on_wheel([self](const Otter::MouseEvent& e) -> bool {
            return self->mouse_wheel(e);
        });

        // 离开正文就把箭头还回去 —— 类光标已清空，系统不会自己恢复，
        // 不还的话工具栏和状态栏上会一直顶着 I 型光标
        page_->on_mouse_leave([self](const Otter::MouseEvent&) -> bool {
            self->vs_->scrollbarHover = false;
            if (self->cursorOwned_) SetCursor(self->arrowCursor_);
            return false;
        });
    }

    bool on_scrollbar(float x) const
    {
        float sw = Theme::M().scrollbarWidth;
        return x >= boundsW_ - sw - Theme::S(4.f);
    }

    // 正文视口比纸面宽：两侧的灰色留白不是输入区，停在那里面时
    // 应显示普通箭头而不是 I 型光标。这里与 draw_page_bg() 共用同一套
    // 纸面几何，避免绘制范围和光标判定走偏。
    bool in_editable_page(float x, float y) const
    {
        if (x < 0.f || y < 0.f || x > boundsW_ || y > boundsH_) return false;

        float pageLeft = textOriginX_ - Theme::M().pagePadX;
        float pageWidth = layout_.measure_width() + Theme::M().pagePadX * 2.f;
        if (pageLeft < 0.f) {
            pageLeft = 0.f;
            pageWidth = boundsW_;
        }

        return x >= pageLeft && x <= pageLeft + pageWidth;
    }

    // 滑块高度 —— 绘制与命中共用，改了这里 draw_scrollbar 会跟着对
    float scrollbar_thumb_height() const
    {
        float ratio = boundsH_ / const_cast<DocumentEditor*>(this)->content_height();
        float h = boundsH_ * ratio;
        float minThumb = Theme::S(32.f);
        return h < minThumb ? minThumb : h;
    }

    bool mouse_down(const Otter::MouseEvent& e)
    {
        if (!e.left_down || !doc_) return false;

        if (!vs_->focused) focus();

        // 滚动条拖动
        if (on_scrollbar(e.x) && max_scroll() > 0.f) {
            vs_->scrollbarDragging = true;
            float thumbH = scrollbar_thumb_height();
            float thumbY = (boundsH_ - thumbH) * (vs_->scrollY / max_scroll());
            vs_->scrollbarDragOffY = e.y - thumbY;
            wake_scrollbar();
            return true;
        }

        Pos p = hit_test(e.x, e.y);

        if (e.click_count == 3) {
            // 三击选整段
            doc_->set_selection(doc_->paragraph_range_at(p));
            mark_edited(false);
            return true;
        }

        if (e.shift_down) {
            // Shift+点击扩选
            doc_->set_cursor(p, true);
        } else {
            doc_->set_cursor(p, false);
            vs_->dragging = true;
            vs_->dragAnchor = p;
        }

        vs_->desiredXValid = false;
        animate_caret(Theme::Feel::kCaretMoveClick);
        mark_edited(false);
        return true;
    }

    bool mouse_move(const Otter::MouseEvent& e)
    {
        bool scrollbar = on_scrollbar(e.x);
        vs_->scrollbarHover = scrollbar;

        // I 型光标只在可编辑纸面内显示。page_ 的命中区覆盖整个正文
        // 视口，不能仅凭收到 mouse_move 就认为鼠标进入了输入区域。
        if (cursorOwned_) {
            bool editable = !scrollbar && in_editable_page(e.x, e.y);
            SetCursor(editable ? beamCursor_ : arrowCursor_);
        }

        if (vs_->scrollbarDragging) {
            float travel = boundsH_ - scrollbar_thumb_height();
            if (travel > 0.f) {
                float t = (e.y - vs_->scrollbarDragOffY) / travel;
                if (t < 0.f) t = 0.f;
                if (t > 1.f) t = 1.f;
                vs_->scrollTargetY = t * max_scroll();
                vs_->scrollY = vs_->scrollTargetY;   // 拖动滚动条不做平滑，要跟手
            }
            wake_scrollbar();
            return true;
        }

        if (!vs_->dragging || !e.left_down) return false;

        Pos p = hit_test(e.x, e.y);
        doc_->set_selection(Range(vs_->dragAnchor, p));
        mark_edited(false);

        // 拖到视口边缘外自动滚动
        float edge = Theme::S(20.f);
        if (e.y < edge)                  scroll_by_lines(-1.f);
        else if (e.y > boundsH_ - edge)  scroll_by_lines(1.f);

        return true;
    }

    bool mouse_up(const Otter::MouseEvent& e)
    {
        (void)e;
        vs_->dragging = false;
        vs_->scrollbarDragging = false;
        return false;
    }

    bool mouse_double(const Otter::MouseEvent& e)
    {
        if (!doc_) return false;
        Pos p = hit_test(e.x, e.y);
        doc_->set_selection(doc_->word_range_at(p));
        mark_edited(false);
        return true;
    }

    bool mouse_right_click(const Otter::MouseEvent& e)
    {
        if (!doc_ || !selectionRightClickCb_ || !in_editable_page(e.x, e.y)) return false;
        Range selected = doc_->selection();
        if (selected.empty()) return false;
        std::wstring text = doc_->text_in_range(selected);
        if (text.empty()) return false;
        selectionRightClickCb_(selected, text);
        return true;
    }

    bool mouse_wheel(const Otter::MouseEvent& e)
    {
        // Ctrl+滚轮缩放字号 —— 改的是【基准单位】，一格一个单位。
        // 直接加物理像素会让高 DPI 下每格跳得更多，手感不一致
        if (e.ctrl_down) {
            float step = e.wheel_delta > 0.f ? 1.f : -1.f;
            set_user_font_size(userFontSize_ + step);   // 内含 apply_metrics
            scroll_to_cursor(true);
            return true;
        }

        float lines = -e.wheel_delta * Theme::Feel::kWheelLinesPerNotch;
        scroll_by_lines(lines);
        return true;
    }

    // 视口坐标 -> 文档位置
    Pos hit_test(float x, float y)
    {
        float lh = layout_.line_height();
        float docY = y + vs_->scrollY - Theme::M().pagePadY;
        int vi = static_cast<int>(std::floor(docY / lh));
        if (vi < 0) vi = 0;
        int total = layout_.total_visual_lines();
        if (total > 0 && vi >= total) vi = total - 1;

        return layout_.pos_from_visual_x(vi, x - textOriginX_);
    }

    void sync_current_hit(const Range& hit)
    {
        for (size_t i = 0; i < vs_->findHits.size(); ++i) {
            if (vs_->findHits[i].a == hit.a) {
                vs_->findCurrent = static_cast<int>(i);
                return;
            }
        }
        vs_->findCurrent = -1;
    }

    Otter::otterwindow* win_  = nullptr;
    TextDocument*       doc_  = nullptr;
    Otter::Layer*       page_ = nullptr;

    TextLayout             layout_;
    Theme::Palette   pal_;
    std::shared_ptr<DocumentEditorState> vs_;

    float boundsX_     = 0.f;
    float boundsY_     = 0.f;
    float boundsW_     = 800.f;
    float boundsH_     = 600.f;
    float textOriginX_ = 0.f;

    // ── 排版偏好（全部是【基准单位】，96 DPI 下的像素数） ──
    //  存配置文件的是这几个值，喂给排版引擎前统一乘 DPI 倍率
    float userFontSize_  = Theme::kFontSizeDefault;
    float userLineRatio_ = Theme::kLineHeightRatio;
    float userPageWidth_ = Theme::kMaxMeasureWidth;

    // ── 输入偏好（中文输入体验的开关组） ──
    TextInput::Options inputOpt_;

    // 光标句柄：系统内置光标不需要释放，加载一次即可
    HCURSOR beamCursor_  = nullptr;
    HCURSOR arrowCursor_ = nullptr;
    bool    cursorOwned_ = false;   // 是否已清空类光标（清了就得自己管）

    // 仅是候选的可视状态，不属于文档，也不参与撤销。实际替换仍由
    // apply_ai_rewrite 在作者按 Enter 后统一执行。
    bool    aiRewritePreviewActive_ = false;
    Range   aiRewritePreviewRange_;

    std::function<bool(WPARAM)> globalKeyCb_;
    SelectionRightClickCallback selectionRightClickCb_;
    std::shared_ptr<DocumentEditorImeBridge> imeBridge_;
};

} // namespace Otter::Text
