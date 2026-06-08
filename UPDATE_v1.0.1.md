# OtterFrameworkStandalone v1.0.1 更新说明

## 新增功能

### 1. 窗口级毛玻璃

`otterwindow` 新增窗口级玻璃材质接口，可在 Windows 上启用 DWM 背景材质。

新增 API：

```cpp
win.glass(true);
win.glass_mode(Otter::otterwindow::GlassMode::Acrylic);
win.glass_tint(Otter::Color::from_rgb_hex(0x15202B, 0.38f));
win.keep_glass_active_on_blur();
```

支持模式：

```cpp
Otter::otterwindow::GlassMode::Auto
Otter::otterwindow::GlassMode::Blur
Otter::otterwindow::GlassMode::Acrylic
Otter::otterwindow::GlassMode::Mica
```

推荐调用：

```cpp
Otter::otterwindow win(980, 640, L"Glass Window", Otter::RenderBackend::Direct2D);

win.borderless()
   .draggable()
   .rounded_corners()
   .glass_mode(Otter::otterwindow::GlassMode::Acrylic)
   .glass_tint(Otter::Color::from_rgb_hex(0x15202B, 0.38f))
   .keep_glass_active_on_blur()
   .set_clear_color(Otter::Color::transparent());
```

`keep_glass_active_on_blur()` 用于在窗口失去焦点后重新应用玻璃材质和深色 DWM 属性，减少 Acrylic/Blur 材质失焦后变灰的情况。

### 2. 窗口圆角

新增 DWM 圆角偏好接口：

```cpp
win.rounded_corners();        // 标准圆角
win.rounded_corners(true, true); // 小圆角
win.rounded_corners(false);   // 禁用圆角
```

新增真实窗口区域裁剪接口：

```cpp
win.rounded_region(18.f);
```

`rounded_corners()` 使用 Windows 11 DWM 圆角偏好。  
`rounded_region()` 使用 Win32 `CreateRoundRectRgn` 直接裁剪窗口区域，适合无边框窗口需要强制圆角时使用。

### 3. WebView2 透明背景支持

`OtterWebView2Node` 现在会尝试：

- 将 WebView2 controller 默认背景设为透明。
- 在文档创建时注入透明背景 CSS。
- 让透明 HTML 可以叠加在玻璃窗口上。

透明 HTML 示例：

```html
<style>
html, body {
  margin: 0;
  width: 100%;
  height: 100%;
  background: transparent;
}
</style>
```

### 4. OpenGL Alpha 通道

`OtterOpenGLRenderer` 的 Win32 像素格式新增：

```cpp
pfd.cAlphaBits = 8;
```

这让 OpenGL 后端具备更好的透明合成基础。

## 新增测试示例

### 毛玻璃窗口测试

文件：

```text
examples/glass_window.cpp
```

功能：

- 无边框
- 可拖拽
- 圆角
- Acrylic 毛玻璃

### WebView2 透明毛玻璃测试

文件：

```text
examples/glass_webview2.cpp
```

功能：

- 圆角毛玻璃窗口
- WebView2 透明 HTML
- WebView2 直接绑定主窗口 HWND，避免中间子窗口白底/黑底问题

## WebView2 测试编译命令

```bat
cl /std:c++20 /EHsc /utf-8 examples\glass_webview2.cpp app\OtterWebView2Node.cpp ^
  /Fe:D:\tmp\otter_glass_webview2.exe ^
  /link d2d1.lib dwrite.lib opengl32.lib gdi32.lib windowscodecs.lib winhttp.lib ^
  imm32.lib dwmapi.lib shell32.lib user32.lib ole32.lib oleaut32.lib oleacc.lib ^
  runtimeobject.lib wbemuuid.lib shlwapi.lib comctl32.lib advapi32.lib ^
  WebView2LoaderStatic.lib ^
  /LIBPATH:packages\Microsoft.Web.WebView2.1.0.3800.47\build\native\x64
```

## 已知限制

- WebView2 HWND 透明和 DWM 毛玻璃的组合对窗口样式较敏感。
- 当前测试中顶部可能仍出现一条系统 frame 颜色带，这是 DWM frame 扩展和 WebView2 HWND 合成共同造成的显示残留。
- 为保持 WebView2 透明毛玻璃可用，v1.0.1 保留了当前 DWM frame 扩展实现。

## 推荐使用方式

如果只是框架原生 UI，需要毛玻璃：

```cpp
win.borderless()
   .draggable()
   .rounded_corners()
   .glass_mode(Otter::otterwindow::GlassMode::Acrylic)
   .keep_glass_active_on_blur()
   .set_clear_color(Otter::Color::transparent());
```

如果需要 WebView2 透明页面叠加：

```cpp
Otter::OtterWebView2Node::initialize(GetModuleHandleW(nullptr));

auto* webview = Otter::OtterWebView2Layer::attach(
    root,
    win.width(),
    win.height(),
    win.native_handle());

webview->load_html(LR"HTML(
<!doctype html>
<html>
<body style="margin:0;background:transparent;">
  <div style="color:white;font:32px Segoe UI;">Transparent WebView2</div>
</body>
</html>
)HTML");
```
