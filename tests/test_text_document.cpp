// ============================================================
//  TextDocument 无头单元测试
//
//  不需要窗口 / GPU，直接编译运行：
//    cl /EHsc /std:c++20 /utf-8 /nologo tests\test_document.cpp /Fe:test_document.exe
//    test_document.exe
// ============================================================
#include "../app/OtterTextDocument.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Otter::Text;

static int gPass = 0;
static int gFail = 0;

static void check(bool cond, const char* what)
{
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::printf("  [FAIL] %s\n", what);
    }
}

static void check_text(const TextDocument& doc, const wchar_t* expect, const char* what)
{
    std::wstring got = doc.text();
    bool ok = (got == std::wstring(expect));
    if (!ok) {
        ++gFail;
        std::printf("  [FAIL] %s\n", what);
        std::printf("         expect: [");
        std::wprintf(L"%ls", expect);
        std::printf("]\n         got:    [");
        std::wprintf(L"%ls", got.c_str());
        std::printf("]\n");
    } else {
        ++gPass;
    }
}

static void check_pos(Pos got, int line, int col, const char* what)
{
    if (got.line == line && got.col == col) {
        ++gPass;
    } else {
        ++gFail;
        std::printf("  [FAIL] %s — expect (%d,%d) got (%d,%d)\n",
                    what, line, col, got.line, got.col);
    }
}

// 打字辅助：逐字符插入并推进时钟（模拟真实连续输入）
static void type_text(TextDocument& doc, const std::wstring& s, float charInterval = 0.05f)
{
    for (size_t i = 0; i < s.size(); ++i) {
        doc.advance_time(charInterval);
        doc.insert_text(std::wstring(1, s[i]));
    }
}

// ============================================================
//  1. 基础插入 / 删除
// ============================================================
static void test_basic_edit()
{
    std::printf("[1] 基础插入删除\n");

    TextDocument doc;
    check(doc.line_count() == 1, "新文档 1 行");
    check(doc.text() == L"", "新文档为空");

    doc.insert_text(L"你好");
    check_text(doc, L"你好", "插入中文");
    check_pos(doc.cursor(), 0, 2, "光标在末尾");

    doc.insert_text(L"世界");
    check_text(doc, L"你好世界", "追加插入");

    doc.set_cursor(Pos(0, 2));
    doc.insert_text(L"，");
    check_text(doc, L"你好，世界", "中间插入");

    // 跨行插入
    TextDocument d2;
    d2.insert_text(L"第一行\n第二行\n第三行");
    check(d2.line_count() == 3, "多行插入产生 3 行");
    check(d2.line(1) == L"第二行", "第 2 行内容正确");
    check_pos(d2.cursor(), 2, 3, "多行插入后光标位置");

    // Backspace
    d2.erase_backward();
    check(d2.line(2) == L"第三", "Backspace 删末字");

    // 行首 Backspace 合并两行
    d2.set_cursor(Pos(2, 0));
    d2.erase_backward();
    check(d2.line_count() == 2, "行首 Backspace 合并行");
    check(d2.line(1) == L"第二行第三", "合并后内容正确");

    // Delete
    d2.set_cursor(Pos(0, 0));
    d2.erase_forward();
    check(d2.line(0) == L"一行", "Delete 删首字");
}

// ============================================================
//  2. 选区
// ============================================================
static void test_selection()
{
    std::printf("[2] 选区\n");

    TextDocument doc;
    doc.insert_text(L"abcdefghij");

    doc.set_selection(Range(Pos(0, 2), Pos(0, 5)));
    check(doc.has_selection(), "有选区");
    check(doc.selected_text() == L"cde", "选区文本正确");

    doc.erase_selection();
    check_text(doc, L"abfghij", "删除选区");
    check(!doc.has_selection(), "删后无选区");
    check_pos(doc.cursor(), 0, 2, "删后光标在选区起点");

    // 选区上打字 = 替换
    doc.set_selection(Range(Pos(0, 0), Pos(0, 2)));
    doc.insert_text(L"XY");
    check_text(doc, L"XYfghij", "选区上输入替换内容");

    // 跨行选区
    TextDocument d2;
    d2.insert_text(L"aaa\nbbb\nccc");
    d2.set_selection(Range(Pos(0, 1), Pos(2, 2)));
    check(d2.selected_text() == L"aa\nbbb\ncc", "跨行选区文本");
    d2.erase_selection();
    check_text(d2, L"ac", "跨行删除后合并");
    check(d2.line_count() == 1, "跨行删除后只剩 1 行");

    // 反向选区（从后往前拖）也要正确
    TextDocument d3;
    d3.insert_text(L"0123456789");
    d3.set_selection(Range(Pos(0, 7), Pos(0, 3)));
    check(d3.selected_text() == L"3456", "反向选区规范化");

    // select_all
    TextDocument d4;
    d4.insert_text(L"aa\nbb");
    d4.select_all();
    check(d4.selected_text() == L"aa\nbb", "全选");
}

// ============================================================
//  3. 撤销 / 重做往返一致性
// ============================================================
static void test_undo_redo()
{
    std::printf("[3] 撤销重做\n");

    TextDocument doc;
    check(!doc.can_undo(), "空文档不能撤销");

    // 单次插入撤销
    doc.insert_text(L"hello");
    check(doc.can_undo(), "插入后可撤销");
    doc.undo();
    check_text(doc, L"", "撤销插入回到空");
    check(doc.can_redo(), "撤销后可重做");
    doc.redo();
    check_text(doc, L"hello", "重做恢复插入");
    check_pos(doc.cursor(), 0, 5, "重做后光标位置");

    // 跨行编辑撤销
    TextDocument d2;
    d2.insert_text(L"line1\nline2\nline3");
    std::wstring before = d2.text();
    d2.set_selection(Range(Pos(0, 2), Pos(2, 3)));
    d2.erase_selection();
    check(d2.text() != before, "跨行删除生效");
    d2.undo();
    check_text(d2, L"line1\nline2\nline3", "撤销跨行删除完整恢复");
    check(d2.line_count() == 3, "撤销后行数恢复");

    // 多步撤销全部回到初始
    TextDocument d3;
    d3.reset_text(L"起始文本");
    std::wstring init = d3.text();

    d3.advance_time(1.0f); d3.insert_text(L"A");
    d3.advance_time(1.0f); d3.insert_text(L"B");
    d3.advance_time(1.0f); d3.set_cursor(Pos(0, 0));
    d3.advance_time(1.0f); d3.insert_text(L"C");
    d3.advance_time(1.0f); d3.erase_forward();
    d3.advance_time(1.0f); d3.insert_text(L"\n新段落");

    int guard = 0;
    while (d3.can_undo() && guard < 100) { d3.undo(); ++guard; }
    check_text(d3, L"起始文本", "连续撤销精确回到初始文本");

    // 再全部重做
    guard = 0;
    std::wstring afterAll;
    while (d3.can_redo() && guard < 100) { d3.redo(); ++guard; }
    afterAll = d3.text();
    check(afterAll.find(L"新段落") != std::wstring::npos, "全部重做恢复末次状态");

    // 撤销后新编辑清空重做栈
    TextDocument d4;
    d4.insert_text(L"xyz");
    d4.undo();
    check(d4.can_redo(), "撤销后有重做");
    d4.advance_time(1.0f);
    d4.insert_text(L"q");
    check(!d4.can_redo(), "新编辑清空重做栈");
}

// ============================================================
//  4. 撤销合并规则
// ============================================================
static void test_undo_merge()
{
    std::printf("[4] 撤销合并\n");

    // 连续打字合并成一条
    TextDocument doc;
    type_text(doc, L"你好世界", 0.05f);
    check_text(doc, L"你好世界", "连续打字内容正确");
    check(doc.undo_depth() == 1, "连续快速打字合并为 1 条撤销");
    doc.undo();
    check_text(doc, L"", "一次撤销清掉整段打字");

    // 超过时间窗不合并
    TextDocument d2;
    d2.advance_time(0.05f); d2.insert_text(L"a");
    d2.advance_time(2.0f);   // 停手 2 秒
    d2.insert_text(L"b");
    check(d2.undo_depth() == 2, "停顿超过时间窗不合并");
    d2.undo();
    check_text(d2, L"a", "撤销只回退第二段");

    // 光标移动打断合并
    TextDocument d3;
    d3.advance_time(0.05f); d3.insert_text(L"a");
    d3.set_cursor(Pos(0, 0));      // 移动光标
    d3.advance_time(0.05f); d3.insert_text(L"b");
    check(d3.undo_depth() == 2, "光标移动打断合并");

    // 换行不参与合并
    TextDocument d4;
    type_text(d4, L"ab", 0.05f);
    d4.advance_time(0.05f);
    d4.insert_text(L"\n");
    d4.advance_time(0.05f);
    d4.insert_text(L"c");
    check(d4.undo_depth() >= 3, "Enter 打断合并");

    // 连续 Backspace 合并
    TextDocument d5;
    d5.reset_text(L"abcdef");
    d5.set_cursor(Pos(0, 6));
    d5.advance_time(0.05f); d5.erase_backward();
    d5.advance_time(0.05f); d5.erase_backward();
    d5.advance_time(0.05f); d5.erase_backward();
    check_text(d5, L"abc", "连续 Backspace 删 3 字");
    check(d5.undo_depth() == 1, "连续 Backspace 合并为 1 条");
    d5.undo();
    check_text(d5, L"abcdef", "一次撤销恢复全部删除");

    // 连续 Delete 合并
    TextDocument d6;
    d6.reset_text(L"abcdef");
    d6.set_cursor(Pos(0, 0));
    d6.advance_time(0.05f); d6.erase_forward();
    d6.advance_time(0.05f); d6.erase_forward();
    check_text(d6, L"cdef", "连续 Delete 删 2 字");
    check(d6.undo_depth() == 1, "连续 Delete 合并为 1 条");
    d6.undo();
    check_text(d6, L"abcdef", "撤销恢复 Delete");

    // Backspace 与 Delete 不互相合并
    TextDocument d7;
    d7.reset_text(L"abcdef");
    d7.set_cursor(Pos(0, 3));
    d7.advance_time(0.05f); d7.erase_backward();
    d7.advance_time(0.05f); d7.erase_forward();
    check(d7.undo_depth() == 2, "Backspace 与 Delete 不合并");

    // 打字与删除不合并
    TextDocument d8;
    d8.advance_time(0.05f); d8.insert_text(L"ab");
    d8.advance_time(0.05f); d8.erase_backward();
    check(d8.undo_depth() == 2, "插入与删除不合并");

    // 撤销后再打字不与撤销前的记录合并
    TextDocument d9;
    d9.advance_time(0.05f); d9.insert_text(L"a");
    d9.undo();
    d9.advance_time(0.05f); d9.insert_text(L"b");
    check_text(d9, L"b", "撤销后打字内容正确");
    d9.undo();
    check_text(d9, L"", "撤销后打字可独立撤销");
}

// ============================================================
//  5. 词边界导航
// ============================================================
static void test_word_nav()
{
    std::printf("[5] 词边界\n");

    TextDocument doc;
    doc.reset_text(L"hello world foo");

    check_pos(doc.word_start_before(Pos(0, 15)), 0, 12, "Ctrl+← 跳到 foo 起点");
    check_pos(doc.word_start_before(Pos(0, 11)), 0, 6,  "Ctrl+← 跨空白跳到 world 起点");
    check_pos(doc.word_end_after(Pos(0, 0)),     0, 6,  "Ctrl+→ 跳过 hello 与空白");

    // 中文按单字跳
    TextDocument d2;
    d2.reset_text(L"你好世界");
    check_pos(d2.word_start_before(Pos(0, 4)), 0, 3, "中文 Ctrl+← 跳一个字");
    check_pos(d2.word_end_after(Pos(0, 0)),    0, 1, "中文 Ctrl+→ 跳一个字");

    // 双击选词
    TextDocument d3;
    d3.reset_text(L"foo bar baz");
    Range r = d3.word_range_at(Pos(0, 5));
    check(r.a.col == 4 && r.b.col == 7, "双击选中 bar");

    // 双击选中文串
    TextDocument d4;
    d4.reset_text(L"abc你好世界def");
    Range r2 = d4.word_range_at(Pos(0, 4));
    check(r2.a.col == 3 && r2.b.col == 7, "双击选中连续汉字串");

    // 三击选整段
    TextDocument d5;
    d5.reset_text(L"第一段\n第二段");
    Range r3 = d5.paragraph_range_at(Pos(1, 1));
    check(r3.a.line == 1 && r3.a.col == 0 && r3.b.col == 3, "三击选整段");

    // Ctrl+Backspace 删词
    TextDocument d6;
    d6.reset_text(L"hello world");
    d6.set_cursor(Pos(0, 11));
    d6.erase_backward(true);
    check_text(d6, L"hello ", "Ctrl+Backspace 删掉一个词");
}

// ============================================================
//  6. 字数统计
// ============================================================
static void test_word_stats()
{
    std::printf("[6] 字数统计\n");

    TextDocument doc;
    doc.reset_text(L"你好世界");
    WordStats s1 = doc.compute_stats();
    check(s1.cjkChars == 4, "4 个汉字");
    check(s1.writing_count() == 4, "写作字数 4");

    TextDocument d2;
    d2.reset_text(L"hello world");
    WordStats s2 = d2.compute_stats();
    check(s2.latinWords == 2, "2 个拉丁单词");
    check(s2.cjkChars == 0, "无汉字");

    // 中英混排
    TextDocument d3;
    d3.reset_text(L"我用 Otter 写代码");
    WordStats s3 = d3.compute_stats();
    check(s3.cjkChars == 5, "混排中汉字数 5");
    check(s3.latinWords == 1, "混排中拉丁词数 1");

    // 标点不计入字数
    TextDocument d4;
    d4.reset_text(L"你好，世界！");
    WordStats s4 = d4.compute_stats();
    check(s4.cjkChars == 4, "全角标点不计入字数");

    // 段落计数（空行不计）
    TextDocument d5;
    d5.reset_text(L"第一段\n\n第二段\n   \n第三段");
    WordStats s5 = d5.compute_stats();
    check(s5.paragraphs == 3, "空行与纯空白行不计入段落");

    // 状态栏的总字符数必须包含中文、英文、标点、空格和换行。
    TextDocument d6;
    d6.reset_text(L"a b\n中!🙂");
    WordStats s6 = d6.compute_stats();
    check(s6.totalChars == 5, "非空白字符按 Unicode 字符统计");
    check(s6.allChars == 7, "总字符包含中英文标点空格换行与符号");
    check(s6.character_count() == 7, "状态栏字符计数使用全量口径");
}

// ============================================================
//  7. 查找与替换
// ============================================================
static void test_find_replace()
{
    std::printf("[7] 查找替换\n");

    TextDocument doc;
    doc.reset_text(L"foo bar foo baz foo");

    Range hit;
    check(doc.find_next(L"foo", Pos(0, 0), true, false, hit), "找到第一个 foo");
    check(hit.a.col == 0 && hit.b.col == 3, "第一个 foo 位置");

    check(doc.find_next(L"foo", Pos(0, 3), true, false, hit), "找到第二个 foo");
    check(hit.a.col == 8, "第二个 foo 位置");

    // 大小写不敏感
    TextDocument d2;
    d2.reset_text(L"Hello HELLO hello");
    std::vector<Range> all = d2.find_all(L"hello", false);
    check(all.size() == 3, "忽略大小写找到 3 个");
    std::vector<Range> cs = d2.find_all(L"hello", true);
    check(cs.size() == 1, "区分大小写只找到 1 个");

    // 跨行查找
    TextDocument d3;
    d3.reset_text(L"aaa\nbbb target\nccc");
    check(d3.find_next(L"target", Pos(0, 0), true, false, hit), "跨行找到目标");
    check(hit.a.line == 1, "目标在第 2 行");

    // 找不到
    check(!d3.find_next(L"zzz", Pos(0, 0), true, true, hit), "找不到返回 false");

    // 绕回查找
    TextDocument d4;
    d4.reset_text(L"target aaa");
    check(!d4.find_next(L"target", Pos(0, 5), true, false, hit), "不绕回时找不到");
    check(d4.find_next(L"target", Pos(0, 5), true, true, hit), "绕回后找到");

    // 中文查找
    TextDocument d5;
    d5.reset_text(L"张三说，李四也说，张三又说");
    std::vector<Range> cjkHits = d5.find_all(L"张三", true);
    check(cjkHits.size() == 2, "中文查找到 2 处");

    // 全部替换 + 撤销
    TextDocument d6;
    d6.reset_text(L"cat dog cat dog cat");
    int n = d6.replace_all(L"cat", L"bird", true);
    check(n == 3, "替换 3 处");
    check_text(d6, L"bird dog bird dog bird", "替换结果正确");
    d6.undo();
    check_text(d6, L"cat dog cat dog cat", "撤销全部替换");

    // 替换成更短的文本
    TextDocument d7;
    d7.reset_text(L"aaaa bbbb aaaa");
    d7.replace_all(L"aaaa", L"x", true);
    check_text(d7, L"x bbbb x", "替换成更短文本");

    // 替换成空（即删除）
    TextDocument d8;
    d8.reset_text(L"a-b-c");
    d8.replace_all(L"-", L"", true);
    check_text(d8, L"abc", "替换为空等于删除");

    // 单个区间替换
    TextDocument d9;
    d9.reset_text(L"hello world");
    d9.replace_range(Range(Pos(0, 0), Pos(0, 5)), L"goodbye");
    check_text(d9, L"goodbye world", "区间替换");
    d9.undo();
    check_text(d9, L"hello world", "撤销区间替换");
}

// ============================================================
//  8. 章节大纲
// ============================================================
static void test_outline()
{
    std::printf("[8] 章节大纲\n");

    TextDocument doc;
    doc.reset_text(L"# 第一卷\n正文内容\n## 小节\n更多正文\n### 三级");
    std::vector<OutlineItem> out = doc.compute_outline();
    check(out.size() == 3, "识别 3 个 Markdown 标题");
    if (out.size() >= 3) {
        check(out[0].level == 1 && out[0].title == L"第一卷", "一级标题");
        check(out[1].level == 2 && out[1].title == L"小节", "二级标题");
        check(out[2].level == 3, "三级标题");
    }

    // 中文章节行
    TextDocument d2;
    d2.reset_text(L"第一章 开端\n正文正文\n第二章 发展\n正文");
    std::vector<OutlineItem> o2 = d2.compute_outline();
    check(o2.size() == 2, "识别 2 个中文章节");
    if (o2.size() >= 2) {
        check(o2[1].line == 2, "第二章在第 3 行");
    }

    // # 后无空格不算标题
    TextDocument d3;
    d3.reset_text(L"#标签不是标题\n正文");
    check(d3.compute_outline().empty(), "# 后无空格不识别为标题");
}

// ============================================================
//  9. 边界与健壮性
// ============================================================
static void test_edge_cases()
{
    std::printf("[9] 边界情况\n");

    // 空文档各种操作不崩
    TextDocument doc;
    doc.erase_backward();
    doc.erase_forward();
    doc.undo();
    doc.redo();
    check(doc.line_count() == 1, "空文档操作后仍 1 行");
    check_text(doc, L"", "空文档仍为空");

    // 越界位置钳制
    TextDocument d2;
    d2.reset_text(L"abc");
    check_pos(d2.clamp_pos(Pos(99, 99)), 0, 3, "越界行列钳制到末尾");
    check_pos(d2.clamp_pos(Pos(-5, -5)), 0, 0, "负数钳制到开头");

    // 文档首 Backspace 无效果
    TextDocument d3;
    d3.reset_text(L"abc");
    d3.set_cursor(Pos(0, 0));
    d3.erase_backward();
    check_text(d3, L"abc", "文档首 Backspace 无效");

    // 文档尾 Delete 无效果
    d3.set_cursor(d3.doc_end());
    d3.erase_forward();
    check_text(d3, L"abc", "文档尾 Delete 无效");

    // 插入空串无效果且不产生撤销
    TextDocument d4;
    d4.reset_text(L"abc");
    int depth = d4.undo_depth();
    d4.insert_text(L"");
    check(d4.undo_depth() == depth, "插入空串不产生撤销记录");

    // reset_text 清空撤销栈
    TextDocument d5;
    d5.insert_text(L"aaa");
    check(d5.can_undo(), "有撤销记录");
    d5.reset_text(L"bbb");
    check(!d5.can_undo(), "reset_text 清空撤销栈");
    check(!d5.dirty(), "reset_text 后不脏");

    // 脏标记
    TextDocument d6;
    check(!d6.dirty(), "新文档不脏");
    d6.insert_text(L"x");
    check(d6.dirty(), "编辑后变脏");
    d6.mark_saved();
    check(!d6.dirty(), "保存后不脏");

    // 行尾风格统一：\r\n 与 \r 都当换行
    TextDocument d7;
    d7.reset_text(L"a\r\nb\rc\nd");
    check(d7.line_count() == 4, "CRLF/CR/LF 统一为 4 行");
    check(d7.line(0) == L"a" && d7.line(3) == L"d", "行尾统一后内容正确");

    // 撤销栈上限不崩
    TextDocument d8;
    for (int i = 0; i < 600; ++i) {
        d8.advance_time(1.0f);           // 每次都超时间窗，强制不合并
        d8.insert_text(L"x");
    }
    check(d8.undo_depth() <= 500, "撤销栈不超过上限");
    int guard = 0;
    while (d8.can_undo() && guard < 700) { d8.undo(); ++guard; }
    check(true, "撤销到底不崩溃");

    // 超长单行
    TextDocument d9;
    std::wstring longLine(50000, L'字');
    d9.reset_text(longLine);
    check(d9.line_length(0) == 50000, "5 万字单行载入");
    d9.set_cursor(Pos(0, 25000));
    d9.insert_text(L"X");
    check(d9.line_length(0) == 50001, "超长行中间插入");

    // 行内容版本号递增
    TextDocument d10;
    d10.reset_text(L"aaa\nbbb");
    uint32_t r0 = d10.line_rev(0);
    uint32_t r1 = d10.line_rev(1);
    d10.set_cursor(Pos(0, 0));
    d10.insert_text(L"x");
    check(d10.line_rev(0) != r0, "编辑行的版本号递增");
    check(d10.line_rev(1) == r1, "未编辑行的版本号不变");
}

// ============================================================
//  10. 随机操作序列的撤销一致性（最能抓边界 bug）
// ============================================================
static void test_random_undo_consistency()
{
    std::printf("[10] 随机操作撤销一致性\n");

    // 固定种子的简易 LCG，保证可复现
    uint32_t seed = 20240601u;
    auto next_rand = [&seed]() -> uint32_t {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 16);
    };

    for (int round = 0; round < 40; ++round) {
        TextDocument doc;
        doc.reset_text(L"初始文本\n第二行内容\nthird line");
        std::wstring init = doc.text();

        // 随机做 30 个操作
        for (int step = 0; step < 30; ++step) {
            uint32_t op = next_rand() % 7u;
            int lineIdx = static_cast<int>(next_rand() % static_cast<uint32_t>(doc.line_count()));
            int col     = static_cast<int>(next_rand() % 8u);

            doc.advance_time(static_cast<float>(next_rand() % 100u) * 0.02f);

            switch (op) {
            case 0:
                doc.set_cursor(Pos(lineIdx, col));
                doc.insert_text(L"甲");
                break;
            case 1:
                doc.set_cursor(Pos(lineIdx, col));
                doc.insert_text(L"ab");
                break;
            case 2:
                doc.set_cursor(Pos(lineIdx, col));
                doc.insert_text(L"\n");
                break;
            case 3:
                doc.set_cursor(Pos(lineIdx, col));
                doc.erase_backward();
                break;
            case 4:
                doc.set_cursor(Pos(lineIdx, col));
                doc.erase_forward();
                break;
            case 5: {
                int l2 = static_cast<int>(next_rand() % static_cast<uint32_t>(doc.line_count()));
                doc.set_selection(Range(Pos(lineIdx, col), Pos(l2, col + 2)));
                doc.erase_selection();
                break;
            }
            case 6: {
                int l2 = static_cast<int>(next_rand() % static_cast<uint32_t>(doc.line_count()));
                doc.set_selection(Range(Pos(lineIdx, col), Pos(l2, col + 1)));
                doc.insert_text(L"替换");
                break;
            }
            default: break;
            }
        }

        std::wstring afterEdits = doc.text();

        // 全部撤销应精确回到初始
        int guard = 0;
        while (doc.can_undo() && guard < 500) { doc.undo(); ++guard; }

        if (doc.text() != init) {
            ++gFail;
            std::printf("  [FAIL] 第 %d 轮：撤销未回到初始文本\n", round);
            std::printf("         expect: [");
            std::wprintf(L"%ls", init.c_str());
            std::printf("]\n         got:    [");
            std::wprintf(L"%ls", doc.text().c_str());
            std::printf("]\n");
            break;
        }

        // 全部重做应精确回到编辑后
        guard = 0;
        while (doc.can_redo() && guard < 500) { doc.redo(); ++guard; }

        if (doc.text() != afterEdits) {
            ++gFail;
            std::printf("  [FAIL] 第 %d 轮：重做未回到编辑后状态\n", round);
            break;
        }

        ++gPass;
    }
}

// ============================================================
//  main
// ============================================================
int main()
{
    std::printf("=== TextDocument 无头测试 ===\n\n");

    test_basic_edit();
    test_selection();
    test_undo_redo();
    test_undo_merge();
    test_word_nav();
    test_word_stats();
    test_find_replace();
    test_outline();
    test_edge_cases();
    test_random_undo_consistency();

    std::printf("\n=== 结果：通过 %d，失败 %d ===\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
