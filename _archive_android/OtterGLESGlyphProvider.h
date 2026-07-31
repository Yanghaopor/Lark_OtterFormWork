#pragma once

// ============================================================
//  OtterGLESGlyphProvider.h —— 把 GLESFontAtlas 适配为 IGlyphProvider
// ============================================================
// 渲染器(OtterGLESRenderer.h)通过抽象接口 IGlyphProvider 使用文字后端，
// 不直接依赖 stb_truetype。本适配器在安卓侧把 GLESFontAtlas 包装成该接口，
// 由 AndroidWindowBackend 创建并注入渲染器。
// ============================================================

#include "OtterGLESRenderer.h"
#include "OtterGLESText.h"

namespace Otter
{
    class GLESGlyphProvider : public IGlyphProvider
    {
    public:
        // 加载安卓系统字体(含中文)。返回是否成功。
        bool init()
        {
            return atlas_.load_android_default();
        }

        bool glyph_ready() const override { return atlas_.loaded(); }
        unsigned int glyph_texture() const override { return atlas_.texture(); }
        void glyph_flush_atlas() override { atlas_.flush_atlas(); }
        float glyph_ascent(float px) override { return atlas_.ascent_px(px); }
        float glyph_line_height(float px) override { return atlas_.line_height(px); }

        Quad glyph_quad(uint32_t codepoint, float px) override
        {
            const GlyphInfo& g = atlas_.get_glyph(codepoint, px);
            Quad q;
            q.u0 = g.u0; q.v0 = g.v0; q.u1 = g.u1; q.v1 = g.v1;
            q.w = g.width; q.h = g.height;
            q.bx = g.bearing_x; q.by = g.bearing_y;
            q.adv = g.advance;
            q.found = g.valid && g.width > 0.f;
            return q;
        }

    private:
        GLESFontAtlas atlas_;
    };
}
