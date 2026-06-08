# OtterFrameworkStandalone v1.0.2 更新说明

本次更新聚焦**渲染性能与 GPU 占用优化**，并补全跨平台能力。

---

## 重点修复：GPU / 显存占用过高

### 问题现象

程序运行后，若桌面使用动态壁纸，GPU 占用异常偏高；部分集成显卡（核显）的
显存会被生成的 exe 跑满。

### 根因

1. **主循环无限速**：`otterwindow` 主循环默认 `target_fps = 0`（不限制），
   且 VSync 标志虽存在却从未真正接入渲染器，导致每帧以最快速度出帧，GPU 被持续打满。
2. **核显软件回退**：D2D 渲染目标使用 `D2D1_RENDER_TARGET_TYPE_DEFAULT`，
   在部分核显上会被驱动悄悄回退到 WARP 软件渲染，显存 / CPU 占用飙升。
3. **每帧大量画笔分配**：D2D 后端每个绘制图元都 `CreateSolidColorBrush` + `Release`，
   单帧可达成百上千次 COM 对象分配（锥形渐变一次就 72 次）。

### 修复

- **默认开启 VSync**：帧率锁定到显示器刷新率，大幅降低 GPU/CPU 占用。
- **强制 GPU 硬件渲染**：新增 `RenderMode`，默认 `GPU`，避免软件回退跑满显存；
  GPU 创建失败时自动回退 `DEFAULT` 保证可用性。
- **共享纯色画笔**：D2D 后端复用单个画笔，仅 `SetColor` 改色，消除每帧画笔分配开销。

---

## 新增接口

### 1. VSync 垂直同步

```cpp
win.vsync(true);   // 默认即为 true，锁定刷新率（推荐）
win.vsync(false);  // 关闭，可配合 target_fps() 自定义限速
```

底层新增 `RenderContext::set_vsync(bool)`，OpenGL 经 `wglSwapIntervalEXT` 实现。

### 2. 渲染算力模式（GPU / CPU 手动选择，默认 GPU）

```cpp
#include "OtterWindowBackend.h"   // Otter::RenderMode

win.render_mode(Otter::RenderMode::GPU);   // 强制硬件加速（默认）
win.render_mode(Otter::RenderMode::CPU);   // 强制软件渲染（WARP，无 GPU / 调试）
win.render_mode(Otter::RenderMode::Auto);  // 系统自选
auto cur = win.render_mode();              // 查询当前模式
```

枚举定义：`OtterWindowBackend.h`

```cpp
enum class RenderMode { Auto, GPU, CPU };
```

---

## 跨平台能力补全

- **GLFW 后端**（`platform/glfw/OtterGlfwWindowBackend.h`，需定义 `OTTER_USE_GLFW`）
  现已接入完整的图层画布渲染：`canvas()`、`creat[]` / `get[]` 代理、
  鼠标移动 / 按键 / 滚轮事件分发、键盘字符、窗口尺寸回调、动画 tick、VSync。
- **便携 OpenGL 渲染器**（`OtterPortableOpenGLRenderer.h`）修复为自包含，
  不再依赖 Win32 专用头文件即可独立编译（补充局部 `Point` 定义）。
- **`<cstring>` 移植性修复**：`OtterOpenGLRenderer.h` 显式包含 `<cstring>`，
  消除非 MSVC 编译器（mingw / Linux）下 `std::memcpy` 未声明的报错。

---

## 兼容性

- 所有改动均为**接口新增 / 默认值调整**，不破坏既有 API。
- 旧代码无需修改即可获得 VSync 限速与 GPU 强制硬件渲染的收益。
- 如需恢复旧的“不限速”行为：`win.vsync(false).target_fps(0)`。

---

## 接口文档

详见仓库根目录 `接口.md`。
