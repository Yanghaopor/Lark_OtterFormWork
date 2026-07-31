# Otter Framework v1.0.7 更新日志

## 稳定性修复

### OtterDebug.h
- **修复 `format_log()` 未定义行为**: `va_list` 在 `va_end` 后重新 `va_start` 改为使用独立 `va_list` 变量，消除 C 标准未定义行为。

### OtterLayer.h
- **修复圆形绘制精度**: `fill_circle` / `stroke_circle` / `fill_circle(FillStyle)` 中的硬编码 `6.28318f` 改为精确的 `2.f * OTTER_PI`。
- **优化 `tick()` 回调遍历**: 原地压缩代替每帧拷贝整个 `std::function` 容器，减少帧循环内存分配。

### OtterRenderer.h (Direct2D)
- **新增纯色画笔 LRU 缓存**: `make_brush()` 缓存 256 个画笔按 `(R,G,B,A)` 索引，避免每帧重复创建 COM 对象。满时淘汰最久未使用条目。
- **D2D 设备丢失自动恢复**: `render_one_frame()` 在 `D2DERR_RECREATE_TARGET` 时自动重建渲染器和渲染目标，解决全屏切换/远程桌面/驱动崩溃后的黑屏问题。

### OtterWindow.h
- **修复 `dwm_transparent()` 编译保护**: `<dwmapi.h>` 的 `#include` 移出 `#ifndef OTTER_DISABLE_D2D` 守卫，确保透明窗口在所有配置下可编译。
- **6 处渲染调用统一为 `render_one_frame()`**: 主循环、WM_SIZE、WM_TIMER、WM_MOVING、WM_SIZING、WM_EXITSIZEMOVE 全部统一。

### OtterOnline.h
- **UDP 忙等轮询改为 `select()` 事件驱动**: 新增 `UdpSocket::wait_readable(timeout_ms)`，`RendezvousServer::loop()`、`Peer::loop()`、`StunClient::query()` 全部使用内核级等待，空载 CPU 占用降至零。
- **修复 `Peer::send()` 数据竞争**: `remote_direct_` 读写用 `std::mutex` 保护，`direct_connected_` 用 `memory_order_acquire/release`。

### OtterOpenGLRenderer.h
- **描边阴影支持**: `cmd_stroke` 和 `cmd_stroke_round_rect` 现在与 D2D 后端一致地应用待处理阴影（3 层偏移描边）。
- **锥形渐变更平滑**: `draw_polygon` 检测到 `Conic` 填充时自动将边界细分到 72 顶点，角度过渡与 D2D 的 72 段扇形一致。
- **位图/文字纹理缓存 LRU 限制**: `bitmap_cache_` (256 条目) 和 `text_cache_` (512 条目) 防止 GPU 内存无限增长。
- **Include 补充**: 添加 `<list>` 头文件以支持 LRU 链表。

### OtterWidget.h
- **`set_keyboard_target` 重载修复**: `TextField::focus()` 和 `TextArea::focus()` 调用处补上 `{}` 占位第三个参数 `key_up_cb`，消除编译错误 C2665。
- **剪贴板 RAII 保护**: 新增 `ClipboardGuard` 类，构造 `OpenClipboard` / 析构 `CloseClipboard`，确保异常安全。

## 项目清理
- 根目录清理 60+ 编译产物 (.obj/.exe/.dll/.log/.pak/.bin)、临时修复脚本、CEF 运行时文件、`.playwright-mcp`/`.codeartsdoer`/`backup` 目录。
- 删除 `OtterFrameworkStandalone.zip`（已解压到目录，每次构建 installer 时重新打包）。

## 测试
- `main.cpp` (DemoArcade) 编译零错误零警告
- `tests/plane_game/plane_game.cpp` (独立飞机大战) 编译零错误零警告
- `examples/gradient_showcase.cpp` (渐变色演示) 编译零错误零警告
- `examples/text_input.cpp` (文本输入) 编译零错误零警告

---

> 更多详情参见 `app/NovelEditor.cpp` 源码中的框架功能使用示例。
> 自动收集所有 `UPDATE_v*.md` 文件生成安装器的更新日志面板。
