#pragma once
// ============================================================
//  TextDocument — 写作编辑器文档模型
//
//  设计要点：
//   1. 本文件【不依赖 Otter 与 Windows】，可脱离窗口做无头单元测试
//   2. 所有文本修改必须走 raw_insert / raw_erase 两个原语，
//      撤销记录与排版失效追踪都挂在这两处，别处不许直接改 lines_
//   3. 位置用 (line, col) 表示，col 以 wchar_t（UTF-16 码元）计
// ============================================================
#include <string>
#include <vector>
#include <cstdint>
#include <algorithm>

namespace Otter::Text
{

// ============================================================
//  位置与区间
// ============================================================
struct Pos
{
    int line = 0;
    int col  = 0;

    Pos() = default;
    Pos(int l, int c) : line(l), col(c) {}
};

inline bool operator==(const Pos& a, const Pos& b) { return a.line == b.line && a.col == b.col; }
inline bool operator!=(const Pos& a, const Pos& b) { return !(a == b); }
inline bool operator<(const Pos& a, const Pos& b)
{
    if (a.line != b.line) return a.line < b.line;
    return a.col < b.col;
}
inline bool operator<=(const Pos& a, const Pos& b) { return a < b || a == b; }
inline bool operator>(const Pos& a, const Pos& b)  { return b < a; }
inline bool operator>=(const Pos& a, const Pos& b) { return b <= a; }

struct Range
{
    Pos a;
    Pos b;

    Range() = default;
    Range(Pos s, Pos e) : a(s), b(e) {}

    bool empty() const { return a == b; }

    // 规范化：保证 a <= b
    Range normalized() const
    {
        if (a <= b) return *this;
        return Range(b, a);
    }
};

// ============================================================
//  撤销记录
// ============================================================
enum class EditKind : uint8_t
{
    Insert,
    Erase
};

// 删除方向 —— 决定连续删除时的合并拼接方向
enum class EraseDir : uint8_t
{
    None,       // 非连续删除（删选区等）
    Backward,   // Backspace，往左啃
    Forward     // Delete，原地往右啃
};

struct EditRecord
{
    EditKind     kind = EditKind::Insert;
    Pos          at;                    // 编辑起点
    std::wstring inserted;              // 新增文本
    std::wstring removed;               // 被删文本
    Pos          cursorBefore;          // 撤销后光标回到这
    Pos          cursorAfter;           // 重做后光标回到这
    Range        selBefore;             // 撤销后恢复的选区
    float        stamp    = 0.f;        // 累积秒数，用于合并时间窗判定
    EraseDir     eraseDir = EraseDir::None;
    bool         boundary = false;      // true = 不许与下一条合并
};

// ============================================================
//  字符分类工具
// ============================================================

// CJK 表意文字 / 假名 / 全角符号
inline bool is_cjk(wchar_t c)
{
    return (c >= 0x4E00 && c <= 0x9FFF)      // CJK 统一表意文字
        || (c >= 0x3400 && c <= 0x4DBF)      // 扩展 A
        || (c >= 0xF900 && c <= 0xFAFF)      // 兼容表意文字
        || (c >= 0x3040 && c <= 0x30FF)      // 平假名 / 片假名
        || (c >= 0x3000 && c <= 0x303F)      // CJK 标点
        || (c >= 0xFF00 && c <= 0xFFEF);     // 全角形式
}

// 拉丁单词构成字符（词跳转与断行都用它）
inline bool is_word_char(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return true;
    if (c >= L'a' && c <= L'z') return true;
    if (c >= L'A' && c <= L'Z') return true;
    if (c == L'_' || c == L'\'') return true;
    if (c >= 0x00C0 && c <= 0x024F) return true;   // 拉丁扩展（带音标字母）
    return false;
}

inline bool is_space_char(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == 0x3000;   // 含全角空格
}

inline bool is_high_surrogate(wchar_t c)
{
    return c >= 0xD800 && c <= 0xDBFF;
}

inline bool is_low_surrogate(wchar_t c)
{
    return c >= 0xDC00 && c <= 0xDFFF;
}

// 统计口径用：是否计入"字数"
inline bool is_countable(wchar_t c)
{
    return !is_space_char(c);
}

// ============================================================
//  字数统计结果
// ============================================================
struct WordStats
{
    int cjkChars    = 0;   // 中文字符数（写作者最关心的口径）
    int latinWords  = 0;   // 拉丁单词数
    int totalChars  = 0;   // 总字符数（不含空白）
    // 文档中的全部字符：中文、英文、标点、空格、制表符与换行都计入。
    // 文档内部把换行规范化为 LF，因此每个逻辑换行按一个字符计算。
    int allChars    = 0;
    int paragraphs  = 0;   // 非空段落数

    // 中文写作口径的"字数" = 汉字数 + 拉丁单词数
    int writing_count() const { return cjkChars + latinWords; }

    int character_count() const { return allChars; }
};

// ============================================================
//  大纲条目
// ============================================================
struct OutlineItem
{
    int          line  = 0;
    int          level = 1;   // 1 = 一级标题
    std::wstring title;
};

// ============================================================
//  文档
// ============================================================
class TextDocument
{
public:
    TextDocument()
    {
        lines_.push_back(std::wstring());
        lineRev_.push_back(1u);
    }

    // ── 内容访问 ──
    int line_count() const { return static_cast<int>(lines_.size()); }

    const std::wstring& line(int i) const
    {
        static const std::wstring kEmpty;
        if (i < 0 || i >= static_cast<int>(lines_.size())) return kEmpty;
        return lines_[i];
    }

    int line_length(int i) const { return static_cast<int>(line(i).size()); }

    // 行内容版本号 —— 排版缓存靠它判断失效
    uint32_t line_rev(int i) const
    {
        if (i < 0 || i >= static_cast<int>(lineRev_.size())) return 0u;
        return lineRev_[i];
    }

    // 结构版本号 —— 行数变化时递增，用于整体重排判定
    uint32_t structure_rev() const { return structureRev_; }

    // 全文导出（以 \n 连接）
    std::wstring text() const
    {
        std::wstring out;
        size_t total = 0;
        for (size_t i = 0; i < lines_.size(); ++i) total += lines_[i].size() + 1;
        out.reserve(total);
        for (size_t i = 0; i < lines_.size(); ++i) {
            if (i > 0) out.push_back(L'\n');
            out += lines_[i];
        }
        return out;
    }

    // 重置全文（载入文件用）—— 清空撤销栈，不产生撤销记录
    void reset_text(const std::wstring& t)
    {
        lines_.clear();
        split_into_lines(t, lines_);
        if (lines_.empty()) lines_.push_back(std::wstring());

        lineRev_.assign(lines_.size(), 1u);
        ++structureRev_;

        undo_.clear();
        redo_.clear();
        cursor_ = Pos(0, 0);
        sel_    = Range(cursor_, cursor_);
        dirty_  = false;
        pendingBoundary_ = true;
    }

    // ── 光标与选区 ──
    Pos  cursor() const { return cursor_; }
    void set_cursor(Pos p, bool extendSelection = false)
    {
        cursor_ = clamp_pos(p);
        if (extendSelection) {
            sel_.b = cursor_;
        } else {
            sel_ = Range(cursor_, cursor_);
        }
        // 光标移动打断撤销合并
        pendingBoundary_ = true;
    }

    // 对外一律返回钳制后的选区，保证与实际可编辑范围一致
    Range selection() const { return clamp_range(sel_).normalized(); }
    bool  has_selection() const { return !selection().empty(); }

    void set_selection(Range r)
    {
        // 必须钳制两端 —— 否则撤销记录里的 at 会与实际编辑位置不一致
        sel_    = clamp_range(r);
        cursor_ = sel_.b;
        pendingBoundary_ = true;
    }

    void clear_selection() { sel_ = Range(cursor_, cursor_); }

    void select_all()
    {
        int last = line_count() - 1;
        sel_ = Range(Pos(0, 0), Pos(last, line_length(last)));
        cursor_ = sel_.b;
        pendingBoundary_ = true;
    }

    std::wstring selected_text() const
    {
        return text_in_range(selection());
    }

    std::wstring text_in_range(Range r) const
    {
        Range n = r.normalized();
        if (n.empty()) return std::wstring();

        if (n.a.line == n.b.line) {
            const std::wstring& s = line(n.a.line);
            int a = clamp_col(n.a.line, n.a.col);
            int b = clamp_col(n.b.line, n.b.col);
            return s.substr(static_cast<size_t>(a), static_cast<size_t>(b - a));
        }

        std::wstring out;
        const std::wstring& first = line(n.a.line);
        int aCol = clamp_col(n.a.line, n.a.col);
        out += first.substr(static_cast<size_t>(aCol));
        for (int i = n.a.line + 1; i < n.b.line; ++i) {
            out.push_back(L'\n');
            out += line(i);
        }
        out.push_back(L'\n');
        int bCol = clamp_col(n.b.line, n.b.col);
        out += line(n.b.line).substr(0, static_cast<size_t>(bCol));
        return out;
    }

    // ── 脏标记 ──
    bool dirty() const { return dirty_; }
    void mark_saved() { dirty_ = false; pendingBoundary_ = true; }

    // 时间推进（撤销合并的时间窗依赖它）
    void advance_time(float dt) { clock_ += dt; }
    float clock() const { return clock_; }

    // 强制打断撤销合并（失焦、保存、执行命令前调用）
    void break_undo_merge() { pendingBoundary_ = true; }

    // ============================================================
    //  编辑操作（全部经由 raw_insert / raw_erase）
    // ============================================================

    // 在光标处插入文本；若有选区先删除
    void insert_text(const std::wstring& t)
    {
        if (t.empty()) return;

        Pos   cursorBefore = cursor_;
        Range selBefore    = selection();

        std::wstring removed;
        Pos at = cursor_;

        if (has_selection()) {
            removed = text_in_range(selBefore);
            at      = selBefore.a;
            raw_erase(selBefore);
        }

        Pos after = raw_insert(at, t);

        cursor_ = after;
        sel_    = Range(cursor_, cursor_);

        // 含换行或伴随删除选区的插入不参与合并
        bool atomic = removed.size() > 0 || t.find(L'\n') != std::wstring::npos;

        EditRecord rec;
        rec.kind         = EditKind::Insert;
        rec.at           = at;
        rec.inserted     = t;
        rec.removed      = removed;
        rec.cursorBefore = cursorBefore;
        rec.cursorAfter  = after;
        rec.selBefore    = selBefore;
        rec.stamp        = clock_;
        rec.boundary     = atomic;
        push_edit(rec, atomic);
    }

    // Backspace
    void erase_backward(bool byWord = false)
    {
        if (has_selection()) { erase_selection(); return; }

        Pos to = cursor_;
        Pos from = byWord ? word_start_before(cursor_) : prev_pos(cursor_);
        if (from == to) return;

        do_erase(Range(from, to), EraseDir::Backward, from);
    }

    // Delete
    void erase_forward(bool byWord = false)
    {
        if (has_selection()) { erase_selection(); return; }

        Pos from = cursor_;
        Pos to   = byWord ? word_end_after(cursor_) : next_pos(cursor_);
        if (from == to) return;

        do_erase(Range(from, to), EraseDir::Forward, from);
    }

    void erase_selection()
    {
        if (!has_selection()) return;
        Range n = selection();
        do_erase(n, EraseDir::None, n.a);
    }

    void erase_range(Range r)
    {
        Range n = clamp_range(r).normalized();
        if (n.empty()) return;
        do_erase(n, EraseDir::None, n.a);
    }

    // 替换区间（查找替换用）—— 原子操作
    void replace_range(Range r, const std::wstring& t)
    {
        Range n = clamp_range(r).normalized();

        Pos   cursorBefore = cursor_;
        Range selBefore    = selection();
        std::wstring removed = text_in_range(n);

        if (!n.empty()) raw_erase(n);
        Pos after = t.empty() ? n.a : raw_insert(n.a, t);

        cursor_ = after;
        sel_    = Range(cursor_, cursor_);

        EditRecord rec;
        rec.kind         = EditKind::Insert;
        rec.at           = n.a;
        rec.inserted     = t;
        rec.removed      = removed;
        rec.cursorBefore = cursorBefore;
        rec.cursorAfter  = after;
        rec.selBefore    = selBefore;
        rec.stamp        = clock_;
        rec.boundary     = true;
        push_edit(rec, true);
    }

    // ============================================================
    //  撤销 / 重做
    // ============================================================
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }

    bool undo()
    {
        if (undo_.empty()) return false;

        EditRecord rec = undo_.back();
        undo_.pop_back();

        // 逆操作：先撤销插入，再还原被删文本
        if (!rec.inserted.empty()) {
            Pos end = advance_by_text(rec.at, rec.inserted);
            raw_erase(Range(rec.at, end));
        }
        if (!rec.removed.empty()) {
            raw_insert(rec.at, rec.removed);
        }

        cursor_ = clamp_pos(rec.cursorBefore);
        sel_    = Range(clamp_pos(rec.selBefore.a), clamp_pos(rec.selBefore.b));

        redo_.push_back(rec);
        dirty_ = true;
        pendingBoundary_ = true;
        return true;
    }

    bool redo()
    {
        if (redo_.empty()) return false;

        EditRecord rec = redo_.back();
        redo_.pop_back();

        // 正操作：先删原文本，再插入新文本
        if (!rec.removed.empty()) {
            Pos end = advance_by_text(rec.at, rec.removed);
            raw_erase(Range(rec.at, end));
        }
        if (!rec.inserted.empty()) {
            raw_insert(rec.at, rec.inserted);
        }

        cursor_ = clamp_pos(rec.cursorAfter);
        sel_    = Range(cursor_, cursor_);

        undo_.push_back(rec);
        dirty_ = true;
        pendingBoundary_ = true;
        return true;
    }

    int undo_depth() const { return static_cast<int>(undo_.size()); }
    int redo_depth() const { return static_cast<int>(redo_.size()); }

    // ============================================================
    //  位置导航
    // ============================================================
    Pos clamp_pos(Pos p) const
    {
        Pos r = p;
        if (r.line < 0) r.line = 0;
        int last = line_count() - 1;
        if (r.line > last) r.line = last;
        if (r.col < 0) r.col = 0;
        int len = line_length(r.line);
        if (r.col > len) r.col = len;
        return r;
    }

    int clamp_col(int lineIdx, int col) const
    {
        if (col < 0) return 0;
        int len = line_length(lineIdx);
        return col > len ? len : col;
    }

    Range clamp_range(Range r) const
    {
        return Range(clamp_pos(r.a), clamp_pos(r.b));
    }

    Pos prev_pos(Pos p) const
    {
        Pos c = clamp_pos(p);
        if (c.col > 0) return Pos(c.line, c.col - 1);
        if (c.line > 0) return Pos(c.line - 1, line_length(c.line - 1));
        return c;
    }

    Pos next_pos(Pos p) const
    {
        Pos c = clamp_pos(p);
        if (c.col < line_length(c.line)) return Pos(c.line, c.col + 1);
        if (c.line < line_count() - 1) return Pos(c.line + 1, 0);
        return c;
    }

    Pos doc_begin() const { return Pos(0, 0); }
    Pos doc_end() const
    {
        int last = line_count() - 1;
        return Pos(last, line_length(last));
    }

    // 向左跳一个词的起点（Ctrl+← / Ctrl+Backspace）
    Pos word_start_before(Pos p) const
    {
        Pos c = clamp_pos(p);
        if (c.col == 0) {
            if (c.line == 0) return c;
            return Pos(c.line - 1, line_length(c.line - 1));
        }

        const std::wstring& s = line(c.line);
        int i = c.col;

        // 先跳过空白
        while (i > 0 && is_space_char(s[static_cast<size_t>(i - 1)])) --i;
        if (i == 0) return Pos(c.line, 0);

        wchar_t prev = s[static_cast<size_t>(i - 1)];
        if (is_cjk(prev)) {
            // 中文按单字跳（符合中文写作直觉）
            --i;
        } else if (is_word_char(prev)) {
            while (i > 0 && is_word_char(s[static_cast<size_t>(i - 1)])) --i;
        } else {
            // 连续标点作为一组
            while (i > 0) {
                wchar_t ch = s[static_cast<size_t>(i - 1)];
                if (is_word_char(ch) || is_cjk(ch) || is_space_char(ch)) break;
                --i;
            }
        }
        return Pos(c.line, i);
    }

    // 向右跳一个词的终点（Ctrl+→ / Ctrl+Delete）
    Pos word_end_after(Pos p) const
    {
        Pos c = clamp_pos(p);
        int len = line_length(c.line);
        if (c.col >= len) {
            if (c.line >= line_count() - 1) return c;
            return Pos(c.line + 1, 0);
        }

        const std::wstring& s = line(c.line);
        int i = c.col;

        wchar_t cur = s[static_cast<size_t>(i)];
        if (is_cjk(cur)) {
            ++i;
        } else if (is_word_char(cur)) {
            while (i < len && is_word_char(s[static_cast<size_t>(i)])) ++i;
        } else if (is_space_char(cur)) {
            while (i < len && is_space_char(s[static_cast<size_t>(i)])) ++i;
        } else {
            while (i < len) {
                wchar_t ch = s[static_cast<size_t>(i)];
                if (is_word_char(ch) || is_cjk(ch) || is_space_char(ch)) break;
                ++i;
            }
        }

        // 跳过尾随空白，让 Ctrl+→ 落在下一个词首
        while (i < len && is_space_char(s[static_cast<size_t>(i)])) ++i;
        return Pos(c.line, i);
    }

    // 双击选词
    Range word_range_at(Pos p) const
    {
        Pos c = clamp_pos(p);
        const std::wstring& s = line(c.line);
        int len = static_cast<int>(s.size());
        if (len == 0) return Range(c, c);

        int i = c.col;
        if (i >= len) i = len - 1;

        wchar_t ch = s[static_cast<size_t>(i)];

        if (is_cjk(ch)) {
            // 中文选连续的汉字串
            int a = i;
            int b = i + 1;
            while (a > 0 && is_cjk(s[static_cast<size_t>(a - 1)])) --a;
            while (b < len && is_cjk(s[static_cast<size_t>(b)])) ++b;
            return Range(Pos(c.line, a), Pos(c.line, b));
        }
        if (is_word_char(ch)) {
            int a = i;
            int b = i + 1;
            while (a > 0 && is_word_char(s[static_cast<size_t>(a - 1)])) --a;
            while (b < len && is_word_char(s[static_cast<size_t>(b)])) ++b;
            return Range(Pos(c.line, a), Pos(c.line, b));
        }
        if (is_space_char(ch)) {
            int a = i;
            int b = i + 1;
            while (a > 0 && is_space_char(s[static_cast<size_t>(a - 1)])) --a;
            while (b < len && is_space_char(s[static_cast<size_t>(b)])) ++b;
            return Range(Pos(c.line, a), Pos(c.line, b));
        }
        return Range(Pos(c.line, i), Pos(c.line, i + 1));
    }

    // 三击选整段
    Range paragraph_range_at(Pos p) const
    {
        Pos c = clamp_pos(p);
        return Range(Pos(c.line, 0), Pos(c.line, line_length(c.line)));
    }

    // ============================================================
    //  字数统计
    // ============================================================
    WordStats compute_stats() const
    {
        WordStats st;
        for (size_t li = 0; li < lines_.size(); ++li) {
            const std::wstring& s = lines_[li];

            bool hasContent = false;
            bool inLatin    = false;

            for (size_t i = 0; i < s.size(); ++i) {
                wchar_t c = s[i];
                // Windows wchar_t 是 UTF-16 码元。有效的代理项对表示一个
                // Unicode 字符，不能在状态栏里误算成两个。
                bool trailingSurrogate = i > 0u && is_low_surrogate(c)
                                      && is_high_surrogate(s[i - 1u]);
                if (!trailingSurrogate) ++st.allChars;

                if (!is_space_char(c)) {
                    if (!trailingSurrogate) ++st.totalChars;
                    hasContent = true;
                }

                if (is_cjk(c)) {
                    // 全角标点不计入字数
                    if (!is_cjk_punct(c)) ++st.cjkChars;
                    inLatin = false;
                } else if (is_word_char(c)) {
                    if (!inLatin) { ++st.latinWords; inLatin = true; }
                } else {
                    inLatin = false;
                }
            }
            if (hasContent) ++st.paragraphs;
        }

        // lines_ 用独立字符串保存每一行；相邻行之间隐含一个 LF。
        // 统计口径要求换行也算字符，因此补回这些逻辑换行。
        if (lines_.size() > 1u) {
            st.allChars += static_cast<int>(lines_.size() - 1u);
        }
        return st;
    }

    // 阅读时长（分钟），按中文 300 字/分钟
    float reading_minutes() const
    {
        WordStats st = compute_stats();
        return static_cast<float>(st.writing_count()) / 300.f;
    }

    // ============================================================
    //  查找
    // ============================================================
    // 从 from 之后找下一个匹配；找不到返回 false
    bool find_next(const std::wstring& needle, Pos from, bool caseSensitive,
                   bool wrapAround, Range& out) const
    {
        if (needle.empty()) return false;

        std::wstring pat = caseSensitive ? needle : to_lower(needle);
        Pos start = clamp_pos(from);

        for (int li = start.line; li < line_count(); ++li) {
            std::wstring hay = caseSensitive ? line(li) : to_lower(line(li));
            size_t off = (li == start.line) ? static_cast<size_t>(start.col) : 0u;
            if (off > hay.size()) continue;
            size_t hit = hay.find(pat, off);
            if (hit != std::wstring::npos) {
                out = Range(Pos(li, static_cast<int>(hit)),
                            Pos(li, static_cast<int>(hit + pat.size())));
                return true;
            }
        }

        if (!wrapAround) return false;

        // 绕回开头再找到 start 所在行
        for (int li = 0; li <= start.line && li < line_count(); ++li) {
            std::wstring hay = caseSensitive ? line(li) : to_lower(line(li));
            size_t hit = hay.find(pat);
            if (hit != std::wstring::npos) {
                out = Range(Pos(li, static_cast<int>(hit)),
                            Pos(li, static_cast<int>(hit + pat.size())));
                return true;
            }
        }
        return false;
    }

    bool find_prev(const std::wstring& needle, Pos from, bool caseSensitive,
                   bool wrapAround, Range& out) const
    {
        if (needle.empty()) return false;

        std::wstring pat = caseSensitive ? needle : to_lower(needle);
        Pos start = clamp_pos(from);

        for (int li = start.line; li >= 0; --li) {
            std::wstring hay = caseSensitive ? line(li) : to_lower(line(li));
            size_t limit = (li == start.line) ? static_cast<size_t>(start.col) : hay.size();
            if (limit == 0 && li == start.line) continue;
            size_t hit = hay.rfind(pat, limit == 0 ? 0 : limit - 1);
            if (hit != std::wstring::npos && hit + pat.size() <= limit) {
                out = Range(Pos(li, static_cast<int>(hit)),
                            Pos(li, static_cast<int>(hit + pat.size())));
                return true;
            }
        }

        if (!wrapAround) return false;

        for (int li = line_count() - 1; li >= start.line; --li) {
            std::wstring hay = caseSensitive ? line(li) : to_lower(line(li));
            size_t hit = hay.rfind(pat);
            if (hit != std::wstring::npos) {
                out = Range(Pos(li, static_cast<int>(hit)),
                            Pos(li, static_cast<int>(hit + pat.size())));
                return true;
            }
        }
        return false;
    }

    // 收集全部匹配（高亮所有匹配用）
    std::vector<Range> find_all(const std::wstring& needle, bool caseSensitive,
                                int limit = 5000) const
    {
        std::vector<Range> out;
        if (needle.empty()) return out;

        std::wstring pat = caseSensitive ? needle : to_lower(needle);
        for (int li = 0; li < line_count(); ++li) {
            std::wstring hay = caseSensitive ? line(li) : to_lower(line(li));
            size_t off = 0;
            while (true) {
                size_t hit = hay.find(pat, off);
                if (hit == std::wstring::npos) break;
                out.push_back(Range(Pos(li, static_cast<int>(hit)),
                                    Pos(li, static_cast<int>(hit + pat.size()))));
                if (static_cast<int>(out.size()) >= limit) return out;
                off = hit + pat.size();
            }
        }
        return out;
    }

    // 全部替换，返回替换次数（单条撤销记录）
    int replace_all(const std::wstring& needle, const std::wstring& repl, bool caseSensitive)
    {
        if (needle.empty()) return 0;

        std::vector<Range> hits = find_all(needle, caseSensitive);
        if (hits.empty()) return 0;

        Pos   cursorBefore = cursor_;
        Range selBefore    = selection();
        std::wstring wholeBefore = text();

        // 从后往前替换，避免前面的改动影响后面的位置
        for (size_t i = hits.size(); i > 0; --i) {
            Range r = hits[i - 1];
            raw_erase(r);
            if (!repl.empty()) raw_insert(r.a, repl);
        }

        std::wstring wholeAfter = text();

        // 整篇替换记成一条覆盖全文的记录 —— 简单且撤销绝对正确
        EditRecord rec;
        rec.kind         = EditKind::Insert;
        rec.at           = Pos(0, 0);
        rec.inserted     = wholeAfter;
        rec.removed      = wholeBefore;
        rec.cursorBefore = cursorBefore;
        rec.cursorAfter  = clamp_pos(cursor_);
        rec.selBefore    = selBefore;
        rec.stamp        = clock_;
        rec.boundary     = true;
        push_edit(rec, true);

        cursor_ = clamp_pos(cursor_);
        sel_    = Range(cursor_, cursor_);
        return static_cast<int>(hits.size());
    }

    // ============================================================
    //  章节大纲
    // ============================================================
    // 识别 Markdown 式 # 标题，以及"第N章/节/回/卷"这类中文章节行
    std::vector<OutlineItem> compute_outline() const
    {
        std::vector<OutlineItem> out;
        for (int li = 0; li < line_count(); ++li) {
            const std::wstring& s = lines_[static_cast<size_t>(li)];
            if (s.empty()) continue;

            size_t i = 0;
            while (i < s.size() && is_space_char(s[i])) ++i;
            if (i >= s.size()) continue;

            // Markdown 标题
            if (s[i] == L'#') {
                int level = 0;
                size_t j = i;
                while (j < s.size() && s[j] == L'#') { ++level; ++j; }
                if (level <= 6 && j < s.size() && is_space_char(s[j])) {
                    while (j < s.size() && is_space_char(s[j])) ++j;
                    OutlineItem it;
                    it.line  = li;
                    it.level = level;
                    it.title = s.substr(j);
                    if (!it.title.empty()) out.push_back(it);
                    continue;
                }
            }

            // 中文章节行：以"第"开头且含章/节/回/卷/篇，且整行较短
            if (s[i] == L'第' && s.size() - i <= 40) {
                size_t k = s.find_first_of(L"章节回卷篇", i);
                if (k != std::wstring::npos && k - i <= 8) {
                    OutlineItem it;
                    it.line  = li;
                    it.level = 1;
                    it.title = s.substr(i);
                    out.push_back(it);
                    continue;
                }
            }
        }
        return out;
    }

    // ============================================================
    //  排版失效追踪（供 TextLayout 消费）
    // ============================================================
    bool take_dirty_lines(int& lo, int& hi)
    {
        if (!hasDirtyLines_) return false;
        lo = dirtyLo_;
        hi = dirtyHi_;
        hasDirtyLines_ = false;
        dirtyLo_ = 0;
        dirtyHi_ = 0;
        return true;
    }

private:
    // ============================================================
    //  编辑原语 —— 唯一允许修改 lines_ 的两个函数
    // ============================================================

    // 在 p 处插入（text 可含 \n），返回插入后的末尾位置
    Pos raw_insert(Pos p, const std::wstring& text)
    {
        Pos c = clamp_pos(p);
        if (text.empty()) return c;

        std::vector<std::wstring> parts;
        split_into_lines(text, parts);

        const std::wstring& cur = lines_[static_cast<size_t>(c.line)];
        std::wstring head = cur.substr(0, static_cast<size_t>(c.col));
        std::wstring tail = cur.substr(static_cast<size_t>(c.col));

        if (parts.size() == 1) {
            // 单行插入 —— 最常见路径，只动一行
            lines_[static_cast<size_t>(c.line)] = head + parts[0] + tail;
            bump_line(c.line);
            mark_dirty_range(c.line, c.line);
            dirty_ = true;
            return Pos(c.line, static_cast<int>(head.size() + parts[0].size()));
        }

        // 多行插入
        lines_[static_cast<size_t>(c.line)] = head + parts[0];
        bump_line(c.line);

        std::vector<std::wstring> mid;
        mid.reserve(parts.size() - 1);
        for (size_t i = 1; i < parts.size(); ++i) mid.push_back(parts[i]);
        mid.back() += tail;

        lines_.insert(lines_.begin() + c.line + 1, mid.begin(), mid.end());
        lineRev_.insert(lineRev_.begin() + c.line + 1, mid.size(), 1u);

        ++structureRev_;
        mark_dirty_range(c.line, static_cast<int>(lines_.size()) - 1);
        dirty_ = true;

        int endLine = c.line + static_cast<int>(parts.size()) - 1;
        int endCol  = static_cast<int>(parts.back().size());
        return Pos(endLine, endCol);
    }

    // 删除 [r.a, r.b)，返回被删掉的文本
    std::wstring raw_erase(Range r)
    {
        Range n = r.normalized();
        if (n.empty()) return std::wstring();

        std::wstring removed = text_in_range(n);

        int aCol = clamp_col(n.a.line, n.a.col);
        int bCol = clamp_col(n.b.line, n.b.col);

        if (n.a.line == n.b.line) {
            std::wstring& s = lines_[static_cast<size_t>(n.a.line)];
            s.erase(static_cast<size_t>(aCol), static_cast<size_t>(bCol - aCol));
            bump_line(n.a.line);
            mark_dirty_range(n.a.line, n.a.line);
            dirty_ = true;
            return removed;
        }

        // 跨行删除：首行头 + 末行尾拼成一行，中间行整体移除
        std::wstring head = lines_[static_cast<size_t>(n.a.line)].substr(0, static_cast<size_t>(aCol));
        std::wstring tail = lines_[static_cast<size_t>(n.b.line)].substr(static_cast<size_t>(bCol));

        lines_[static_cast<size_t>(n.a.line)] = head + tail;
        bump_line(n.a.line);

        lines_.erase(lines_.begin() + n.a.line + 1, lines_.begin() + n.b.line + 1);
        lineRev_.erase(lineRev_.begin() + n.a.line + 1, lineRev_.begin() + n.b.line + 1);

        ++structureRev_;
        mark_dirty_range(n.a.line, static_cast<int>(lines_.size()) - 1);
        dirty_ = true;
        return removed;
    }

    // ── 删除的统一入口（压撤销记录） ──
    void do_erase(Range r, EraseDir dir, Pos cursorAfter)
    {
        Pos   cursorBefore = cursor_;
        Range selBefore    = selection();

        std::wstring removed = raw_erase(r);
        if (removed.empty()) return;

        cursor_ = clamp_pos(cursorAfter);
        sel_    = Range(cursor_, cursor_);

        // 跨行删除与删选区不参与合并
        bool atomic = (dir == EraseDir::None)
                   || removed.find(L'\n') != std::wstring::npos;

        EditRecord rec;
        rec.kind         = EditKind::Erase;
        rec.at           = r.normalized().a;
        rec.removed      = removed;
        rec.cursorBefore = cursorBefore;
        rec.cursorAfter  = cursor_;
        rec.selBefore    = selBefore;
        rec.stamp        = clock_;
        rec.eraseDir     = dir;
        rec.boundary     = atomic;
        push_edit(rec, atomic);
    }

    // ============================================================
    //  撤销记录入栈与合并
    // ============================================================
    void push_edit(const EditRecord& rec, bool atomic)
    {
        redo_.clear();

        bool merged = false;
        if (!atomic && !pendingBoundary_ && !undo_.empty()) {
            EditRecord& prev = undo_.back();
            if (!prev.boundary && try_merge(prev, rec)) merged = true;
        }

        if (!merged) {
            undo_.push_back(rec);
            if (static_cast<int>(undo_.size()) > kMaxUndo) {
                undo_.erase(undo_.begin());
            }
        }

        pendingBoundary_ = atomic;
    }

    // 合并判定 —— 时间窗 0.6s + 位置连续 + 同类型
    bool try_merge(EditRecord& prev, const EditRecord& rec)
    {
        if (rec.stamp - prev.stamp >= kMergeWindow) return false;
        if (prev.kind != rec.kind) return false;

        if (rec.kind == EditKind::Insert) {
            if (!prev.removed.empty() || !rec.removed.empty()) return false;
            if (prev.inserted.size() >= kMaxMergeLen) return false;
            if (rec.inserted.find(L'\n') != std::wstring::npos) return false;
            // 新插入起点必须正好接在上一条插入的末尾
            Pos prevEnd = advance_by_text(prev.at, prev.inserted);
            if (!(prevEnd == rec.at)) return false;

            prev.inserted   += rec.inserted;
            prev.cursorAfter = rec.cursorAfter;
            prev.stamp       = rec.stamp;
            return true;
        }

        // 删除合并 —— 方向必须一致
        if (prev.eraseDir != rec.eraseDir) return false;
        if (prev.removed.size() >= kMaxMergeLen) return false;
        if (rec.removed.find(L'\n') != std::wstring::npos) return false;

        if (rec.eraseDir == EraseDir::Backward) {
            // 往左啃：新删除的末端要接上上一条的起点
            Pos recEnd = advance_by_text(rec.at, rec.removed);
            if (!(recEnd == prev.at)) return false;
            prev.removed     = rec.removed + prev.removed;
            prev.at          = rec.at;
            prev.cursorAfter = rec.cursorAfter;
            prev.stamp       = rec.stamp;
            return true;
        }

        if (rec.eraseDir == EraseDir::Forward) {
            // 原地往右啃：起点相同
            if (!(rec.at == prev.at)) return false;
            prev.removed    += rec.removed;
            prev.cursorAfter = rec.cursorAfter;
            prev.stamp       = rec.stamp;
            return true;
        }

        return false;
    }

    // ============================================================
    //  辅助
    // ============================================================
    void bump_line(int i)
    {
        if (i >= 0 && i < static_cast<int>(lineRev_.size())) ++lineRev_[static_cast<size_t>(i)];
    }

    void mark_dirty_range(int lo, int hi)
    {
        if (lo > hi) std::swap(lo, hi);
        if (!hasDirtyLines_) {
            dirtyLo_ = lo;
            dirtyHi_ = hi;
            hasDirtyLines_ = true;
            return;
        }
        if (lo < dirtyLo_) dirtyLo_ = lo;
        if (hi > dirtyHi_) dirtyHi_ = hi;
    }

    // 从 p 出发，走过 text 后到达的位置
    static Pos advance_by_text(Pos p, const std::wstring& text)
    {
        int line = p.line;
        int col  = p.col;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == L'\n') { ++line; col = 0; }
            else ++col;
        }
        return Pos(line, col);
    }

    // 按 \n 切分；同时吸收 \r（\r\n 与孤立 \r 都当换行）
    static void split_into_lines(const std::wstring& t, std::vector<std::wstring>& out)
    {
        std::wstring cur;
        for (size_t i = 0; i < t.size(); ++i) {
            wchar_t c = t[i];
            if (c == L'\n') {
                out.push_back(cur);
                cur.clear();
            } else if (c == L'\r') {
                out.push_back(cur);
                cur.clear();
                if (i + 1 < t.size() && t[i + 1] == L'\n') ++i;
            } else {
                cur.push_back(c);
            }
        }
        out.push_back(cur);
    }

    static std::wstring to_lower(const std::wstring& s)
    {
        std::wstring r = s;
        for (size_t i = 0; i < r.size(); ++i) {
            wchar_t c = r[i];
            if (c >= L'A' && c <= L'Z') r[i] = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return r;
    }

    static bool is_cjk_punct(wchar_t c)
    {
        if (c >= 0x3000 && c <= 0x303F) return true;   // 、。〈〉《》「」『』【】
        if (c >= 0xFF01 && c <= 0xFF20) return true;   // ！＂＃…／：；＜＝＞？＠
        if (c >= 0xFF3B && c <= 0xFF40) return true;
        if (c >= 0xFF5B && c <= 0xFF65) return true;
        return false;
    }

    static constexpr int   kMaxUndo     = 500;
    static constexpr float kMergeWindow = 0.6f;   // 秒
    static constexpr size_t kMaxMergeLen = 120u;

    std::vector<std::wstring> lines_;
    std::vector<uint32_t>     lineRev_;
    uint32_t                  structureRev_ = 1u;

    Pos   cursor_;
    Range sel_;

    std::vector<EditRecord> undo_;
    std::vector<EditRecord> redo_;

    float clock_           = 0.f;
    bool  dirty_           = false;
    bool  pendingBoundary_ = true;

    bool hasDirtyLines_ = false;
    int  dirtyLo_       = 0;
    int  dirtyHi_       = 0;
};

} // namespace Otter::Text
