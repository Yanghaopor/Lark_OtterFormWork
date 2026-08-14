# Otter Framework Standalone

This folder is a framework-only copy of Otter and the runtime dependencies needed by its optional framework components.

The relative layout is preserved intentionally. Do not flatten the headers or move component folders, because existing includes use paths such as:

```cpp
#include "OtterCreat.h"
#include "app/OtterChromeNode.h"
#include "platform/glfw/OtterGlfwWindowBackend.h"
#include "../../OtterWindowBackend.h"
```

Included:

- Core framework headers: `Otter*.h`
- Platform abstraction headers and backends: `OtterPlatform.h`, `OtterWindowBackend.h`, `OtterWindowFactory.h`, `platform/`
- Rendering backends: D2D/Win32 headers, OpenGL headers, portable OpenGL header, Raylib renderer header
- Framework Chrome component: `app/OtterChromeNode.h`, `app/OtterChromeNode.cpp`
- Optional document-editor component: `app/OtterDocumentEditor.h` plus its text document,
  input, CJK layout, file-I/O, theme, and DPI helper headers
- Optional OpenAI Responses client: `app/OtterOpenAIResponses.h` (Windows / WinHTTP)
- Required third-party packages for kept components: CEF SDK/runtime and Raylib
- Runtime files for Chrome/CEF and GPU loading: `libcef.dll`, `icudtl.dat`, `resources.pak`, `locales/`, `chrome_*.pak`, `v8_context_snapshot.bin`, `libEGL.dll`, `libGLESv2.dll`, `vulkan-1.dll`, `d3dcompiler_47.dll`, `dxcompiler.dll`, `dxil.dll`
- Native link libraries needed when enabling the Chrome component on Windows: `user32.lib`, `ole32.lib`, `oleaut32.lib`, `shell32.lib`, `gdi32.lib`, `opengl32.lib`, `d3d11.lib`, `dxgi.lib`, `windowscodecs.lib`, `winhttp.lib`, `ws2_32.lib`, CEF `libcef.lib`, and `libcef_dll_wrapper.lib`
- Framework documentation: `docs/`

Not included:

- HTML app shells or browser UI pages
- Demo/game/software entry files such as `Demo.h`, `main.cpp`, `player_shell_main.cpp`, or `performance_test.cpp`
- App-specific UI helpers such as rounded-window demo code or theme files. The generic
  document-editor theme is kept because it is part of `OtterDocumentEditor`'s public API.
- Old Visual Studio project files and batch build scripts that referenced removed demos
- Unrelated image assets, generated executables, object files, build logs, and temporary patch scripts
- FFmpeg package documentation and package files, because no kept framework source currently depends on them

This standalone folder is a clean source/dependency package. Create a new application project outside this folder and include only the framework headers/components you need.
