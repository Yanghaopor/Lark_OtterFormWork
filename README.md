# Otter Framework 4.0（水獭图形框架）

> **Header-only C++20 GUI 框架 — Windows Direct2D/DirectWrite + 跨平台 OpenGL**

Otter 让你用最少的代码写出视觉效果精良的桌面应用。核心范式：**窗口 → 图层树 → 绘画链**。

[![License](https://img.shields.io/badge/license-Apache%202.0-blue)](LICENSE_APACHE_2_0.txt)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)](https://en.cppreference.com/w/cpp/20)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20%7C%20Linux%20%7C%20macOS%20%7C%20Android-lightgrey)

---

## 开发者

| 角色 | 署名 |
|------|------|
| **第一开发者** | Yanghaopor（项目创建者、架构设计、CEF/WebView2 集成、跨平台后端） |
| **第二开发者** | Claude（Anthropic AI — v1.0.7 稳定性修复、OpenGL 功能补全、安装器维护、文档与 Skill 体系构建） |

---

## 特性

- **纯头文件**：`#include "OtterWindow.h"` 即可，零预编译依赖
- **双渲染后端**：Direct2D + DirectWrite（ClearType 子像素文字）或 OpenGL（跨平台 + 自定义 GLSL shader）
- **图层树架构**：所有 UI 元素是树上的 `Layer` 节点，支持嵌套、变换、CSS 效果（背景/边框/圆角/模糊/羽化）
- **绘画链**：声明式绘制 API — `move_to → line_to → arc → close → fill` 流式调用
- **内置控件**：TextField / TextArea（含 Undo/Redo + 行号 + 富文本）/ ImageView / Checkbox / Dropdown / RadioButton 等
- **高级文档编辑**：可选 `DocumentEditor`，提供 CJK 断行、文档级撤销、查找替换、中文输入规则与内联 IME
- **网格布局**：CSS Grid 风格的 `Layout + LayoutPos` 声明式布局
- **补间动画**：17 种 Easing 曲线，支持 translate/scale/rotate/opacity
- **P2P 网络**：UDP + STUN + NAT 穿透 + Relay 中继（`OtterOnline.h`）
- **浏览器嵌入**：CEF（离屏渲染，可透明混合）和 WebView2（原生子窗口）
- **Responses 客户端**：可选 `Otter::AI` Windows/WinHTTP 客户端，支持 SSE、函数工具与结构化输出
- **一键安装**：`OtterFrameworkInstaller.exe` 自动部署到 Visual Studio

---

## 快速开始

```cpp
#include "OtterWindow.h"

int main()
{
    Otter::otterwindow win(800, 600, L"Hello Otter");
    win.set_clear_color(Otter::Color::from_rgb_hex(0x101418));

    Otter::Layer* root = win.get["__otter_canvas__"];
    root->on_render([&](Otter::PaintChain& c, float) -> bool {
        c.fill_round_rect(20, 20, 760, 560, 16,
            Otter::Color::from_rgb_hex(0x1E2530));
        Otter::TextStyle ts;
        ts.font_family = L"Segoe UI";
        ts.font_size = 28;
        ts.color = Otter::Color::white();
        c.text(L"Hello Otter!", 48, 48, ts);
        return true;
    });

    win.run();
    return 0;
}
```

**编译（MSVC）**：
```batch
cl /EHsc /std:c++20 /MD /W3 /utf-8 myapp.cpp ^
   d2d1.lib dwrite.lib windowscodecs.lib gdi32.lib user32.lib ^
   ole32.lib dwmapi.lib opengl32.lib winhttp.lib imm32.lib ^
   shell32.lib kernel32.lib /Fe:myapp.exe
```

---

## 项目结构

```
OtterFrameworkStandalone/
├── OtterCreat.h                 ← 顶层入口
├── OtterLayer.h                 ← 核心：Layer + PaintChain + 数据类型 + AnimManager
├── OtterWindow.h                ← otterwindow + Win32 消息循环 + 事件分发
├── OtterRenderer.h              ← Direct2D 渲染后端
├── OtterOpenGLRenderer.h        ← OpenGL 渲染后端（含 shader 支持）
├── OtterWidget.h                ← 内置控件库
├── OtterDebug.h                 ← 日志系统 + 性能计时
├── OtterInput.h                 ← 键盘 Key 枚举
├── OtterText.h                  ← 字体加载 + 富文本构建
├── OtterOnline.h                ← P2P UDP 网络
├── OtterPlatform.h              ← 平台抽象层
├── OtterWindowBackend.h         ← 窗口后端接口
├── OtterWindowFactory.h         ← 跨平台窗口工厂
├── OtterPortableOpenGLRenderer.h ← 便携 OpenGL 后端
├── OtterRaylibRenderer.h        ← Raylib 渲染后端
├── app/                         ← 扩展组件（浏览器、DocumentEditor、OpenAI Responses）
├── platform/                    ← 平台后端（GLFW / Android）
├── examples/                    ← 可编译运行的示例
├── tests/                       ← 测试套件
├── docs/                        ← 完整文档（62 篇中文手册）
├── .claude/skills/              ← AI 使用技能包
├── UPDATE_v*.md                 ← 版本更新日志
├── build_installer_exe.py       ← 打包安装器脚本
├── installer_gui.py             ← 安装器 GUI
├── deploy_otter_framework.py    ← 部署到 Visual Studio
├── OtterFrameworkInstaller.spec ← PyInstaller 配置
├── 接口.md                      ← 接口权威清单
└── README.md                    ← 本文件
```

---

## 安装

### 方式一：一键安装器（推荐）
运行 `OtterFrameworkInstaller.exe`，自动检测 Visual Studio 并部署头文件、库文件和运行时资源。

### 方式二：手动
将本目录添加到项目的 include 路径。确保目录结构完整（头文件间有相对路径引用）。

### 构建安装器
```bash
pip install pyinstaller
python build_installer_exe.py
# 输出: dist/OtterFrameworkInstaller.exe
```

---

## 文档

- **API 速查**：本 README + `接口.md`
- **完整手册**：`docs/` 目录（62 篇中文文档，覆盖窗口/图层/绘制/事件/布局/动画/控件/透明/混合/示例）
- **AI 使用技能**：`.claude/skills/otter-framework/`（12 册参考 + 主入口，含高级文本与 Responses 指南）
- **版本日志**：`UPDATE_v*.md`（v1.0.1 → v1.0.8）

---

## 版本历史

| 版本 | 日期 | 关键变更 |
|------|------|---------|
| v1.0.8 | 2026-08 | 从 Project1 合并通用高级文本编辑组件（文档模型、中文输入、CJK 排版、文件读写、DocumentEditor）与可选 OpenAI Responses 客户端；窗口新增 DPI、Esc、按键/字符、Alt 热键与内联 IME 回调，无需应用替换 WNDPROC。详见 UPDATE_v1.0.8.md。 |
| v1.0.7 | 2026-08 | **Claude 贡献**：format_log va_list UB 修复、D2D 画笔 LRU 缓存、D2D 设备丢失自动恢复、OpenGL 描边阴影支持、OpenGL 锥形渐变更平滑、OpenGL 缓存 LRU 限制、dwm_transparent 编译保护修复、OtterOnline select() 事件驱动替代忙等轮询、OtterOnline 数据竞争修复、剪贴板 RAII 保护、圆形 2*OTTER_PI 精度修复、tick() 回调原地压缩优化、行号标尺、Undo/Redo 栈、富文本 TextRun 模型、Tab 缩进、选区边缘自动滚动、项目清理。详见 UPDATE_v1.0.7.md |
| v1.0.6 | 2025-05 | DPI 策略切换、高级渲染模式、VSync 默认开启、强制 GPU 模式、移除窗口背景闪烁 |
| v1.0.5 | 2025-04 | 安装器自动更新记录、部署脚本路径修正、CEF 子进程初始化修复、默认字体规范化 |
| v1.0.4 | 2025-04 | TypeScript 本地类型生成器、新增 OOP UI 指南分册、Widget set_text 保护、HwndRenderTarget 默认 GPU 硬件 |
| v1.0.3 | 2025-03 | 物理像素坐标系、96 DPI 固定、自定义字体加载、D2D 设置的高质量文字渲染 |
| v1.0.2 | 2025-03 | 算力模式（RenderMode）控制 GPU/CPU 路径选择 |
| v1.0.1 | 2025-03 | 窗口初始定位、环境变量清理、临时日志移除 |
| v1.0.0 | 2025-02 | 初始发布 |

---

## 许可

Apache License 2.0 — 详见 [LICENSE_APACHE_2_0.txt](LICENSE_APACHE_2_0.txt)
