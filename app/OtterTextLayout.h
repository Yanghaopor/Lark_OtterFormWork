#pragma once
// ============================================================
//  TextLayout — 换行排版与测量缓存
//
//  设计要点：
//   1. 断点用【二分查找】而非逐字符扫描。TextArea 自己的做法是每个
//      字符调一次 DWrite（O(n²)），一个长段落就会掉帧。
//   2. 每行缓存 LineWrap（视觉行起始索引数组），靠 TextDocument 的
//      lineRev 比对失效，只重算被编辑过的行。
//   3. 中文断行做禁则处理（标点不能落行首/行尾），这是中文排版观感
//      的分水岭。
//   4. 测量用 Otter::measure_text 而非 Otter::measure_text_width ——
//      后者硬编码 DWRITE_FONT_WEIGHT_REGULAR，忽略字重与字距，
//      会让光标位置偏移。
// ============================================================
#include <OtterWindow.h>
#include <OtterText.h>

#include "OtterTextDocument.h"

#include <vector>
#include <string>
#include <algorithm>
#include <unordered_map>

namespace Otter::Text
{

// ============================================================
//  中文断行禁则
// ============================================================

// 不能出现在行首的字符（避让标点）
inline bool is_no_break_before(wchar_t c)
{
    switch (c) {
    case L'。': case L'，': case L'、': case L'；': case L'：':
    case L'？': case L'！': case L'）': case L'］': case L'｝':
    case L'》': case L'」': case L'』': case L'】': case L'〉':
    case L'…': case L'—': case L'·': case L'～':
    case L'.':  case L',':  case L';':  case L':':  case L'?':
    case L'!':  case L')':  case L']':  case L'}':  case L'%':
    case L'"': case L'\'':
        return true;
    default:
        return false;
    }
}

// 不能出现在行尾的字符（避让开引号/开括号）
inline bool is_no_break_after(wchar_t c)
{
    switch (c) {
    case L'（': case L'［': case L'｛': case L'《': case L'「':
    case L'『': case L'【': case L'〈': case L'￥': case L'＃':
    case L'(':  case L'[':  case L'{':  case L'$':  case L'#':
    case L'"': case L'\'':
        return true;
    default:
        return false;
    }
}

// 能否在 prev 与 cur 之间断行
inline bool can_break_between(wchar_t prev, wchar_t cur)
{
    // 行首/行尾禁则优先
    if (is_no_break_before(cur))  return false;
    if (is_no_break_after(prev))  return false;

    // 空白之后总能断
    if (is_space_char(prev)) return true;

    // 拉丁单词内部不能断
    if (is_word_char(prev) && is_word_char(cur)) return false;

    // 数字与紧跟的小数点/千分位不断（1,000 / 3.14）
    if ((prev >= L'0' && prev <= L'9') && (cur == L'.' || cur == L',')) return false;

    // 其余（含 CJK 之间、CJK 与拉丁交界、标点后）都可断
    return true;
}

// ============================================================
//  单行的换行结果
// ============================================================
struct LineWrap
{
    std::vector<int> starts;          // 各视觉行起始字符索引，starts[0] 恒为 0
    float            measureW = -1.f; // 计算时用的排版宽度（宽度变了要重算）
    uint32_t         rev      = 0u;   // 与 TextDocument::line_rev(i) 比对
    bool             valid    = false;

    int visual_count() const
    {
        return starts.empty() ? 1 : static_cast<int>(starts.size());
    }
};

// ============================================================
//  排版引擎
// ============================================================
class TextLayout
{
public:
    TextLayout() = default;

    void attach(Otter::otterwindow* win, TextDocument* doc)
    {
        win_ = win;
        doc_ = doc;
        invalidate_all();
    }

    // ── 排版参数 ──
    void set_font(const std::wstring& family, float size)
    {
        if (fontFamily_ == family && fontSize_ == size) return;
        fontFamily_ = family;
        fontSize_   = size;
        invalidate_all();
    }

    // 只换字体不动字号 —— 构造期用，字号随后由 apply_metrics 按 DPI 定
    void set_font_family_only(const std::wstring& family)
    {
        if (fontFamily_ == family) return;
        fontFamily_ = family;
        invalidate_all();
    }

    void set_measure_width(float w)
    {
        if (w < 40.f) w = 40.f;
        if (measureWidth_ == w) return;
        measureWidth_ = w;
        invalidate_all();
    }

    void set_line_height(float lh)
    {
        lineHeight_ = lh > 0.f ? lh : fontSize_ * 1.85f;
    }

    float line_height()   const { return lineHeight_; }
    float font_size()     const { return fontSize_; }
    const std::wstring& font_family() const { return fontFamily_; }
    float measure_width() const { return measureWidth_; }

    // 供渲染使用的正文样式 —— 测量与绘制必须用同一个样式，否则光标会飘
    Otter::TextStyle text_style(Otter::Color color) const
    {
        Otter::TextStyle ts;
        ts.font_family = fontFamily_;
        ts.font_size   = fontSize_;
        ts.color       = color;
        ts.word_wrap   = false;   // 换行由本类自己算，不交给 DWrite
        ts.h_align     = Otter::TextStyle::HAlign::Left;
        ts.v_align     = Otter::TextStyle::VAlign::Top;
        ts.render_mode = Otter::TextStyle::RenderMode::ClearType;
        return ts;
    }

    // ── 失效控制 ──
    void invalidate_all()
    {
        wraps_.clear();
        prefixDirty_ = true;
        widthCache_.clear();
    }

    void invalidate_lines(int lo, int hi)
    {
        if (lo > hi) std::swap(lo, hi);
        if (lo < 0) lo = 0;
        for (int i = lo; i <= hi && i < static_cast<int>(wraps_.size()); ++i) {
            wraps_[static_cast<size_t>(i)].valid = false;
        }
        prefixDirty_ = true;
        widthCache_.clear();
    }

    // 每帧开头调一次：吸收文档的脏行标记
    void sync_with_document()
    {
        if (!doc_) return;

        int lineCount = doc_->line_count();
        if (static_cast<int>(wraps_.size()) != lineCount) {
            wraps_.resize(static_cast<size_t>(lineCount));
            prefixDirty_ = true;
        }

        int lo = 0;
        int hi = 0;
        if (doc_->take_dirty_lines(lo, hi)) {
            invalidate_lines(lo, hi);
        }
    }

    // ============================================================
    //  换行计算
    // ============================================================
    // 取某逻辑行的换行结果（按需计算并缓存）
    const LineWrap& wrap_of(int lineIdx)
    {
        static LineWrap kFallback;
        if (!doc_) return kFallback;

        int lineCount = doc_->line_count();
        if (lineIdx < 0 || lineIdx >= lineCount) return kFallback;

        if (static_cast<int>(wraps_.size()) != lineCount) {
            wraps_.resize(static_cast<size_t>(lineCount));
        }

        LineWrap& w = wraps_[static_cast<size_t>(lineIdx)];
        uint32_t rev = doc_->line_rev(lineIdx);

        if (w.valid && w.rev == rev && w.measureW == measureWidth_) return w;

        compute_wrap(lineIdx, w);
        w.rev      = rev;
        w.measureW = measureWidth_;
        w.valid    = true;
        prefixDirty_ = true;
        return w;
    }

    int visual_count_of(int lineIdx)
    {
        return wrap_of(lineIdx).visual_count();
    }

    // ============================================================
    //  视觉行 <-> 逻辑行映射
    // ============================================================
    // 全文视觉行总数
    int total_visual_lines()
    {
        rebuild_prefix_if_needed();
        return totalVisual_;
    }

    // 第 lineIdx 行之前累计的视觉行数
    int visual_offset_of_line(int lineIdx)
    {
        rebuild_prefix_if_needed();
        if (lineIdx <= 0) return 0;
        if (lineIdx >= static_cast<int>(prefix_.size())) {
            return prefix_.empty() ? 0 : prefix_.back();
        }
        return prefix_[static_cast<size_t>(lineIdx)];
    }

    // 视觉行号 -> (逻辑行, 该行内第几个视觉行)
    void visual_to_line(int visualIdx, int& outLine, int& outSub)
    {
        rebuild_prefix_if_needed();
        outLine = 0;
        outSub  = 0;
        if (!doc_ || prefix_.empty()) return;

        if (visualIdx < 0) visualIdx = 0;
        if (visualIdx >= totalVisual_) visualIdx = totalVisual_ > 0 ? totalVisual_ - 1 : 0;

        // prefix_ 单调递增，二分找所属逻辑行
        int lo = 0;
        int hi = static_cast<int>(prefix_.size()) - 1;
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            if (prefix_[static_cast<size_t>(mid)] <= visualIdx) lo = mid;
            else hi = mid - 1;
        }
        outLine = lo;
        outSub  = visualIdx - prefix_[static_cast<size_t>(lo)];
    }

    // (逻辑行, col) -> 该位置所在的行内视觉行下标
    int sub_line_of(int lineIdx, int col)
    {
        const LineWrap& w = wrap_of(lineIdx);
        if (w.starts.size() <= 1) return 0;

        int sub = 0;
        for (size_t i = 1; i < w.starts.size(); ++i) {
            if (col >= w.starts[i]) sub = static_cast<int>(i);
            else break;
        }
        return sub;
    }

    // 取某视觉行的字符区间 [begin, end)
    void visual_line_span(int lineIdx, int sub, int& begin, int& end)
    {
        const LineWrap& w = wrap_of(lineIdx);
        int len = doc_ ? doc_->line_length(lineIdx) : 0;

        if (w.starts.empty()) { begin = 0; end = len; return; }

        int n = static_cast<int>(w.starts.size());
        if (sub < 0) sub = 0;
        if (sub >= n) sub = n - 1;

        begin = w.starts[static_cast<size_t>(sub)];
        end   = (sub + 1 < n) ? w.starts[static_cast<size_t>(sub + 1)] : len;
        if (end < begin) end = begin;
    }

    // 取某视觉行的文本
    std::wstring visual_line_text(int lineIdx, int sub)
    {
        if (!doc_) return std::wstring();
        int b = 0;
        int e = 0;
        visual_line_span(lineIdx, sub, b, e);
        const std::wstring& s = doc_->line(lineIdx);
        if (b >= static_cast<int>(s.size())) return std::wstring();
        return s.substr(static_cast<size_t>(b), static_cast<size_t>(e - b));
    }

    // ============================================================
    //  位置 <-> 像素 双向映射
    // ============================================================
    // (line, col) -> 相对正文原点的 x 偏移
    float x_of_pos(int lineIdx, int col)
    {
        return x_of_pos_in_sub(lineIdx, sub_line_of(lineIdx, col), col);
    }

    // 指定视觉行求 x —— 画选区必须用这个而不是 x_of_pos。
    // x_of_pos 自己按 col 推 sub，画跨视觉行的选区时每行传的 col 可能
    // 落在别的 sub 上，推出来的就不是当前行的 x，多行选区会挤成一行
    float x_of_pos_in_sub(int lineIdx, int sub, int col)
    {
        if (!doc_) return 0.f;
        int b = 0;
        int e = 0;
        visual_line_span(lineIdx, sub, b, e);

        int c = col;
        if (c < b) c = b;
        if (c > e) c = e;
        if (c == b) return 0.f;

        const std::wstring& s = doc_->line(lineIdx);
        std::wstring prefix = s.substr(static_cast<size_t>(b), static_cast<size_t>(c - b));
        return measure(prefix);
    }

    // (line, col) -> 全局视觉行号
    int visual_index_of_pos(int lineIdx, int col)
    {
        return visual_offset_of_line(lineIdx) + sub_line_of(lineIdx, col);
    }

    // 视觉行 + x 像素 -> (line, col)。命中测试用
    Pos pos_from_visual_x(int visualIdx, float x)
    {
        if (!doc_) return Pos(0, 0);

        int lineIdx = 0;
        int sub     = 0;
        visual_to_line(visualIdx, lineIdx, sub);

        int b = 0;
        int e = 0;
        visual_line_span(lineIdx, sub, b, e);

        const std::wstring& s = doc_->line(lineIdx);
        if (e <= b) return Pos(lineIdx, b);
        if (x <= 0.f) return Pos(lineIdx, b);

        std::wstring seg = s.substr(static_cast<size_t>(b), static_cast<size_t>(e - b));
        float full = measure(seg);
        if (x >= full) {
            // 落在行尾之后：若该视觉行是软换行产生的，光标应停在末字符之前，
            // 否则会跳到下一视觉行首，造成"点右边却跑下一行"的错觉
            int endCol = e;
            bool softWrapped = (e < static_cast<int>(s.size()));
            if (softWrapped && endCol > b) --endCol;
            return Pos(lineIdx, endCol);
        }

        // 在段内二分找最接近的字符边界
        int lo = 0;
        int hi = static_cast<int>(seg.size());
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            float wLeft  = measure(seg.substr(0, static_cast<size_t>(mid)));
            float wRight = measure(seg.substr(0, static_cast<size_t>(mid + 1)));
            if (x < (wLeft + wRight) * 0.5f) hi = mid;
            else lo = mid + 1;
        }
        return Pos(lineIdx, b + lo);
    }

    // 上下方向键：在视觉行间移动，保持目标 x
    Pos move_vertical(Pos from, int deltaVisualLines, float desiredX)
    {
        if (!doc_) return from;
        int vi = visual_index_of_pos(from.line, from.col);
        int target = vi + deltaVisualLines;
        if (target < 0) return Pos(0, 0);
        int total = total_visual_lines();
        if (target >= total) return doc_->doc_end();
        return pos_from_visual_x(target, desiredX);
    }

    // 视觉行首 / 行尾（Home / End）
    Pos visual_line_begin(Pos p)
    {
        int sub = sub_line_of(p.line, p.col);
        int b = 0;
        int e = 0;
        visual_line_span(p.line, sub, b, e);
        return Pos(p.line, b);
    }

    Pos visual_line_end(Pos p)
    {
        if (!doc_) return p;
        int sub = sub_line_of(p.line, p.col);
        int b = 0;
        int e = 0;
        visual_line_span(p.line, sub, b, e);
        // 软换行行尾要退一格，避免落到下一视觉行首
        int len = doc_->line_length(p.line);
        if (e < len && e > b) return Pos(p.line, e - 1);
        return Pos(p.line, e);
    }

    // ============================================================
    //  文本宽度测量（带缓存）
    // ============================================================
    float measure(const std::wstring& s)
    {
        if (s.empty()) return 0.f;

        // 短串缓存命中率高（光标前缀、选区片段反复测量）
        if (s.size() <= 64u) {
            std::unordered_map<std::wstring, float>::iterator it = widthCache_.find(s);
            if (it != widthCache_.end()) return it->second;
        }

        float w = measure_uncached(s);

        if (s.size() <= 64u) {
            if (widthCache_.size() > 4096u) widthCache_.clear();
            widthCache_.emplace(s, w);
        }
        return w;
    }

private:
    // ============================================================
    //  实际测量 —— 走 Otter::measure_text（尊重完整 TextStyle）
    // ============================================================
    float measure_uncached(const std::wstring& s)
    {
        if (s.empty()) return 0.f;
        if (!win_) {
            // 无窗口（理论上不该发生）：粗略估算，中文按全宽
            float w = 0.f;
            for (size_t i = 0; i < s.size(); ++i) {
                w += is_cjk(s[i]) ? fontSize_ : fontSize_ * 0.55f;
            }
            return w;
        }

        Otter::TextStyle ts = text_style(Otter::Color::white());
        Otter::TextMetrics tm;
        // 注意：measure_text 对空串返回 false，上面已判空
        if (!Otter::measure_text(win_->renderer(), s, ts, tm, 0.f, 0.f)) return 0.f;
        return tm.width;
    }

    // ============================================================
    //  单行换行 —— 二分找断点
    // ============================================================
    void compute_wrap(int lineIdx, LineWrap& out)
    {
        out.starts.clear();
        out.starts.push_back(0);

        if (!doc_) return;
        const std::wstring& s = doc_->line(lineIdx);
        int len = static_cast<int>(s.size());
        if (len == 0) return;

        // 整行放得下就不用换行（最常见路径，一次测量搞定）
        if (measure(s) <= measureWidth_) return;

        int start = 0;
        int guard = 0;
        const int kGuardMax = len + 16;

        while (start < len && guard++ < kGuardMax) {
            int fit = find_fit_end(s, start, len);

            // fit = 从 start 起能放下的最大字符数末端（独占）
            if (fit <= start) fit = start + 1;   // 至少前进一格，避免死循环
            if (fit >= len) break;               // 剩余全放得下

            // 从 fit 回退到最近的合法断点
            int brk = back_off_to_break(s, start, fit);
            if (brk <= start) brk = fit;         // 找不到合法断点就硬断

            out.starts.push_back(brk);
            start = brk;
        }
    }

    // 二分：从 start 开始，最多能放多少字符（返回末端索引，独占）
    int find_fit_end(const std::wstring& s, int start, int len)
    {
        int lo = start + 1;
        int hi = len;
        int best = start + 1;

        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            std::wstring seg = s.substr(static_cast<size_t>(start),
                                        static_cast<size_t>(mid - start));
            if (measure(seg) <= measureWidth_) {
                best = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        return best;
    }

    // 从 fit 往左回退到最近的合法断点
    int back_off_to_break(const std::wstring& s, int start, int fit)
    {
        // 最多回退这么多字符，避免为了断点把行拉得过短
        int minKeep = start + 1;
        int limit = fit - 24;
        if (limit < minKeep) limit = minKeep;

        for (int i = fit; i > limit; --i) {
            wchar_t prev = s[static_cast<size_t>(i - 1)];
            wchar_t cur  = s[static_cast<size_t>(i)];
            if (can_break_between(prev, cur)) return i;
        }
        return fit;
    }

    // ============================================================
    //  视觉行前缀和
    // ============================================================
    void rebuild_prefix_if_needed()
    {
        if (!prefixDirty_ || !doc_) return;

        int lineCount = doc_->line_count();
        prefix_.assign(static_cast<size_t>(lineCount) + 1u, 0);

        int acc = 0;
        for (int i = 0; i < lineCount; ++i) {
            prefix_[static_cast<size_t>(i)] = acc;
            acc += wrap_of_no_dirty(i);
        }
        prefix_[static_cast<size_t>(lineCount)] = acc;
        totalVisual_ = acc;
        prefixDirty_ = false;
    }

    // 前缀和重建期间用：算视觉行数但不再触发 prefixDirty_
    int wrap_of_no_dirty(int lineIdx)
    {
        int lineCount = doc_->line_count();
        if (static_cast<int>(wraps_.size()) != lineCount) {
            wraps_.resize(static_cast<size_t>(lineCount));
        }
        LineWrap& w = wraps_[static_cast<size_t>(lineIdx)];
        uint32_t rev = doc_->line_rev(lineIdx);
        if (!w.valid || w.rev != rev || w.measureW != measureWidth_) {
            compute_wrap(lineIdx, w);
            w.rev      = rev;
            w.measureW = measureWidth_;
            w.valid    = true;
        }
        return w.visual_count();
    }

    Otter::otterwindow* win_ = nullptr;
    TextDocument*       doc_ = nullptr;

    std::wstring fontFamily_   = L"Microsoft YaHei";
    float        fontSize_     = 18.f;
    float        lineHeight_   = 33.f;
    float        measureWidth_ = 700.f;

    std::vector<LineWrap> wraps_;
    std::vector<int>      prefix_;
    int                   totalVisual_ = 0;
    bool                  prefixDirty_ = true;

    std::unordered_map<std::wstring, float> widthCache_;
};

} // namespace Otter::Text
