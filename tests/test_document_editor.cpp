// ============================================================
//  DocumentEditor 编译验证 —— 确认视图层能与框架头文件一起通过编译，
//  并且不建窗口时构造/接口调用不崩。
//  真正的渲染与手感要放到 GUI 回归里验。
// ============================================================
#include <OtterWindow.h>

#include "../app/OtterDocumentEditor.h"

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
    std::printf("=== DocumentEditor 编译与无窗口安全性测试 ===\n\n");

    // ── 主题调色板 ──
    Theme::Palette light = Theme::make_light();
    Theme::Palette dark  = Theme::make_dark();
    check(!light.isDark, "浅色调色板标记正确");
    check(dark.isDark,   "深色调色板标记正确");
    check(light.pageBg != dark.pageBg, "两套主题纸面色不同");

    // ── 无窗口构造：图层树建在裸 Layer 上 ──
    TextDocument doc;
    doc.reset_text(L"第一章 起风了\n\n"
                   L"沈砚推开窗，风把桌上的稿纸吹得哗哗响。他压住那叠纸，"
                   L"看见最上面一行写着「我要写一本没人看得懂的书」。\n"
                   L"那是三年前的字迹。\n");

    Otter::Layer root("test_root");
    DocumentEditor view(nullptr, &root, &doc);

    check(view.layer() != nullptr, "正文图层创建成功");
    check(root.get_child("editor_page") != nullptr, "图层挂到父层下");

    // ── 几何设置 ──
    view.set_bounds(0.f, 46.f, 1200.f, 800.f);
    check(view.layout().measure_width() == Theme::kMaxMeasureWidth,
          "宽视口下排版宽度被限制到上限");

    view.set_bounds(0.f, 46.f, 500.f, 800.f);
    check(view.layout().measure_width() < Theme::kMaxMeasureWidth,
          "窄视口下排版宽度收缩");

    view.set_bounds(0.f, 46.f, 1200.f, 800.f);

    // ── AI 内联替换参考锚点 ──
    Range rewriteRange(Pos(2, 0), Pos(2, 8));
    float previewX = 0.f;
    float previewY = 0.f;
    float previewW = 0.f;
    float previewH = 0.f;
    check(view.ai_rewrite_preview_rect(rewriteRange, previewX, previewY, previewW, previewH),
          "AI 内联替换参考可取得正文选区锚点");
    check(previewW > 0.f && previewH > 0.f && previewY >= 46.f,
          "内联替换参考锚点位于正文坐标且尺寸有效");
    view.set_ai_rewrite_preview_range(rewriteRange);
    view.clear_ai_rewrite_preview_range();

    // ── 字号缩放钳制 ──
    view.set_font_size(999.f);
    check(view.font_size() == Theme::kFontSizeMax, "字号上限钳制");
    view.set_font_size(1.f);
    check(view.font_size() == Theme::kFontSizeMin, "字号下限钳制");
    view.set_font_size(Theme::kFontSizeDefault);
    check(view.font_size() == Theme::kFontSizeDefault, "字号恢复默认");
    check(view.layout().line_height()
              == Theme::kFontSizeDefault * Theme::kLineHeightRatio,
          "行高随字号联动");

    // ── 滚动钳制 ──
    std::shared_ptr<DocumentEditorState> vs = view.state();
    check(vs != nullptr, "视图状态可取");

    view.scroll_by_lines(-50.f);
    check(vs->scrollTargetY == 0.f, "向上越界滚动被钳制到 0");

    float maxS = view.max_scroll();
    check(maxS >= 0.f, "最大滚动量非负");
    view.scroll_by_lines(100000.f);
    check(vs->scrollTargetY <= maxS + 0.01f, "向下越界滚动被钳制到上限");

    view.scroll_by_lines(-100000.f);
    check(vs->scrollTargetY == 0.f, "回滚到顶部");

    // 内容高度应当至少覆盖上下内边距
    check(view.content_height() >= Theme::kPagePadY * 2.f, "内容高度含内边距");

    // ── 滚动条唤醒 ──
    view.wake_scrollbar();
    check(vs->scrollbarHoldTime > 0.f, "滚动条唤醒后进入保持期");

    // ── 模式开关 ──
    check(!vs->focusMode, "专注模式默认关");
    view.toggle_focus_mode();
    check(vs->focusMode, "专注模式可开");
    view.toggle_focus_mode();
    check(!vs->focusMode, "专注模式可关");

    check(!vs->typewriterMode, "打字机模式默认关");
    view.toggle_typewriter_mode();
    check(vs->typewriterMode, "打字机模式可开");
    view.toggle_typewriter_mode();
    check(!vs->typewriterMode, "打字机模式可关");

    // ── 光标跟随（无窗口时走估算路径，只要不崩且钳制正确） ──
    doc.set_cursor(doc.doc_end(), false);
    view.scroll_to_cursor(true);
    check(vs->scrollY >= 0.f && vs->scrollY <= view.max_scroll() + 0.01f,
          "跟随光标后滚动量在合法区间");

    doc.set_cursor(doc.doc_begin(), false);
    view.scroll_to_cursor(true);
    check(vs->scrollY == 0.f, "光标回文首时滚到顶部");

    // ── 查找 ──
    view.set_find(L"稿纸", false);
    check(vs->findHits.size() == 1u, "查找命中一处");
    check(vs->findNeedle == L"稿纸", "查找词记录正确");

    view.find_next_from_cursor();
    check(doc.has_selection(), "查找跳转后选中匹配");
    check(doc.selected_text() == L"稿纸", "选中内容为匹配词");
    check(vs->findCurrent == 0, "当前匹配下标同步");

    view.set_find(L"不存在的词", false);
    check(vs->findHits.empty(), "无匹配时命中表为空");
    check(vs->findCurrent == -1, "无匹配时当前下标复位");

    // 替换全部
    view.set_find(L"沈砚", false);
    int replaced = view.replace_all(L"陆时");
    check(replaced == 1, "替换全部返回替换数");
    check(doc.text().find(L"陆时") != std::wstring::npos, "替换后新词存在");
    check(doc.text().find(L"沈砚") == std::wstring::npos, "替换后旧词消失");

    // ── 文档重置后视图状态复位 ──
    view.scroll_by_lines(5.f);
    doc.reset_text(L"新的开始\n");
    view.on_document_reset();
    check(vs->scrollY == 0.f && vs->scrollTargetY == 0.f, "重置文档后滚动归零");
    check(!vs->caretInit, "重置文档后光标动画重新初始化");
    check(vs->findHits.empty(), "重置文档后命中表刷新");

    // ── 无窗口时 focus/defocus 不崩 ──
    view.focus();
    view.defocus();
    check(!view.is_focused(), "无窗口时聚焦状态安全");

    // ── 真实窗口的焦点 / 自动内联 IME 绑定 ──
    // 不进入 run()；这里只验证 DocumentEditor 能安全注册和释放框架回调。
    {
        Otter::otterwindow imeWindow(640, 360, L"DocumentEditor IME API test");
        Otter::Layer* imeRoot = imeWindow.get["__otter_canvas__"];
        TextDocument imeDocument;
        DocumentEditor imeEditor(&imeWindow, imeRoot, &imeDocument);
        imeEditor.set_bounds(0.f, 0.f, 640.f, 360.f);
        imeEditor.focus();
        check(imeEditor.is_focused(), "真实窗口焦点注册成功");
        imeEditor.defocus();
        check(!imeEditor.is_focused(), "真实窗口焦点释放成功");
    }

    // ── 空文档边界 ──
    TextDocument empty;
    Otter::Layer root2("test_root2");
    DocumentEditor view2(nullptr, &root2, &empty);
    view2.set_bounds(0.f, 0.f, 900.f, 600.f);
    check(view2.max_scroll() == 0.f, "空文档无可滚动量");
    view2.scroll_to_cursor(true);
    check(view2.state()->scrollY == 0.f, "空文档跟随光标不越界");

    std::printf("\n=== 结果：通过 %d，失败 %d ===\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
