#pragma once
// ============================================================
//  TextInput — 中文输入体验（纯逻辑）
//
//  本文件【不依赖 Otter 与 Windows】，所有函数都可脱离窗口做
//  无头单元测试（tests/test_text_input.cpp）。
//
//  只依赖 TextDocument（它同样无 Otter 无 Windows），因为
//  apply_char 要把"这次按键到底做什么"的**执行**也落在这里 ——
//  决策与执行同源，EditorView::handle_char 只是薄薄一层委托。
//
//  四件事：
//   1. 成对标点 —— 敲（ 自动插（），光标落中间，一条撤销记录
//   2. 选区包裹 —— 有选区时敲左半边，包住选区而不是替换
//   3. 中英自动空格 —— 汉字与拉丁字母/数字之间补半角空格
//   4. 段首缩进 —— Enter 换行自动带两个全角空格，与 Tab 共用一个开关
//
//  外加：全/半角标点批量转换（convert_punct，作用于选区或全文）
//
//  不做什么（有意为之）：
//   - IME 上屏与粘贴不经过这里（commit_ime_text / paste 直接
//     insert_text），智能标点只作用于逐个敲出来的字符
//   - Backspace 不成对删（VS Code 会，但写小说的人更常想先删一个）
// ============================================================
#include "OtterTextDocument.h"

#include <string>

namespace Otter::Text
{
namespace TextInput
{

// ============================================================
//  开关 —— 四项各自独立，§2.2 设置面板落配置时整组读写
// ============================================================
struct Options
{
    bool autoPairedPunct = true;   // 成对标点
    bool wrapSelection   = true;   // 选区包裹（依赖 autoPairedPunct）
    bool autoSpace       = true;   // 中英自动空格
    bool autoIndent      = true;   // 段首缩进（Enter 与 Tab 共用）
};

// ============================================================
//  字符分类
// ============================================================

// 汉字 / 假名等"内容字符"。注意不能直接复用 TextDocument::is_cjk ——
// 它把全角标点（0x3000-0x303F、0xFF00-0xFFEF）也算进去了，
// 那会把"中。"和"a"之间也补上空格。自动空格只认内容字符
inline bool is_cjk_content(wchar_t c)
{
    return (c >= 0x4E00 && c <= 0x9FFF)      // CJK 统一表意文字
        || (c >= 0x3400 && c <= 0x4DBF)      // 扩展 A
        || (c >= 0xF900 && c <= 0xFAFF)      // 兼容表意文字
        || (c >= 0x3040 && c <= 0x30FF);     // 平假名 / 片假名
}

// 拉丁字母与数字（自动空格与英文撇号识别共用）
inline bool is_latin_or_digit(wchar_t c)
{
    return (c >= L'a' && c <= L'z')
        || (c >= L'A' && c <= L'Z')
        || (c >= L'0' && c <= L'9');
}

// ============================================================
//  成对标点
// ============================================================

// 左半边 → 右半边；不是左半边返回 0
//
// 全角八对 + 半角三对。半角也补的原因是存量文本（尤其是从网上
// 复制来的）常带半角括号，编辑时越界跳过对它们同样有意义
inline wchar_t closing_for(wchar_t open)
{
    switch (open) {
    case L'（': return L'）';
    case L'「': return L'」';
    case L'《': return L'》';
    case L'【': return L'】';
    case L'“': return L'”';
    case L'‘': return L'’';
    case L'(': return L')';
    case L'[': return L']';
    case L'{': return L'}';
    default:   return 0;
    }
}

// 这个字符是右半边标点吗（越界跳过的判据）
inline bool is_closing_punct(wchar_t c)
{
    switch (c) {
    case L'）': case L'」': case L'》': case L'【': case L'”': case L'’':
    case L')': case L']': case L'}':
    case L'"': case L'\'':
        return true;
    default:
        return false;
    }
}

// ============================================================
//  自动空格
//
//  规则（Pangu.js 同款）：CJK 内容字符 与 拉丁字母/数字 相邻就补空格。
//  注意这里【数字也算】 —— 如果写"第3章"觉得别扭，把 is_latin_or_digit
//  里的数字分支去掉即可，其余不用动
// ============================================================
inline bool needs_cjk_latin_space(wchar_t prev, wchar_t cur)
{
    return (is_cjk_content(prev) && is_latin_or_digit(cur))
        || (is_latin_or_digit(prev) && is_cjk_content(cur));
}

// ============================================================
//  全 / 半角标点批量转换
//
//  转的是标点，汉字、字母、数字一概不动。引号没法单字符映射
//  （" 在中文里要分“和”），所以按前文猜开口/闭口：
//  前一个字符是空白、行首、或开头的标点时是开口引号，否则闭口。
//  don't 这类英文缩写里的撇号（两边都是字母）保持半角原样
// ============================================================

// 半角单字符标点 → 全角；无对应返回 0
inline wchar_t full_width_of(wchar_t c)
{
    switch (c) {
    case L',': return L'，';
    case L'.': return L'。';
    case L'?': return L'？';
    case L'!': return L'！';
    case L';': return L'；';
    case L':': return L'：';
    case L'(': return L'（';
    case L')': return L'）';
    case L'[': return L'【';
    case L']': return L'】';
    case L'{': return L'｛';
    case L'}': return L'｝';
    case L'~': return L'～';
    default:   return 0;
    }
}

// 全角 → 半角；无对应返回 0
inline wchar_t half_width_of(wchar_t c)
{
    switch (c) {
    case L'，': return L',';
    case L'。': return L'.';
    case L'？': return L'?';
    case L'！': return L'!';
    case L'；': return L';';
    case L'：': return L':';
    case L'（': return L'(';
    case L'）': return L')';
    case L'【': return L'[';
    case L'】': return L']';
    case L'｛': return L'{';
    case L'｝': return L'}';
    case L'～': return L'~';
    default:   return 0;
    }
}

// 引号开口/闭口的判据，三段式：
//  1. 前一个是空白/行首/开标点（含半角版本 —— 转换输入里引号前面的
//     标点还是半角的）=> 明确开口
//  2. 前一个是闭标点 => 明确闭口
//  3. 前一个是内容字符（"他说'好'" 里的 说）=> 单看前面猜不出来，
//     由 convert_punct 用交替状态决定（上一对开口 → 这个闭口）
inline bool quote_clear_open(wchar_t prev)
{
    if (prev == 0) return true;
    if (is_space_char(prev)) return true;
    switch (prev) {
    case L'（': case L'【': case L'「': case L'《': case L'｛':
    case L'“': case L'‘':
    case L'—': case L'·': case L'、':
    case L'，': case L'。': case L'！': case L'？': case L'：': case L'；':
    case L':': case L',': case L';': case L'!': case L'?':
    case L'(': case L'[': case L'{': case L'.':
        return true;
    default:
        return false;
    }
}

inline bool quote_clear_close(wchar_t prev)
{
    switch (prev) {
    case L'）': case L'】': case L'」': case L'》': case L'｝':
    case L'”': case L'’':
    case L')': case L']': case L'}':
        return true;
    default:
        return false;
    }
}

inline std::wstring convert_punct(const std::wstring& s, bool toFullWidth)
{
    std::wstring out;
    out.reserve(s.size());

    // 交替状态：上一对引号是开口还是闭口。内容字符后的引号靠它猜
    // （"他说'好'还有'坏'"：前一个是 说 猜不出，按 开-闭-开-闭 交替）。
    // 英文缩写撇号不参与交替 —— 它不是引号，不改状态
    bool lastQuoteOpen = false;

    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];

        if (!toFullWidth) {
            wchar_t h = half_width_of(c);
            if (h != 0) { out.push_back(h); continue; }
            if (c == L'“' || c == L'”') { out.push_back(L'"'); continue; }
            if (c == L'‘' || c == L'’') { out.push_back(L'\''); continue; }
            out.push_back(c);
            continue;
        }

        // 半角引号按上下文挑开口/闭口
        wchar_t prev = i == 0 ? 0 : s[i - 1];
        if (c == L'"' || c == L'\'') {
            wchar_t next = i + 1 < s.size() ? s[i + 1] : 0;
            // 英文缩写撇号（don't、women's）不是引号，保持半角
            if (c == L'\'' && is_latin_or_digit(prev) && is_latin_or_digit(next)) {
                out.push_back(c);
                continue;
            }

            bool open;
            if (quote_clear_open(prev)) {
                open = true;
            } else if (quote_clear_close(prev)) {
                open = false;
            } else {
                lastQuoteOpen = !lastQuoteOpen;   // 歧义：交替
                open = lastQuoteOpen;
            }
            lastQuoteOpen = open;

            out.push_back(open ? (c == L'"' ? L'“' : L'‘')
                               : (c == L'"' ? L'”' : L'’'));
            continue;
        }

        wchar_t f = full_width_of(c);
        out.push_back(f != 0 ? f : c);
    }
    return out;
}

// ============================================================
//  越界跳过的判据
//
//  敲的字符是右半边标点、且下一个字符恰好是同款 —— 说明光标正站在
//  自动补的那对里面，继续敲就该跨过去（VS Code 同款行为）
// ============================================================
inline bool is_overtype(wchar_t typed, wchar_t nextInDoc)
{
    if (typed == 0 || typed != nextInDoc) return false;
    return is_closing_punct(typed);
}

// ============================================================
//  插入计划 —— "这次按键到底做什么"，纯计算
//
//  成对标点、选区包裹、自动空格、越界跳过都先在这里定案，
//  apply_char 只负责执行。这样四件事的任何组合都能无头验证
// ============================================================
struct InsertPlan
{
    std::wstring text;        // 要插进文档的串（空 = 不插）
    bool         skipChar = false;  // 越界：光标直接越过下一个字符
    int          caretBack = 0;     // 插入后光标回退 N 个字符（成对时 1）
};

inline InsertPlan plan_char(wchar_t ch, wchar_t prev, wchar_t next,
                            bool hasSelection, const std::wstring& selText,
                            const Options& opt)
{
    InsertPlan p;

    if (opt.autoPairedPunct) {
        if (hasSelection) {
            // 有选区时唯一的智能是包裹 —— 圈住一句话上引号。
            // 包裹关掉就退回普通替换：敲（ 只是把选区换成（，
            // 绝不能插整对把选中的文字吞掉
            if (opt.wrapSelection) {
                wchar_t close = closing_for(ch);
                if (close != 0) {
                    p.text = std::wstring(1, ch) + selText + close;
                    return p;   // 光标落在包裹完的末尾
                }
            }
        } else {
            wchar_t close = closing_for(ch);
            if (close != 0) {
                p.text = std::wstring(1, ch) + close;
                p.caretBack = 1;
                return p;
            }
            // 在自动补的右括号前敲同一个右括号 => 跨过去而不是插出两个
            if (is_overtype(ch, next)) {
                p.skipChar = true;
                return p;
            }
        }
    }

    std::wstring t(1, ch);
    if (opt.autoSpace && needs_cjk_latin_space(prev, ch)) {
        t = L" " + t;
    }
    p.text = t;
    return p;
}

// ============================================================
//  光标前后字符（TextDocument 只给位置，字符要自己取）
//
//  col 以 UTF-16 码元计，取 s[p.col] 天然安全：p 是钳制过的位置，
//  且 p != c 保证 p.col 一定落在行内
// ============================================================
inline wchar_t char_before(const TextDocument& doc, Pos c)
{
    Pos p = doc.prev_pos(c);
    if (p == c) return 0;   // 文档开头
    const std::wstring& l = doc.line(p.line);
    // 光标在行首时 prev_pos 落在上一行的行尾"换行位"（col == 行长），
    // 那里没有字符 —— 跨界按无字符处理（不补空格、不越界跳过）
    if (p.col >= static_cast<int>(l.size())) return 0;
    return l[static_cast<size_t>(p.col)];
}

inline wchar_t char_after(const TextDocument& doc, Pos c)
{
    Pos p = doc.next_pos(c);
    if (p == c) return 0;   // 文档末尾
    if (p.line != c.line) return 0;   // 光标在行尾，后面是换行
    const std::wstring& l = doc.line(c.line);
    return l[static_cast<size_t>(c.col)];
}

// ============================================================
//  执行一次字符输入（EditorView::handle_char 走的就是这条）
//
//  返回 false = 这不是文本输入（控制字符等），调用方转给按键路径
//
//  撤销记录规则（依赖 TextDocument 的合并机制）：
//   - 成对标点：整对一次 insert_text = 一条记录；回退光标的
//     set_cursor 会置 pendingBoundary_，后续中间的打字自成一条
//   - 选区包裹：replace_range 恒原子 = 一条记录，撤销还原选区
//   - 越界跳过：只动光标，不产生记录
// ============================================================
inline bool apply_char(TextDocument& doc, wchar_t ch, const Options& opt)
{
    if (ch < 32 && ch != L'\t') return false;

    if (ch == L'\t') {
        // 中文写作习惯：Tab 插全角空格缩进（与 Enter 段首缩进共用一个开关；
        // 关掉开关就插真正的制表符，文本文件里无害）
        doc.insert_text(opt.autoIndent ? L"　　" : L"\t");
        return true;
    }

    Pos c = doc.cursor();
    wchar_t prev = char_before(doc, c);
    wchar_t next = char_after(doc, c);

    bool hasSel = doc.has_selection();
    InsertPlan p = plan_char(ch, prev, next, hasSel,
                             hasSel ? doc.selected_text() : std::wstring(),
                             opt);

    if (p.skipChar) {
        doc.set_cursor(doc.next_pos(c));
        return true;
    }

    if (!p.text.empty()) {
        doc.insert_text(p.text);
        if (p.caretBack > 0) {
            // 光标落回成对的中间。插入后光标在末尾，往回退一步
            doc.set_cursor(doc.prev_pos(doc.cursor()));
        }
    }
    return true;
}

// ============================================================
//  Enter 的插入内容 —— 段首缩进与换行必须同一条撤销记录，
//  所以拼成一个串交给 insert_text，而不是插两次
// ============================================================
inline std::wstring newline_text(const Options& opt)
{
    return opt.autoIndent ? L"\n　　" : L"\n";
}

} // namespace TextInput
} // namespace Otter::Text
