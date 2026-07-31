#pragma once

// ============================================================
//  OtterAndroidWindowBackend.h —— 安卓窗口后端（NativeActivity）
// ============================================================
// 基于 NDK 的 android_native_app_glue + ANativeWindow + EGL，
// 实现 IWindowBackend（OtterWindowBackend.h），与 Win32 otterwindow /
// GLFW 后端等价对接图层树、动画、输入。
//
// 渲染器：OtterGLESRenderer.h（OpenGL ES 2.0 着色器渲染）。
//
// 接口位置：经 OtterWindowFactory.h 的 __ANDROID__ 分支选用。
// 创建入口：android_main(struct android_app*) 由 native_app_glue 调用，
//   在其中构造 AndroidWindowBackend(app) 并调用 run()。
//
// 输入映射：
//   - 触摸 DOWN  → dispatch_mouse_down（left_down=true）
//   - 触摸 MOVE  → dispatch_mouse_move（left_down=按住态）
//   - 触摸 UP    → dispatch_mouse_up（is_click=true）
//   坐标为物理像素，与框架其余后端一致。
//
// 生命周期：
//   - APP_CMD_INIT_WINDOW   → 创建 EGL surface/context、初始化渲染器
//   - APP_CMD_TERM_WINDOW   → 销毁 EGL surface（暂停渲染）
//   - APP_CMD_GAINED/LOST_FOCUS → 控制是否驱动动画
// ============================================================

#include "OtterWindowBackend.h"
#include "OtterGLESRenderer.h"
#include "OtterGLESGlyphProvider.h"
#include "OtterDebug.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <android/native_window.h>
#include <android/input.h>
#include <android_native_app_glue.h>

#include <chrono>
#include <functional>

namespace Otter
{
    class AndroidWindowBackend final : public IWindowBackend
    {
    public:
        explicit AndroidWindowBackend(struct android_app* app)
            : app_(app)
        {
            app_->userData = this;
            app_->onAppCmd = &AndroidWindowBackend::handle_cmd_thunk;
            app_->onInputEvent = &AndroidWindowBackend::handle_input_thunk;
            canvas_.set_anim_manager(&anim_manager_);
            OTTER_LOG_INFO("window", "Android window backend created");
        }

        ~AndroidWindowBackend() override
        {
            destroy_surface();
            if (display_ != EGL_NO_DISPLAY)
            {
                eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                if (context_ != EGL_NO_CONTEXT)
                    eglDestroyContext(display_, context_);
                eglTerminate(display_);
            }
            display_ = EGL_NO_DISPLAY;
            context_ = EGL_NO_CONTEXT;
        }

        // ── IWindowBackend ──────────────────────────────────────
        void* native_handle() const override { return app_->window; }
        int width() const override { return width_; }
        int height() const override { return height_; }
        RenderContext& renderer() override { return renderer_; }

        void close() override
        {
            running_ = false;
            ANativeActivity_finish(app_->activity);
        }

        void set_keyboard_target(std::function<bool(wchar_t)> char_cb,
                                 std::function<bool(Key)> key_cb = {},
                                 std::function<void()> defocus_cb = {}) override
        {
            if (keyboard_defocus_cb_)
                keyboard_defocus_cb_();
            keyboard_char_cb_ = std::move(char_cb);
            keyboard_key_cb_ = std::move(key_cb);
            keyboard_defocus_cb_ = std::move(defocus_cb);
        }

        // ── 图层树访问（与其余后端一致的 creat/get 代理）────────
        Layer& canvas() { return canvas_; }

        struct CreatProxy
        {
            Layer* parent;
            LayerRef operator[](std::string_view name) const { return LayerRef{ parent->creat(name) }; }
        };
        struct GetProxy
        {
            Layer* parent;
            Layer* operator[](std::string_view name) const { return parent->find(name); }
        };
        CreatProxy creat{ &canvas_ };
        GetProxy   get  { &canvas_ };

        void set_clear_color(Color color) { clear_color_ = color; }
        void on_render(std::function<void(RenderContext&)> cb) { render_cb_ = std::move(cb); }

        // ── 主循环 ──────────────────────────────────────────────
        void run() override
        {
            running_ = true;
            auto last = std::chrono::steady_clock::now();

            while (running_)
            {
                // 处理所有待处理的系统事件（窗口/输入/生命周期）
                int events = 0;
                struct android_poll_source* source = nullptr;
                // 有 surface 时非阻塞轮询，无 surface 时阻塞等待（省电）
                const int timeout = surface_ready_ ? 0 : -1;
                while (ALooper_pollAll(timeout, nullptr, &events,
                                       reinterpret_cast<void**>(&source)) >= 0)
                {
                    if (source)
                        source->process(app_, source);
                    if (app_->destroyRequested)
                    {
                        running_ = false;
                        return;
                    }
                    if (surface_ready_)
                        break;  // 已可渲染，跳出事件抽干，去画一帧
                }

                if (!surface_ready_)
                    continue;

                auto now = std::chrono::steady_clock::now();
                float dt = std::chrono::duration<float>(now - last).count();
                last = now;
                if (dt > 0.1f) dt = 0.1f;

                if (focused_)
                {
                    anim_manager_.tick(dt);
                    canvas_.tick(dt);
                }

                draw_frame();
            }
        }

    private:
        // 实现细节（EGL surface 管理 / 事件 / 输入）在 .inc 中
        #include "OtterAndroidWindowBackend_impl.inc"

        struct android_app* app_ = nullptr;

        EGLDisplay display_ = EGL_NO_DISPLAY;
        EGLSurface surface_ = EGL_NO_SURFACE;
        EGLContext context_ = EGL_NO_CONTEXT;
        EGLConfig  config_  = nullptr;

        bool running_ = false;
        bool surface_ready_ = false;
        bool focused_ = true;
        int  width_ = 1;
        int  height_ = 1;
        Color clear_color_{ 0.08f, 0.08f, 0.1f, 1.f };

        GLESRenderContext renderer_;
        GLESGlyphProvider glyphs_;
        bool glyphs_inited_ = false;
        Layer        canvas_{ "__otter_canvas__", true };
        AnimManager  anim_manager_;

        // 触摸状态
        float touch_x_ = 0.f;
        float touch_y_ = 0.f;
        bool  touch_down_ = false;

        std::function<bool(wchar_t)> keyboard_char_cb_;
        std::function<bool(Key)> keyboard_key_cb_;
        std::function<void()> keyboard_defocus_cb_;
        std::function<void(RenderContext&)> render_cb_;
    };
}
