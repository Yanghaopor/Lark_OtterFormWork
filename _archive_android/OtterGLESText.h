#pragma once

// ============================================================
//  OtterGLESText.h —— 安卓 ES2 文字渲染(stb_truetype + 字形图集)
// ============================================================
// 为 OtterGLESRenderer 提供文字栅格化与字形纹理图集。
//
// 原理：
//   1. 用 stb_truetype 加载 TTF/TTC 字体文件(优先安卓自带中文字体)。
//   2. 每个 (codepoint, 像素字号) 按需栅格化为 8-bit alpha 位图。
//   3. 位图装入一张动态增长的 GL 纹理图集(GL_ALPHA / GL_LUMINANCE_ALPHA),
//      行排布(shelf packing),记录每个字形的 UV 与度量。
//   4. 缓存 Glyph，避免重复栅格化。
//
// 字体来源(安卓系统路径,按优先级)：
//   /system/fonts/NotoSansCJK-Regular.ttc   (中文,新系统)
//   /system/fonts/NotoSansSC-Regular.otf
//   /system/fonts/DroidSansFallback.ttf     (中文回退,老系统)
//   /system/fonts/Roboto-Regular.ttf        (数字英文兜底)
//
// 仅依赖 GLES2 + stb_truetype,无其它第三方库。
// ============================================================

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <GLES2/gl2.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace Otter
{
    // 单个字形在图集中的信息
    struct GlyphInfo
    {
        float u0, v0, u1, v1;     // 图集 UV
        float width, height;      // 位图像素尺寸
        float bearing_x, bearing_y; // 左/上承距(相对 baseline/pen)
        float advance;            // 笔进(像素)
        bool  valid = false;
    };

    class GLESFontAtlas
    {
    public:
        GLESFontAtlas() = default;
        ~GLESFontAtlas() { destroy(); }

        GLESFontAtlas(const GLESFontAtlas&) = delete;
        GLESFontAtlas& operator=(const GLESFontAtlas&) = delete;

        // 加载字体文件(失败返回 false)。可多次尝试不同路径。
        bool load_from_file(const char* path)
        {
            FILE* f = std::fopen(path, "rb");
            if (!f) return false;
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            if (sz <= 0) { std::fclose(f); return false; }
            font_data_.resize(static_cast<size_t>(sz));
            size_t rd = std::fread(font_data_.data(), 1, static_cast<size_t>(sz), f);
            std::fclose(f);
            if (rd != static_cast<size_t>(sz)) { font_data_.clear(); return false; }

            // TTC 取第 0 个 face
            int offset = stbtt_GetFontOffsetForIndex(font_data_.data(), 0);
            if (offset < 0) { font_data_.clear(); return false; }
            if (!stbtt_InitFont(&font_, font_data_.data(), offset))
            {
                font_data_.clear();
                return false;
            }
            loaded_ = true;
            return true;
        }

        // 依次尝试安卓系统字体路径，加载第一个成功的。
        bool load_android_default()
        {
            static const char* kPaths[] = {
                "/system/fonts/NotoSansCJK-Regular.ttc",
                "/system/fonts/NotoSansSC-Regular.otf",
                "/system/fonts/NotoSerifCJK-Regular.ttc",
                "/system/fonts/DroidSansFallback.ttf",
                "/system/fonts/DroidSansFallbackFull.ttf",
                "/system/fonts/Roboto-Regular.ttf",
            };
            for (const char* p : kPaths)
                if (load_from_file(p))
                    return true;
            return false;
        }

        bool loaded() const { return loaded_; }

        // 实现细节(图集/栅格化/查询)在 .inc 中
        #include "OtterGLESText_impl.inc"

    private:
        std::vector<uint8_t> font_data_;
        stbtt_fontinfo font_{};
        bool loaded_ = false;

        // 纹理图集
        GLuint texture_ = 0;
        int atlas_w_ = 512;
        int atlas_h_ = 512;
        std::vector<uint8_t> atlas_pixels_;  // GL_ALPHA，单通道
        int shelf_x_ = 1;       // 当前行已用宽度(留 1px 边)
        int shelf_y_ = 1;       // 当前行顶部 y
        int shelf_h_ = 0;       // 当前行高度
        bool atlas_dirty_ = false;

        // 字形缓存：key = codepoint * 1000 + 量化字号
        std::unordered_map<uint64_t, GlyphInfo> glyphs_;
    };
}
