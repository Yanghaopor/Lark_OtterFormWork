// ============================================================
//  OtterGLESText_impl.inc —— GLESFontAtlas 的实现(嵌入 public 区)
// ============================================================
// 内容：GL 纹理图集创建/上传、字形按需栅格化与 shelf 装箱、
//       字形查询(get_glyph)、字体度量(scale/行高)、字符串宽度测量。
// ============================================================

public:
    GLuint texture() const { return texture_; }
    int atlas_width()  const { return atlas_w_; }
    int atlas_height() const { return atlas_h_; }

    // 按像素字号返回缩放比例(stbtt)
    float scale_for_pixels(float pixel_height) const
    {
        return stbtt_ScaleForPixelHeight(&font_, pixel_height);
    }

    // 行高(ascent - descent + line_gap)，像素
    float line_height(float pixel_height) const
    {
        int ascent = 0, descent = 0, line_gap = 0;
        stbtt_GetFontVMetrics(&font_, &ascent, &descent, &line_gap);
        const float s = scale_for_pixels(pixel_height);
        return (static_cast<float>(ascent - descent + line_gap)) * s;
    }

    // ascent(baseline 以上高度)，像素 —— 绘制时把 pen y 下移此值即得 baseline
    float ascent_px(float pixel_height) const
    {
        int ascent = 0, descent = 0, line_gap = 0;
        stbtt_GetFontVMetrics(&font_, &ascent, &descent, &line_gap);
        return static_cast<float>(ascent) * scale_for_pixels(pixel_height);
    }

    // 获取字形(按需栅格化并装入图集)。pixel_height 为目标像素字号。
    const GlyphInfo& get_glyph(uint32_t codepoint, float pixel_height)
    {
        const int size_q = static_cast<int>(pixel_height + 0.5f);
        const uint64_t key = (static_cast<uint64_t>(codepoint) << 20)
                           | static_cast<uint64_t>(size_q & 0xFFFFF);
        auto it = glyphs_.find(key);
        if (it != glyphs_.end())
            return it->second;

        GlyphInfo g;
        ensure_atlas();

        const float scale = scale_for_pixels(pixel_height);
        int gw = 0, gh = 0, xoff = 0, yoff = 0;
        unsigned char* bmp = stbtt_GetCodepointBitmap(
            &font_, scale, scale, static_cast<int>(codepoint), &gw, &gh, &xoff, &yoff);

        int advance = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font_, static_cast<int>(codepoint), &advance, &lsb);
        g.advance   = static_cast<float>(advance) * scale;
        g.bearing_x = static_cast<float>(xoff);
        g.bearing_y = static_cast<float>(yoff);   // 相对 baseline 的上偏移(通常为负)
        g.width  = static_cast<float>(gw);
        g.height = static_cast<float>(gh);

        if (bmp && gw > 0 && gh > 0)
        {
            // 装箱(留 1px 间隔)
            if (shelf_x_ + gw + 1 > atlas_w_)
            {
                shelf_x_ = 1;
                shelf_y_ += shelf_h_ + 1;
                shelf_h_ = 0;
            }
            if (shelf_y_ + gh + 1 > atlas_h_)
            {
                // 图集满 —— 简化策略：清空重排(实际很少触发，月历字形有限)
                reset_atlas();
            }
            const int px = shelf_x_;
            const int py = shelf_y_;
            for (int row = 0; row < gh; ++row)
            {
                const uint8_t* srow = bmp + row * gw;
                uint8_t* drow = atlas_pixels_.data() + (py + row) * atlas_w_ + px;
                for (int col = 0; col < gw; ++col)
                    drow[col] = srow[col];
            }
            shelf_x_ += gw + 1;
            if (gh > shelf_h_) shelf_h_ = gh;
            atlas_dirty_ = true;

            g.u0 = static_cast<float>(px) / atlas_w_;
            g.v0 = static_cast<float>(py) / atlas_h_;
            g.u1 = static_cast<float>(px + gw) / atlas_w_;
            g.v1 = static_cast<float>(py + gh) / atlas_h_;
        }
        g.valid = true;
        if (bmp) stbtt_FreeBitmap(bmp, nullptr);

        auto res = glyphs_.emplace(key, g);
        return res.first->second;
    }

    // 把脏图集上传到 GL 纹理(每帧绘制文字前调用一次)
    void flush_atlas()
    {
        if (!atlas_dirty_ || texture_ == 0)
            return;
        glBindTexture(GL_TEXTURE_2D, texture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, atlas_w_, atlas_h_, 0,
                     GL_ALPHA, GL_UNSIGNED_BYTE, atlas_pixels_.data());
        atlas_dirty_ = false;
    }

    // 测量一段 UTF-32 文本的像素宽度(单行，含字偶距简化为 advance 累加)
    float measure_width(const std::vector<uint32_t>& cps, float pixel_height)
    {
        float w = 0.f;
        for (uint32_t cp : cps)
            w += get_glyph(cp, pixel_height).advance;
        return w;
    }

private:
    void ensure_atlas()
    {
        if (texture_ != 0)
            return;
        atlas_pixels_.assign(static_cast<size_t>(atlas_w_) * atlas_h_, 0u);
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, atlas_w_, atlas_h_, 0,
                     GL_ALPHA, GL_UNSIGNED_BYTE, atlas_pixels_.data());
        shelf_x_ = 1; shelf_y_ = 1; shelf_h_ = 0;
    }

    void reset_atlas()
    {
        std::fill(atlas_pixels_.begin(), atlas_pixels_.end(), 0u);
        glyphs_.clear();
        shelf_x_ = 1; shelf_y_ = 1; shelf_h_ = 0;
        atlas_dirty_ = true;
    }

    void destroy()
    {
        if (texture_)
        {
            glDeleteTextures(1, &texture_);
            texture_ = 0;
        }
    }
