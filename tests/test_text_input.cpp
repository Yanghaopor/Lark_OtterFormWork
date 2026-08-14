// ============================================================
//  TextInput — 中文输入体验
//
//  纯逻辑层，不需要窗口：TextInput.h 只依赖 TextDocument.h，
//  两者都无 Otter 无 Windows。
//
//  覆盖：
//   [1] 成对标点表（8 全角 + 3 半角，非成对返回 0）
//   [2] 自动空格判据（汉字与字母/数字；标点两侧不加）
//   [3] plan_char —— 组合决策：成对 / 包裹 / 越界 / 自动空格 / 关掉开关
//   [4] apply_char 文档级执行 —— 一条撤销、光标落位、包裹还原选区
//   [5] 越界跳过不产生撤销记录
//   [6] 段首缩进（Enter 文本 + Tab）与开关
//   [7] 全 / 半角批量转换（含引号上下文与英文撇号）
//
//  撤销相关的断言依赖 TextDocument 的合并规则：
//  insert_text 无选区无换行时可合并、带选区必原子、replace_range 恒原子
// ============================================================
#include "../app/OtterTextInput.h"
#include <cstdio>

using namespace Otter::Text;

static int gFail = 0;
static int gCase = 0;

static void check(bool ok, const char* what)
{
    ++gCase;
    if (!ok) { std::printf("  [FAIL] %s\n", what); ++gFail; }
}

static void test_pairs()
{
    std::printf("[1] 成对标点表:\n");

    // 全角八对
    check(TextInput::closing_for(L'（') == L'）', "（ → ）");
    check(TextInput::closing_for(L'「') == L'」', "「 → 」");
    check(TextInput::closing_for(L'《') == L'》', "《 → 》");
    check(TextInput::closing_for(L'【') == L'】', "【 → 】");
    check(TextInput::closing_for(L'“') == L'”', "“ → ”");
    check(TextInput::closing_for(L'‘') == L'’', "‘ → ’");
    // 半角三对
    check(TextInput::closing_for(L'(') == L')', "( → )");
    check(TextInput::closing_for(L'[') == L']', "[ → ]");
    check(TextInput::closing_for(L'{') == L'}', "{ → }");
    // 不是左半边
    check(TextInput::closing_for(L'）') == 0, "右半边不是左半边");
    check(TextInput::closing_for(L'好') == 0, "汉字不成对");
    check(TextInput::closing_for(L'a') == 0, "字母不成对");
    check(TextInput::closing_for(0) == 0, "NUL 不成对");

    check(TextInput::is_closing_punct(L'）'), "）是右半边");
    check(TextInput::is_closing_punct(L'"'), "\" 是右半边");
    check(TextInput::is_closing_punct(L'\''), "' 是右半边");
    check(!TextInput::is_closing_punct(L'（'), "（不是右半边");
    check(!TextInput::is_closing_punct(L'a'), "字母不是右半边");
}

static void test_space()
{
    std::printf("[2] 自动空格判据:\n");

    check(TextInput::needs_cjk_latin_space(L'中', L'a'), "中→a 要空格");
    check(TextInput::needs_cjk_latin_space(L'a', L'中'), "a→中 要空格");
    check(TextInput::needs_cjk_latin_space(L'中', L'3'), "中→3 要空格");
    check(TextInput::needs_cjk_latin_space(L'3', L'中'), "3→中 要空格");
    check(TextInput::needs_cjk_latin_space(L'日', L'A'), "日→A 要空格");

    check(!TextInput::needs_cjk_latin_space(L'中', L'中'), "中→中 不要");
    check(!TextInput::needs_cjk_latin_space(L'a', L'b'), "a→b 不要");
    check(!TextInput::needs_cjk_latin_space(L'中', L'，'), "中→全角标点 不要");
    check(!TextInput::needs_cjk_latin_space(L'。', L'a'), "全角标点→a 不要");
    check(!TextInput::needs_cjk_latin_space(L'中', L'（'), "中→（ 不要");
    check(!TextInput::needs_cjk_latin_space(L' ', L'a'), "空格→a 不要");
    check(!TextInput::needs_cjk_latin_space(0, L'a'), "行首→a 不要");
}

static void test_plan()
{
    std::printf("[3] plan_char 组合决策:\n");
    TextInput::Options on;   // 全开

    // 成对
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'（', L'好', 0, false, std::wstring(), on);
        check(p.text == L"（）" && p.caretBack == 1, "敲（ 插整对，光标退 1");
    }

    // 自动空格
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'a', L'中', 0, false, std::wstring(), on);
        check(p.text == L" a" && p.caretBack == 0, "中后敲 a 补空格");
    }
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'a', L'a', 0, false, std::wstring(), on);
        check(p.text == L"a", "字母后敲字母不补");
    }

    // 越界跳过
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'）', L'好', L'）', false, std::wstring(), on);
        check(p.skipChar && p.text.empty(), "右括号前敲同款右括号 => 跨过去");
    }
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'）', L'好', L'）', false, std::wstring(), on);
        check(p.skipChar, "跨过去的判断在 plan 里");
    }

    // 选区包裹
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'“', L'好', 0, true, L"一句话", on);
        check(p.text == L"“一句话”" && p.caretBack == 0,
              "有选区敲“ 包住选区");
    }

    // 有选区时不越界 —— 该是替换
    {
        TextInput::InsertPlan p = TextInput::plan_char(
            L'）', L'好', L'）', true, L"选中", on);
        check(!p.skipChar && p.text == L"）",
              "有选区时敲右括号 = 替换，不是越界");
    }

    // 开关全关 = 逐字原样
    {
        TextInput::Options off;
        off.autoPairedPunct = false;
        off.wrapSelection   = false;
        off.autoSpace       = false;
        off.autoIndent      = false;

        TextInput::InsertPlan p = TextInput::plan_char(
            L'（', L'好', 0, false, std::wstring(), off);
        check(p.text == L"（" && p.caretBack == 0, "关掉成对：只插（");

        p = TextInput::plan_char(L'）', L'好', L'）', false, std::wstring(), off);
        check(!p.skipChar && p.text == L"）", "关掉成对：不越界");

        p = TextInput::plan_char(L'a', L'中', 0, false, std::wstring(), off);
        check(p.text == L"a", "关掉自动空格：不补");
    }

    // 只关包裹：有选区时退回普通替换
    {
        TextInput::Options nowrap = on;
        nowrap.wrapSelection = false;
        TextInput::InsertPlan p = TextInput::plan_char(
            L'（', L'好', 0, true, L"选中", nowrap);
        check(p.text == L"（" && p.caretBack == 0,
              "关掉包裹：敲（ 只替换选区");
    }
}

// 文档级执行 —— 与 EditorView::handle_char 完全同路径
static void test_apply()
{
    std::printf("[4] apply_char 文档级执行:\n");
    TextInput::Options on;

    // 成对插入 + 光标落位 + 一条撤销
    {
        TextDocument doc;
        doc.reset_text(std::wstring());
        doc.set_cursor(doc.doc_begin(), false);

        TextInput::apply_char(doc, L'（', on);
        check(doc.text() == L"（）", "插入了整对");
        check(doc.cursor().col == 1, "光标在（和）之间");
        check(doc.undo_depth() == 1, "整对 = 一条撤销记录");

        // 中间继续打字
        TextInput::apply_char(doc, L'好', on);
        check(doc.text() == L"（好）", "在中间打字");
        check(doc.cursor().col == 2, "打字后光标在好之后");
        check(doc.undo_depth() == 2, "中间打字自成一条（光标回退打断了合并）");

        doc.undo();
        check(doc.text() == L"（）", "撤销一次回到整对");
        check(doc.cursor().col == 1, "光标回到整对中间");
        doc.undo();
        check(doc.text().empty(), "再撤销回到空");
        std::printf("  （）+好 两步输入，撤销两步各退各的\n");
    }

    // 自动空格 + 撤销往返
    {
        TextDocument doc;
        doc.reset_text(L"中文");
        doc.set_cursor(Pos(0, 2), false);

        TextInput::apply_char(doc, L'a', on);
        check(doc.text() == L"中文 a", "中后敲 a 补了空格");
        check(doc.cursor().col == 4, "光标在 a 之后");

        TextInput::apply_char(doc, L'b', on);
        check(doc.text() == L"中文 ab", "连续敲不重复补");
        check(doc.undo_depth() == 1, "连续敲合并成一条撤销（打字连击的正常手感）");

        doc.undo();
        check(doc.text() == L"中文", "撤销一次退掉整段连续输入");
        std::printf("  \"中文 a\" 连打 a、b 合并一条撤销，一次退回 \"中文\"\n");
    }

    // 越界跳过不产生撤销记录
    {
        TextDocument doc;
        doc.reset_text(std::wstring());
        doc.set_cursor(doc.doc_begin(), false);

        TextInput::apply_char(doc, L'（', on);   // 自动成对
        check(doc.text() == L"（）", "成对就位");
        check(doc.cursor().col == 1, "光标在中间");

        int depth = doc.undo_depth();
        TextInput::apply_char(doc, L'）', on);   // 光标站在）前 —— 越界
        check(doc.text() == L"（）", "内容没变（没有插出第二个）");
        check(doc.cursor().col == 2, "光标跨过了）");
        check(doc.undo_depth() == depth, "越界那次没记撤销（只动了光标）");
        std::printf("  越界跳过：文本不变、只动光标、不记撤销\n");
    }

    // 选区包裹：一条撤销，撤销后选区还原
    {
        TextDocument doc;
        doc.reset_text(L"他说了些话");
        doc.set_cursor(Pos(0, 1), false);
        doc.set_selection(Range(Pos(0, 1), Pos(0, 3)));   // 选中"说了"

        TextInput::apply_char(doc, L'“', on);
        check(doc.text() == L"他“说了”些话", "包住了选区");
        check(doc.cursor().col == 5, "光标在包裹完的末尾");
        check(doc.undo_depth() == 1, "包裹 = 一条撤销记录");

        doc.undo();
        check(doc.text() == L"他说了些话", "撤销还原全文");
        check(doc.has_selection(), "撤销还原则选区");
        check(doc.selected_text() == L"说了", "选区内容也还原");
        std::printf("  包裹撤销后选区精确还原\n");
    }

    // 行首/行尾的相邻字符取法
    {
        TextDocument doc;
        doc.reset_text(L"第一行\n第二行");
        doc.set_cursor(Pos(1, 0), false);   // 第二行行首
        check(TextInput::char_before(doc, Pos(1, 0)) == 0,
              "行首的前一字符 = 0（上一行行尾是换行位，不是字符）");
        check(TextInput::char_before(doc, Pos(1, 2)) == L'二',
              "行中前一字符正常取");
        check(TextInput::char_after(doc, Pos(1, 0)) == L'第',
              "行首的后一字符");
        check(TextInput::char_after(doc, Pos(0, 3)) == 0,
              "行尾的后一字符 = 0（换行不是字符）");
        check(TextInput::char_before(doc, Pos(0, 0)) == 0,
              "文档开头的前一字符 = 0");
        check(TextInput::char_after(doc, doc.doc_end()) == 0,
              "文档末尾的后一字符 = 0");
    }
}

static void test_overtype()
{
    std::printf("[5] 越界跳过:\n");
    TextInput::Options on;

    check(TextInput::is_overtype(L')', L')'), ") 前有 ) 跨过去");
    check(TextInput::is_overtype(L'）', L'）'), "）前有 ）跨过去");
    check(!TextInput::is_overtype(L')', L'）'), "半角敲全角不跨");
    check(!TextInput::is_overtype(L'a', L'a'), "字母相同不跨");
    check(!TextInput::is_overtype(L'（', L'（'), "左半边相同不跨");
    check(!TextInput::is_overtype(L')', 0), "末尾不跨");

    // 全角右半边也能跨
    check(TextInput::is_overtype(L'」', L'」'), "」前有 」跨过去");
    check(TextInput::is_overtype(L'”', L'”'), "”前有 ”跨过去");
}

static void test_indent()
{
    std::printf("[6] 段首缩进:\n");
    TextInput::Options on;
    TextInput::Options off;
    off.autoPairedPunct = false;
    off.wrapSelection   = false;
    off.autoSpace       = false;
    off.autoIndent      = false;

    check(TextInput::newline_text(on) == L"\n　　", "Enter 带两全角空格");
    check(TextInput::newline_text(off) == L"\n", "关掉开关 Enter 只换行");

    // 换行 + 缩进 = 同一条撤销记录
    {
        TextDocument doc;
        doc.reset_text(L"第一段");
        doc.set_cursor(Pos(0, 3), false);
        int depth = doc.undo_depth();

        doc.insert_text(TextInput::newline_text(on));
        check(doc.text() == L"第一段\n　　", "换行带缩进");
        check(doc.undo_depth() == depth + 1, "一条撤销记录");

        doc.undo();
        check(doc.text() == L"第一段", "撤销整串退回（不会留下半个缩进）");
        std::printf("  Enter+缩进一条撤销，撤销不留半个缩进\n");
    }

    // Tab 与开关
    {
        TextDocument doc;
        doc.reset_text(std::wstring());
        TextInput::apply_char(doc, L'\t', on);
        check(doc.text() == L"　　", "开关开：Tab = 两全角空格");

        TextDocument doc2;
        doc2.reset_text(std::wstring());
        TextInput::apply_char(doc2, L'\t', off);
        check(doc2.text() == L"\t", "开关关：Tab = 真制表符");
    }
}

static void test_convert()
{
    std::printf("[7] 全/半角批量转换:\n");

    // 基本映射
    check(TextInput::convert_punct(L"abc,def.ghi!", true) == L"abc，def。ghi！",
          "半角逗号句号叹号转全角");
    check(TextInput::convert_punct(L"hello;world:ok", true) == L"hello；world：ok",
          "分号冒号转全角");
    check(TextInput::convert_punct(L"(a)[b]{c}", true) == L"（a）【b】｛c｝",
          "括号转全角");
    check(TextInput::convert_punct(L"~", true) == L"～", "波浪线转全角");

    // 引号按上下文
    check(TextInput::convert_punct(L"他说:\"你好\"", true) == L"他说：“你好”",
          "冒号后引号开口，词后闭口");
    check(TextInput::convert_punct(L"\"你好\"她说", true) == L"“你好”她说",
          "行首引号开口");
    check(TextInput::convert_punct(L"他说'好'", true) == L"他说‘好’",
          "内容字符后的引号按交替判开口/闭口");
    check(TextInput::convert_punct(L"他说'好'还有'坏'", true) == L"他说‘好’还有‘坏’",
          "连续两对引号 开-闭-开-闭 交替");
    check(TextInput::convert_punct(L"don't", true) == L"don't",
          "英文缩写撇号保持半角");
    check(TextInput::convert_punct(L"rock'n'roll", true) == L"rock'n'roll",
          "词中撇号保持半角");

    // 反向
    check(TextInput::convert_punct(L"“你好”，她说。", false) == L"\"你好\",她说.",
          "全角转半角（引号失去开口闭口区分，规整为半角）");
    check(TextInput::convert_punct(L"（你好）！", false) == L"(你好)!",
          "全角括号叹号转半角");

    // 不动的字符
    check(TextInput::convert_punct(L"汉字ABC123", true) == L"汉字ABC123",
          "汉字字母数字不动");
    check(TextInput::convert_punct(L"", true).empty(), "空串不炸");
    check(TextInput::convert_punct(L"", false).empty(), "空串反向也不炸");

    // 文档级：选区转换 + 一条撤销精确还原
    {
        TextDocument doc;
        doc.reset_text(L"他说:\"你好\",好的");
        doc.set_cursor(Pos(0, 0), false);
        doc.set_selection(Range(Pos(0, 0), Pos(0, 8)));   // 只选前 8 个字符

        doc.replace_range(doc.selection(),
                          TextInput::convert_punct(doc.selected_text(), true));
        check(doc.text() == L"他说：“你好”，好的", "选区内的标点转全角");
        check(doc.text() == L"他说：“你好”，好的"
                            && doc.text().find(L',') == std::wstring::npos,
              "转换后不再有半角标点");
        check(doc.undo_depth() == 1, "转换 = 一条撤销");

        doc.undo();
        check(doc.text() == L"他说:\"你好\",好的", "撤销精确回到原文");
        check(doc.has_selection(), "撤销还原选区");
        std::printf("  选区转换一条撤销，撤销后选区还原\n");
    }
}

int main()
{
    std::printf("=== 中文输入体验 ===\n\n");

    test_pairs();
    test_space();
    test_plan();
    test_apply();
    test_overtype();
    test_indent();
    test_convert();

    std::printf("\n=== %d 项检查", gCase);
    if (gFail == 0) std::printf("，全部通过 ===\n");
    else            std::printf("，%d 项失败 ===\n", gFail);
    return gFail == 0 ? 0 : 1;
}
