#pragma once

#ifndef OTTER_USE_GLFW
#error "platform/glfw/OtterGlfwWindowBackend.h requires OTTER_USE_GLFW"
#endif

#include "../../OtterWindowBackend.h"
#include "../../OtterPortableOpenGLRenderer.h"
#include "../../OtterDebug.h"

#include <GLFW/glfw3.h>

#include <chrono>
#include <memory>
#include <stdexcept>

namespace Otter
{
    class GlfwWindowBackend final : public IWindowBackend
    {
    public:
        explicit GlfwWindowBackend(const WindowCreateInfo& info)
            : width_(info.width)
            , height_(info.height)
            , backend_(RenderBackend::OpenGL)
        {
            if (info.backend != RenderBackend::OpenGL)
                throw std::runtime_error("GLFW backend only supports OpenGL");

            if (!glfwInit())
                throw std::runtime_error("glfwInit failed");
            owns_glfw_ = true;

            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
            glfwWindowHint(GLFW_DOUBLEBUFFER, GLFW_TRUE);
            window_ = glfwCreateWindow(width_, height_, narrow_title(info.title).c_str(), nullptr, nullptr);
            if (!window_)
                throw std::runtime_error("glfwCreateWindow failed");

            glfwSetWindowUserPointer(window_, this);
            glfwMakeContextCurrent(window_);
            glfwSwapInterval(1);
            renderer_.initialize_native(window_, static_cast<unsigned int>(width_), static_cast<unsigned int>(height_));
            canvas_.set_anim_manager(&anim_manager_);  // 让图层可访问动画管理器
            install_callbacks();
            OTTER_LOG_INFO("window", "GLFW window backend created");
        }

        ~GlfwWindowBackend() override
        {
            if (window_)
            {
                glfwDestroyWindow(window_);
                window_ = nullptr;
            }
            if (owns_glfw_)
                glfwTerminate();
        }

        void* native_handle() const override { return window_; }
        int width() const override { return width_; }
        int height() const override { return height_; }
        RenderContext& renderer() override { return renderer_; }

        // ── 图层树访问（与 Win32 otterwindow 保持一致的接口）──────
        // 通过 creat["name"] 创建子图层，get["name"] 查找子图层。
        Layer& canvas() { return canvas_; }

        struct CreatProxy
        {
            Layer* parent;
            LayerRef operator[](std::string_view name) const
            {
                return LayerRef{ parent->creat(name) };
            }
        };
        struct GetProxy
        {
            Layer* parent;
            Layer* operator[](std::string_view name) const
            {
                return parent->find(name);
            }
        };
        CreatProxy creat{ &canvas_ };
        GetProxy   get  { &canvas_ };

        void run() override
        {
            running_ = true;
            auto last = std::chrono::steady_clock::now();
            while (running_ && window_ && !glfwWindowShouldClose(window_))
            {
                auto now = std::chrono::steady_clock::now();
                float dt = std::chrono::duration<float>(now - last).count();
                last = now;
                if (dt > 0.1f) dt = 0.1f;  // 防止断点/卡顿后动画跳变

                glfwPollEvents();

                // 驱动动画与画布逻辑（与 Win32 后端一致）
                anim_manager_.tick(dt);
                canvas_.tick(dt);

                renderer_.begin_frame(clear_color_);
                canvas_.flush(renderer_);      // 渲染图层树
                if (render_cb_)
                    render_cb_(renderer_);     // 兼容旧的自定义渲染回调
                renderer_.end_frame();
                glfwSwapBuffers(window_);       // VSync 已通过 glfwSwapInterval(1) 限速
            }
            running_ = false;
        }

        void close() override
        {
            running_ = false;
            if (window_)
                glfwSetWindowShouldClose(window_, GLFW_TRUE);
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

        void set_clear_color(Color color) { clear_color_ = color; }
        void on_render(std::function<void(RenderContext&)> cb) { render_cb_ = std::move(cb); }

    private:
        static std::string narrow_title(std::wstring_view title)
        {
            std::string out;
            out.reserve(title.size());
            for (wchar_t ch : title)
                out.push_back(ch >= 32 && ch <= 126 ? static_cast<char>(ch) : '?');
            return out;
        }

        static Key key_from_glfw(int key)
        {
            switch (key)
            {
            case GLFW_KEY_BACKSPACE: return Key::Backspace;
            case GLFW_KEY_TAB: return Key::Tab;
            case GLFW_KEY_ENTER: return Key::Enter;
            case GLFW_KEY_ESCAPE: return Key::Escape;
            case GLFW_KEY_SPACE: return Key::Space;
            case GLFW_KEY_LEFT: return Key::Left;
            case GLFW_KEY_UP: return Key::Up;
            case GLFW_KEY_RIGHT: return Key::Right;
            case GLFW_KEY_DOWN: return Key::Down;
            default:
                if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
                    return key_from_ascii(static_cast<char>('A' + key - GLFW_KEY_A));
                if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
                    return key_from_ascii(static_cast<char>('0' + key - GLFW_KEY_0));
                return Key::Unknown;
            }
        }

        void install_callbacks()
        {
            glfwSetFramebufferSizeCallback(window_, [](GLFWwindow* window, int w, int h) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self) return;
                self->width_ = std::max(1, w);
                self->height_ = std::max(1, h);
                self->renderer_.resize(static_cast<unsigned int>(self->width_), static_cast<unsigned int>(self->height_));
            });

            glfwSetKeyCallback(window_, [](GLFWwindow* window, int key, int, int action, int) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self || action == GLFW_RELEASE) return;
                const Key mapped = key_from_glfw(key);
                if (mapped == Key::Escape)
                    self->close();
                if (self->keyboard_key_cb_)
                    self->keyboard_key_cb_(mapped);
            });

            glfwSetCharCallback(window_, [](GLFWwindow* window, unsigned int codepoint) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self || !self->keyboard_char_cb_) return;
                if (codepoint <= 0xFFFFu)
                    self->keyboard_char_cb_(static_cast<wchar_t>(codepoint));
            });

            // ── 鼠标移动：转发到图层树（物理像素坐标）──────────────
            glfwSetCursorPosCallback(window_, [](GLFWwindow* window, double x, double y) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self) return;
                float nx = static_cast<float>(x), ny = static_cast<float>(y);
                MouseEvent e;
                e.x = nx; e.y = ny;
                e.delta_x = nx - self->mouse_x_;
                e.delta_y = ny - self->mouse_y_;
                e.left_down = self->left_pressed_;
                self->mouse_x_ = nx; self->mouse_y_ = ny;
                self->canvas_.dispatch_mouse_move(e);
            });

            // ── 鼠标按键：down / up（含点击判定）────────────────────
            glfwSetMouseButtonCallback(window_, [](GLFWwindow* window, int button, int action, int) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self) return;
                MouseEvent e;
                e.x = self->mouse_x_; e.y = self->mouse_y_;
                bool is_left  = (button == GLFW_MOUSE_BUTTON_LEFT);
                bool is_right = (button == GLFW_MOUSE_BUTTON_RIGHT);
                if (action == GLFW_PRESS)
                {
                    if (is_left)  { self->left_pressed_ = true;  e.left_down  = true; }
                    if (is_right) { e.right_down = true; }
                    self->canvas_.dispatch_mouse_down(e);
                }
                else if (action == GLFW_RELEASE)
                {
                    if (is_left)  self->left_pressed_ = false;
                    // 简化：松开即视为一次点击（GLFW 无内置移动容差判定）
                    self->canvas_.dispatch_mouse_up(e, /*is_click=*/true, /*is_right=*/is_right);
                }
            });

            // ── 鼠标滚轮 ────────────────────────────────────────────
            glfwSetScrollCallback(window_, [](GLFWwindow* window, double, double yoffset) {
                auto* self = static_cast<GlfwWindowBackend*>(glfwGetWindowUserPointer(window));
                if (!self) return;
                MouseEvent e;
                e.x = self->mouse_x_; e.y = self->mouse_y_;
                e.wheel_delta = static_cast<float>(yoffset);
                self->canvas_.dispatch_wheel(e);
            });
        }

        GLFWwindow* window_ = nullptr;
        bool owns_glfw_ = false;
        bool running_ = false;
        int width_ = 1;
        int height_ = 1;
        RenderBackend backend_ = RenderBackend::OpenGL;
        Color clear_color_{ 0.08f, 0.08f, 0.1f, 1.f };
        PortableOpenGLRenderContext renderer_;

        // 图层树根画布 + 动画管理器（与 Win32 otterwindow 对应）
        Layer        canvas_{ "__otter_canvas__", true };
        AnimManager  anim_manager_;

        // 鼠标状态（物理像素）
        float mouse_x_ = 0.f;
        float mouse_y_ = 0.f;
        bool  left_pressed_ = false;

        std::function<bool(wchar_t)> keyboard_char_cb_;
        std::function<bool(Key)> keyboard_key_cb_;
        std::function<void()> keyboard_defocus_cb_;
        std::function<void(RenderContext&)> render_cb_;
    };
}
