// ============================================================
//  TextLayout 编译验证 —— 只确认能与框架头文件一起通过编译，
//  以及纯逻辑部分（断行禁则）行为正确。
//  真正的排版效果需要窗口，放到 GUI 回归里验。
// ============================================================
#include "../app/OtterTextLayout.h"

#include <cstdio>

using namespace Otter::Text;

static int gPass = 0;
static int gFail = 0;

static void check(bool cond, const char* what)
{
    if (cond) { ++gPass; }
    else { ++gFail; std::printf("  [FAIL] %s\n", what); }
}

int main()
{
    std::printf("=== TextLayout 断行规则测试 ===\n\n");

    // 拉丁单词内部不断行
    check(!can_break_between(L'e', L'l'), "单词内部不断行");
    check(can_break_between(L' ', L'w'),  "空格后可断行");

    // 中文之间可断行
    check(can_break_between(L'你', L'好'), "汉字之间可断行");

    // 行首禁则：标点不能落行首
    check(!can_break_between(L'你', L'。'), "句号不能落行首");
    check(!can_break_between(L'好', L'，'), "逗号不能落行首");
    check(!can_break_between(L'吗', L'？'), "问号不能落行首");
    check(!can_break_between(L'a',  L')'),  "右括号不能落行首");

    // 行尾禁则：开括号不能落行尾
    check(!can_break_between(L'（', L'你'), "左括号不能落行尾");
    check(!can_break_between(L'「', L'好'), "左引号不能落行尾");

    // 数字不被小数点/千分位拆开
    check(!can_break_between(L'3', L'.'), "小数点不拆数字");
    check(!can_break_between(L'1', L','), "千分位不拆数字");

    // CJK 与拉丁交界可断
    check(can_break_between(L'文', L'A'), "中英交界可断行");

    // 字符分类
    check(is_cjk(L'字'),  "汉字识别");
    check(is_cjk(L'ア'),  "片假名识别");
    check(!is_cjk(L'a'),  "拉丁字母非 CJK");
    check(is_word_char(L'a') && is_word_char(L'9'), "词字符识别");
    check(is_space_char(L' ') && is_space_char(0x3000), "半角与全角空格");

    // LineWrap 默认视觉行数为 1
    LineWrap w;
    check(w.visual_count() == 1, "空 LineWrap 视觉行数为 1");

    // 未 attach 的 TextLayout 各接口不崩
    TextLayout layout;
    layout.set_font(L"Microsoft YaHei", 18.f);
    layout.set_measure_width(700.f);
    layout.set_line_height(33.f);
    check(layout.total_visual_lines() == 0, "未挂文档时视觉行数为 0");
    check(layout.font_size() == 18.f, "字号设置生效");
    check(layout.measure_width() == 700.f, "排版宽度设置生效");
    Pos p = layout.pos_from_visual_x(0, 0.f);
    check(p.line == 0 && p.col == 0, "未挂文档时命中测试返回原点");

    // 无窗口时的估算路径（measure 走 fallback，不崩且单调）
    float w1 = layout.measure(L"你好");
    float w2 = layout.measure(L"你好世界");
    check(w1 > 0.f && w2 > w1, "无窗口估算宽度单调递增");

    std::printf("\n=== 结果：通过 %d，失败 %d ===\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
