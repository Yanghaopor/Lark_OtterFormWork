#pragma once

// ============================================================
//  OtterGLESRenderer.h —— OpenGL ES 2.0 着色器渲染后端（安卓）
// ============================================================
// 背景：
//   桌面端 OtterPortableOpenGLRenderer.h 使用 OpenGL 固定管线
//   （glBegin/glEnd/glOrtho/glMatrixMode/glVertex2f），而 Android 的
//   OpenGL ES 2.0+ 完全移除了固定管线。因此安卓必须用「着色器 + 顶点数组」
//   重写渲染器。
//
// 设计：
//   - 实现 RenderContext 抽象基类（OtterLayer.h），与 D2D / 桌面 GL 后端等价。
//   - 几何生成逻辑（path / round_rect / arc / bezier）与可移植渲染器保持一致，
//     仅把「固定管线绘制」替换为「shader + glDrawArrays」。
//   - ES 没有矩阵栈，这里自维护一个 3x3 仿射变换栈（push_transform/pop_transform）。
//   - 投影：左上角原点、Y 轴向下（与框架其余坐标系一致），通过投影矩阵实现。
//
// 接口位置：经 OtterWindowFactory.h 的 __ANDROID__ 分支选用，
//   由 OtterAndroidWindowBackend.h 创建并持有。
//
// 限制（首版）：
//   - cmd_text / cmd_draw_bitmap 暂为占位（文本与位图需纹理/字形栅格化，后续补全）。
//   - 模糊 / 阴影为近似或 no-op。
// ============================================================

#include "OtterLayer.h"

#include <GLES2/gl2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Otter
{
    // 文字渲染由安卓后端注入的字形图集提供（解耦：渲染器不直接依赖 stb）。
    // 任何实现该接口的对象都可作为文字后端。
    class IGlyphProvider
    {
    public:
        virtual ~IGlyphProvider() = default;
        virtual bool glyph_ready() const = 0;
        virtual unsigned int glyph_texture() const = 0;
        virtual void glyph_flush_atlas() = 0;
        virtual float glyph_ascent(float pixel_height) = 0;
        virtual float glyph_line_height(float pixel_height) = 0;
        // 返回单个 codepoint 的图集 UV(u0,v0,u1,v1)、像素尺寸(w,h)、
        // 承距(bx,by)、笔进(adv)。found=false 表示空白字形(仅前进)。
        struct Quad { float u0,v0,u1,v1,w,h,bx,by,adv; bool found; };
        virtual Quad glyph_quad(uint32_t codepoint, float pixel_height) = 0;
    };

    class GLESRenderContext : public RenderContext
    {
    public:
        GLESRenderContext() = default;
        ~GLESRenderContext() override { destroy_gl(); }

        // 注入文字后端(安卓后端在初始化后调用)。
        void set_glyph_provider(IGlyphProvider* p) { glyphs_ = p; }

        // ── 后端生命周期 ────────────────────────────────────────
        void initialize_native(void* /*native*/, unsigned int width, unsigned int height) override
        {
            ensure_program();
            resize(width, height);
        }

        void resize(unsigned int width, unsigned int height) override
        {
            width_ = std::max(1u, width);
            height_ = std::max(1u, height);
            glViewport(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_));
            build_projection();
        }

        void set_resize_clear_color(const Color& color) override { resize_clear_color_ = color; }
        void set_color_key_mode(bool enable) override { color_key_mode_ = enable; }

        void begin_frame(Color clear_color = Color{ 0.08f, 0.08f, 0.1f, 1.f }) override
        {
            ensure_program();
            glDisable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            glClearColor(clear_color.r, clear_color.g, clear_color.b,
                         color_key_mode_ ? 0.f : clear_color.a);
            glClear(GL_COLOR_BUFFER_BIT);

            // 重置变换栈与路径
            transform_stack_.clear();
            transform_stack_.push_back(identity());
            opacity_stack_.clear();
            path_.clear();
            path_closed_ = false;

            glUseProgram(program_);
            glUniformMatrix4fv(u_proj_, 1, GL_FALSE, projection_.data());
        }

        bool end_frame() override
        {
            glUseProgram(0);
            glFlush();
            return true;
        }

        // ── 变换栈（自维护 3x3 仿射，存为列优先 4x4 上传）──────────
        void push_transform(float tx, float ty, float sx = 1.f, float sy = 1.f, float rot = 0.f) override
        {
            Mat3 m = transform_stack_.back();
            m = mul(m, translate(tx, ty));
            if (rot != 0.f)
                m = mul(m, rotate(rot));
            m = mul(m, scale(sx, sy));
            transform_stack_.push_back(m);
        }

        void pop_transform() override
        {
            if (transform_stack_.size() > 1)
                transform_stack_.pop_back();
        }

        void push_style(const LayerStyle& style) override { opacity_stack_.push_back(style.opacity); }
        void pop_style() override { if (!opacity_stack_.empty()) opacity_stack_.pop_back(); }

        // ── 路径操作 ────────────────────────────────────────────
        void cmd_move_to(float x, float y) override
        {
            path_.clear();
            path_.push_back({ x, y });
            path_closed_ = false;
        }

        void cmd_line_to(float x, float y) override { path_.push_back({ x, y }); }

        void cmd_bezier_to(float cx1, float cy1, float cx2, float cy2, float ex, float ey) override
        {
            if (path_.empty()) { path_.push_back({ ex, ey }); return; }
            const Point start = path_.back();
            for (int i = 1; i <= 18; ++i)
            {
                const float t = static_cast<float>(i) / 18.f;
                const float u = 1.f - t;
                const float x = u*u*u*start.x + 3.f*u*u*t*cx1 + 3.f*u*t*t*cx2 + t*t*t*ex;
                const float y = u*u*u*start.y + 3.f*u*u*t*cy1 + 3.f*u*t*t*cy2 + t*t*t*ey;
                path_.push_back({ x, y });
            }
        }

        void cmd_arc(float cx, float cy, float radius, float start_angle, float end_angle) override
        {
            const int steps = std::max(8, static_cast<int>(std::abs(end_angle - start_angle) * radius / 8.f));
            for (int i = 0; i <= steps; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const float a = start_angle + (end_angle - start_angle) * t;
                path_.push_back({ cx + std::cos(a) * radius, cy + std::sin(a) * radius });
            }
        }

        void cmd_close_path() override { path_closed_ = true; }

        // ── 绘制指令 ────────────────────────────────────────────
        void cmd_fill(const FillStyle& style) override
        {
            if (path_.size() < 3) return;
            draw_arrays(GL_TRIANGLE_FAN, path_, style.color);
        }

        void cmd_stroke(const StrokeStyle& style) override
        {
            if (path_.size() < 2) return;
            glLineWidth(std::max(1.f, style.width));
            draw_arrays(path_closed_ ? GL_LINE_LOOP : GL_LINE_STRIP, path_, style.color);
            glLineWidth(1.f);
        }

        void cmd_shadow(const ShadowStyle&) override {}

        void cmd_fill_round_rect(float x, float y, float w, float h, float radius, const FillStyle& style) override
        {
            build_round_rect(x, y, w, h, radius);
            cmd_fill(style);
        }

        void cmd_stroke_round_rect(float x, float y, float w, float h, float radius, const StrokeStyle& style) override
        {
            build_round_rect(x, y, w, h, radius);
            path_closed_ = true;
            cmd_stroke(style);
        }

        // 裁切：用 glScissor 实现轴对齐矩形裁切（圆角降级为外接矩形）
        void cmd_push_round_clip(float x, float y, float w, float h, float /*radius*/) override
        {
            // 把局部坐标经当前变换映射到屏幕像素
            const Mat3& m = transform_stack_.back();
            float sx0, sy0, sx1, sy1;
            apply(m, x, y, sx0, sy0);
            apply(m, x + w, y + h, sx1, sy1);
            int left = static_cast<int>(std::floor(std::min(sx0, sx1)));
            int top = static_cast<int>(std::floor(std::min(sy0, sy1)));
            int right = static_cast<int>(std::ceil(std::max(sx0, sx1)));
            int bottom = static_cast<int>(std::ceil(std::max(sy0, sy1)));
            // glScissor 原点在左下角，需翻转 Y
            int gl_y = static_cast<int>(height_) - bottom;
            ScissorBox box{ left, gl_y, std::max(0, right - left), std::max(0, bottom - top) };
            // 与父裁切求交
            if (!scissor_stack_.empty())
                box = intersect(scissor_stack_.back(), box);
            scissor_stack_.push_back(box);
            glEnable(GL_SCISSOR_TEST);
            glScissor(box.x, box.y, box.w, box.h);
        }

        void cmd_pop_clip() override
        {
            if (!scissor_stack_.empty())
                scissor_stack_.pop_back();
            if (scissor_stack_.empty())
                glDisable(GL_SCISSOR_TEST);
            else
            {
                const ScissorBox& b = scissor_stack_.back();
                glScissor(b.x, b.y, b.w, b.h);
            }
        }

        void cmd_blur_rect(float, float, float, float, float) override {}
        void cmd_feather_rect(float, float, float, float, float, float) override {}

        // ── 文字 ────────────────────────────────────────────────
        void cmd_text(const std::wstring& content, float x, float y,
                      float max_width, float max_height, const TextStyle& style) override
        {
            draw_text_impl(content, x, y, max_width, max_height, style);
        }

        bool cmd_measure_text(const std::wstring& content, float, float,
                              const TextStyle& style, TextMetrics& out) override
        {
            const float px = std::max(1.f, style.font_size);
            if (glyphs_ && glyphs_->glyph_ready())
            {
                std::vector<uint32_t> cps = decode_utf16(content);
                float w = 0.f;
                for (uint32_t cp : cps)
                    w += glyphs_->glyph_quad(cp, px).adv + style.letter_spacing;
                out.width = w;
                out.height = glyphs_->glyph_line_height(px);
                out.line_count = content.empty() ? 0u : 1u;
                out.line_height = out.height;
                return true;
            }
            // 无字形后端：退化估算
            out.width = static_cast<float>(content.size()) * px * 0.55f;
            out.height = px * 1.25f;
            out.line_count = content.empty() ? 0u : 1u;
            return true;
        }

        void cmd_draw_bitmap(const std::wstring&, float, float, float, float, float, float) override {}
        void cmd_draw_bitmap_bgra(const uint8_t*, int, int, int, float, float, float, float, float, float) override {}

    private:
        struct Point { float x; float y; };
        using Mat3 = std::array<float, 9>;  // 行优先 3x3 仿射
        struct ScissorBox { int x, y, w, h; };

        // 实现细节在后续片段补全（shader / 矩阵 / 几何辅助）
        #include "OtterGLESRenderer_impl.inc"

        // ── 成员 ────────────────────────────────────────────────
        GLuint program_ = 0;
        GLint  u_proj_ = -1;
        GLint  u_color_ = -1;
        GLint  a_pos_ = -1;

        // 文字着色器(带纹理采样)
        GLuint text_program_ = 0;
        GLint  t_proj_ = -1;
        GLint  t_color_ = -1;
        GLint  t_pos_ = -1;
        GLint  t_uv_ = -1;
        GLint  t_tex_ = -1;
        IGlyphProvider* glyphs_ = nullptr;

        std::array<float, 16> projection_{};   // 列优先 4x4

        unsigned int width_ = 1;
        unsigned int height_ = 1;
        bool color_key_mode_ = false;
        Color resize_clear_color_{ 0.08f, 0.08f, 0.1f, 1.f };

        std::vector<Mat3>  transform_stack_;
        std::vector<float> opacity_stack_;
        std::vector<ScissorBox> scissor_stack_;
        std::vector<Point> path_;
        bool path_closed_ = false;
        std::vector<float> vbo_scratch_;       // 顶点暂存（避免每帧分配）
        std::vector<float> text_scratch_;      // 文字顶点暂存(x,y,u,v)
    };
}
