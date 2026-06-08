#pragma once

#include "OtterInput.h"
#include "OtterLayer.h"

#include <functional>
#include <memory>
#include <string_view>

namespace Otter
{
    enum class RenderBackend
    {
#ifndef OTTER_DISABLE_D2D
        Direct2D,
#endif
        OpenGL,
    };

    // ── 渲染算力模式（GPU / CPU 选择）───────────────────────────────
    // 用于控制底层渲染器使用硬件加速还是软件回退：
    //   Auto : 自动（优先 GPU 硬件，失败再回退软件）——默认值
    //   GPU  : 强制硬件加速（Direct2D 强制 HARDWARE 渲染目标 / OpenGL 硬件上下文）
    //   CPU  : 强制软件渲染（Direct2D 使用 WARP 软件渲染目标）
    //
    // 设计动机：
    //   部分集成显卡（核显）在 DEFAULT 类型下可能被驱动悄悄回退到 WARP 软件渲染，
    //   导致显存/CPU 占用异常飙高（尤其桌面已有动态壁纸占用 GPU 时）。
    //   显式选择 GPU 可避免这种回退；CPU 模式则供无 GPU 或调试场景使用。
    enum class RenderMode
    {
        Auto,   // 自动：优先 GPU，失败回退软件
        GPU,    // 强制硬件加速
        CPU,    // 强制软件渲染（WARP）
    };

    inline constexpr RenderBackend default_render_backend()
    {
#ifndef OTTER_DISABLE_D2D
        return RenderBackend::Direct2D;
#else
        return RenderBackend::OpenGL;
#endif
    }

    // 默认渲染算力模式：GPU 硬件加速（避免核显软件回退跑满显存）
    inline constexpr RenderMode default_render_mode()
    {
        return RenderMode::GPU;
    }

    struct WindowCreateInfo
    {
        int width = 0;
        int height = 0;
        std::wstring_view title;
        RenderBackend backend = default_render_backend();
    };

    class IWindowBackend
    {
    public:
        virtual ~IWindowBackend() = default;
        virtual void* native_handle() const = 0;
        virtual int width() const = 0;
        virtual int height() const = 0;
        virtual RenderContext& renderer() = 0;
        virtual void run() = 0;
        virtual void close() = 0;
        virtual void set_keyboard_target(std::function<bool(wchar_t)> char_cb,
                                         std::function<bool(Key)> key_cb = {},
                                         std::function<void()> defocus_cb = {}) = 0;
    };
}
