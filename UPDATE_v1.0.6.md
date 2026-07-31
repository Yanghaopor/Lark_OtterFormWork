# OtterFrameworkStandalone v1.0.6 更新说明

本次更新聚焦**测试体系、示例扩充、AI 技能文档**，并修复 **CEF 嵌入浏览器的视频播放与帧率问题**。

---

## 一、测试体系（新增 tests/）

- **`tests/test_core_headless.cpp`** —— 核心层无渲染单元测试。覆盖图层树创建/查找、
  属性链式调用、`LayerHandle` 弱引用防悬垂、鼠标命中+事件分发、`on_update` 帧驱动与
  自动注销、`bring_to_front`。**不实例化渲染器，无需 GPU/窗口**，任意平台（g++/clang/MSVC）
  可编译运行，适合 CI。
- **`tests/run_tests.sh`** —— 一键脚本，三层验证：
  - `core`：编译并运行核心单元测试；
  - `headers`：全部头文件 MinGW 语法检查；
  - `examples`：Windows GUI 示例真实链接成 `.exe`（自动跳过需 WebView2/CEF 的可选示例）。

验证环境：g++ 15.2.0 / MSYS2 MinGW-w64 / C++20。

---

## 二、示例扩充（examples/）

新增 4 个可编译示例（每个文件头含编译命令）：

- **`counter.cpp`** —— 入门：子层+`hit_area` 当按钮、`on_click`/`on_mouse_enter`/`leave`、
  `shared_ptr` 共享状态。
- **`gradient_showcase.cpp`** —— 绘制：线性/径向渐变、`bezier_to` 波浪、`arc` 进度环、逐帧动画。
- **`text_input.cpp`** —— 键盘：`set_keyboard_target`（字符+Key 重载）、文本缓冲、闪烁光标、聚焦/失焦。
- **`grid_gallery.cpp`** —— 布局：窗口级 `Layout` + 子层 `LayoutPos`、子层局部坐标 `on_render`。
- **`cef_bilibili.cpp`** —— 嵌入 CEF 浏览器（OSR）打开 bilibili，演示多进程引导、键盘转发、
  命中测试。配套构建脚本 `build_cef_bilibili.py`（MSVC）。

---

## 三、AI 技能文档（.claude/skills/otter-framework/）

新增完整的 Claude Code 技能，教 AI 正确使用框架：
- `SKILL.md` —— 入口：第一性原理、最小程序、API 速查、坐标系、常见陷阱。
- `references/01~06` —— 分册：窗口 / 图层与绘制 / 输入 / 布局动画 / P2P 网络 / 嵌入浏览器。

已同步上传至独立技能仓库，便于跨项目复用。

---

## 四、CEF 嵌入浏览器修复

### 1. 视频自动播放失效（命令行开关 bug）

`OtterChromeNode.cpp` 的 `OnBeforeCommandLineProcessing` 中，
`AppendSwitch("autoplay-policy=no-user-gesture-required")` 把「名=值」整串当成开关**名**注册，
含 `=` 被 Chromium 判为无效开关 → 自动播放策略从未生效。已改为
`AppendSwitchWithValue("autoplay-policy", "no-user-gesture-required")`；同样写错的
`enable-system-flash=false` 已移除。

### 2. H.264 / H.265 硬解强化

`enable-features` 补充 `MediaFoundationClearPlayback,D3D11VideoDecoder`，配合既有
`PlatformHEVCDecoderSupport`，让视频走 MediaFoundation / D3D11 GPU 硬解。

> ⚠️ **重要说明**：若 `libcef.dll` 本身未编入专有编解码器（H.264/AAC），
> 上述开关无法凭空启用解码器，视频会报「不支持 HTML5 播放器」。诊断与解决见
> `.claude/skills/otter-framework/references/06-browser-cef.md`：需替换为官方
> cef-builds 的 Standard Distribution（默认带 H.264/AAC）。

### 3. OSR 帧率优化（有界，不改渲染架构）

- **帧率对齐刷新率**：`windowless_frame_rate` 由硬编码 90 改为跟随主显示器刷新率
  （`primary_display_refresh_hz()`，夹在 30–144，回退 60），消除 90Hz 与 60Hz 屏的拍频卡顿。
- **消除多余全帧拷贝**：`update_frame` 不再「先整帧复制上一帧、再贴脏矩形」——CEF 每次都
  交付完整帧，现改为直接从源整帧拷贝一次；脏矩形仅作 GPU 增量上传提示。

> 彻底零拷贝（GPU 纹理直采样）受限于当前 D2D 1.0（`ID2D1HwndRenderTarget` 无法采样
> D3D11 纹理），需升级 D2D 1.1 或走 OpenGL DX-interop，属后续大改动。

---

## 五、打包器更新

- `build_installer_exe.py`：随安装器一并打包 `examples/`、`tests/`、`.claude/skills/`、
  `docs/`、构建脚本，以及**自动收集所有** `UPDATE_v*.md`（不再硬编码版本号，避免遗漏）。
- `deploy_otter_framework.py`：部署到 Visual Studio 时，额外把示例/测试/技能/文档复制到
  `redist/.../samples/`，作为随附参考资料（不影响编译链路）。

---

## 兼容性

- 所有改动为**新增内容 + CEF 配置修复**，不破坏既有 API。
- 非 CEF 用户不受影响；CEF 用户获得正确的自动播放与更平稳的帧率。

---

## 接口文档

详见仓库根目录 `接口.md`（§7 记录本次新增）。
