import re
from pathlib import Path

content = Path("docs/build_lark_docs.py").read_text(encoding="utf-8")

new_slug = """def slug(text: str) -> str:
    table = {
        "框架总览": "overview",
        "环境配置与项目创建": "setup",
        "窗口系统": "window",
        "图层系统": "layer",
        "布局系统": "layout",
        "绘制系统 PaintChain": "paint",
        "事件、输入与动画": "input",
        "控件系统 OtterWidget": "widget",
        "浏览器、Web 与混合应用": "browser",
        "高级模块、完整案例与 AI Skill": "advanced",
    }
    return table.get(text, text.lower().replace(" ", "-"))"""

content = re.sub(r'def slug\(text: str\) -> str:.*?(?=\n\n\nCATEGORIES =)', new_slug, content, flags=re.DOTALL)

new_categories = """CATEGORIES = [
    {
        "id": "overview",
        "title": "框架总览",
        "description": "理解 Lark 教程体系、OtterFrameworkStandalone 的模块边界、学习路线和术语。",
        "topics": [
            ("lark-and-otter", "Lark 与 Otter 框架", "Lark 与 Otter 框架的关系，和框架包包含什么。"),
            ("module-map", "核心模块地图", "核心模块地图。"),
        ],
    },
    {
        "id": "setup",
        "title": "环境配置与项目创建",
        "description": "以一键安装器为前提，讲如何确认安装结果、创建项目、引用框架和排查少量常见问题。",
        "topics": [
            ("installer-first", "一键安装器优先", "一键安装器优先。"),
            ("first-project", "创建第一个项目", "创建第一个项目。"),
        ],
    },
    {
        "id": "window",
        "title": "窗口系统",
        "description": "掌握 otterwindow 的创建、配置、主循环、输入目标、透明窗口和文件拖放。",
        "topics": [
            ("window-system", "窗口系统", "窗口系统完整指南。"),
        ],
    },
    {
        "id": "layer",
        "title": "图层系统",
        "description": "用 Layer 图层树组织 UI、命中测试、效果、滚动、动画和绘制顺序。",
        "topics": [
            ("layer-system", "图层系统", "图层系统完整指南。"),
        ],
    },
    {
        "id": "layout",
        "title": "布局系统",
        "description": "使用 LayoutConfig 和 LayoutPos 构建稳定、可维护、可响应窗口变化的界面。",
        "topics": [
            ("layout-system", "布局系统", "布局系统完整指南。"),
        ],
    },
    {
        "id": "paint",
        "title": "绘制系统 PaintChain",
        "description": "学习 PaintChain 的静态绘制、动态绘制、文字、图片、渐变、裁剪和自定义绘制节点。",
        "topics": [
            ("paint-system", "绘制系统 PaintChain", "绘制系统 PaintChain 完整指南。"),
        ],
    },
    {
        "id": "input",
        "title": "事件、输入与动画",
        "description": "掌握鼠标、键盘、拖放、update/render、dt 和图层动画。",
        "topics": [
            ("input-animation", "事件、输入与动画", "事件、输入与动画完整指南。"),
        ],
    },
    {
        "id": "widget",
        "title": "控件系统 OtterWidget",
        "description": "学习内置控件、样式、焦点、输入、选择、下拉、单选组和表单案例。",
        "topics": [
            ("widget-system", "控件系统 OtterWidget", "控件系统 OtterWidget 完整指南。"),
        ],
    },
    {
        "id": "browser",
        "title": "浏览器、Web 与混合应用",
        "description": "用 CEF/WebView2 浏览器层构建 HTML UI、网页壳和混合桌面应用。",
        "topics": [
            ("browser-system", "浏览器、Web 与混合应用", "浏览器、Web 与混合应用完整指南。"),
        ],
    },
    {
        "id": "advanced",
        "title": "高级模块、完整案例与 AI Skill",
        "description": "覆盖渲染后端、联网、调试、性能、完整项目案例和 AI skill 工作流。",
        "topics": [
            ("advanced-and-ai", "高级模块、完整案例与 AI Skill", "高级模块、完整案例与 AI Skill 完整指南。"),
        ],
    },
]"""

content = re.sub(r'CATEGORIES = \[.*?\]\n\n\nSPECIAL_BODIES =', new_categories + '\n\n\nSPECIAL_BODIES =', content, flags=re.DOTALL)

Path("docs/build_lark_docs.py").write_text(content, encoding="utf-8")
print("Done patching.")
