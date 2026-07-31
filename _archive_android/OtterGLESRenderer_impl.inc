// ============================================================
//  OtterGLESRenderer_impl.inc —— GLESRenderContext 的私有实现
// ============================================================
// 本文件通过 #include 嵌入 GLESRenderContext 类的 private 区域，
// 拆分仅为控制单文件体积，不构成独立编译单元。
// 内容：shader 编译 / 程序管理、3x3 仿射矩阵运算、投影构建、
//       几何辅助（圆角矩形）、统一的 draw_arrays 上传绘制。
// ============================================================

// ── shader 源码（ES 2.0，#version 100）──────────────────────
static const char* vertex_src()
{
    return
        "attribute vec2 a_pos;\n"
        "uniform mat4 u_proj;\n"
        "void main(){\n"
        "  gl_Position = u_proj * vec4(a_pos, 0.0, 1.0);\n"
        "}\n";
}

static const char* fragment_src()
{
    return
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "void main(){\n"
        "  gl_FragColor = u_color;\n"
        "}\n";
}

static GLuint compile_shader(GLenum type, const char* src)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = GL_FALSE;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE)
    {
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

void ensure_program()
{
    if (program_ != 0)
        return;
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vertex_src());
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fragment_src());
    if (!vs || !fs)
    {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glBindAttribLocation(program_, 0, "a_pos");
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        glDeleteProgram(program_);
        program_ = 0;
        return;
    }
    a_pos_  = glGetAttribLocation(program_, "a_pos");
    u_proj_ = glGetUniformLocation(program_, "u_proj");
    u_color_ = glGetUniformLocation(program_, "u_color");

    ensure_text_program();
}

// ── 文字着色器(顶点带 UV，片元用 alpha 纹理 × 颜色)──────────
static const char* text_vertex_src()
{
    return
        "attribute vec2 a_pos;\n"
        "attribute vec2 a_uv;\n"
        "uniform mat4 u_proj;\n"
        "varying vec2 v_uv;\n"
        "void main(){\n"
        "  v_uv = a_uv;\n"
        "  gl_Position = u_proj * vec4(a_pos, 0.0, 1.0);\n"
        "}\n";
}

static const char* text_fragment_src()
{
    return
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "uniform sampler2D u_tex;\n"
        "varying vec2 v_uv;\n"
        "void main(){\n"
        "  float a = texture2D(u_tex, v_uv).a;\n"
        "  gl_FragColor = vec4(u_color.rgb, u_color.a * a);\n"
        "}\n";
}

void ensure_text_program()
{
    if (text_program_ != 0)
        return;
    GLuint vs = compile_shader(GL_VERTEX_SHADER, text_vertex_src());
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, text_fragment_src());
    if (!vs || !fs)
    {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return;
    }
    text_program_ = glCreateProgram();
    glAttachShader(text_program_, vs);
    glAttachShader(text_program_, fs);
    glBindAttribLocation(text_program_, 0, "a_pos");
    glBindAttribLocation(text_program_, 1, "a_uv");
    glLinkProgram(text_program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(text_program_, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        glDeleteProgram(text_program_);
        text_program_ = 0;
        return;
    }
    t_pos_   = glGetAttribLocation(text_program_, "a_pos");
    t_uv_    = glGetAttribLocation(text_program_, "a_uv");
    t_proj_  = glGetUniformLocation(text_program_, "u_proj");
    t_color_ = glGetUniformLocation(text_program_, "u_color");
    t_tex_   = glGetUniformLocation(text_program_, "u_tex");
}

void destroy_gl()
{
    if (program_)
    {
        glDeleteProgram(program_);
        program_ = 0;
    }
    if (text_program_)
    {
        glDeleteProgram(text_program_);
        text_program_ = 0;
    }
}

// ── 投影：左上原点、Y 向下 → NDC。列优先 4x4 ────────────────
void build_projection()
{
    const float w = static_cast<float>(width_);
    const float h = static_cast<float>(height_);
    // x: [0,w] → [-1,1]; y: [0,h] → [1,-1]（翻转）
    projection_ = {
        2.f / w, 0.f,      0.f, 0.f,
        0.f,     -2.f / h, 0.f, 0.f,
        0.f,     0.f,      1.f, 0.f,
        -1.f,    1.f,      0.f, 1.f,
    };
}

// ── 3x3 仿射矩阵（行优先）─────────────────────────────────
static Mat3 identity()
{
    return { 1,0,0, 0,1,0, 0,0,1 };
}

static Mat3 translate(float tx, float ty)
{
    return { 1,0,tx, 0,1,ty, 0,0,1 };
}

static Mat3 scale(float sx, float sy)
{
    return { sx,0,0, 0,sy,0, 0,0,1 };
}

static Mat3 rotate(float rad)
{
    const float c = std::cos(rad), s = std::sin(rad);
    return { c,-s,0, s,c,0, 0,0,1 };
}

// a * b（行优先）
static Mat3 mul(const Mat3& a, const Mat3& b)
{
    Mat3 r{};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            r[row*3+col] = a[row*3+0]*b[0*3+col]
                         + a[row*3+1]*b[1*3+col]
                         + a[row*3+2]*b[2*3+col];
    return r;
}

// 用矩阵把点 (x,y) 变换到 (ox,oy)
static void apply(const Mat3& m, float x, float y, float& ox, float& oy)
{
    ox = m[0]*x + m[1]*y + m[2];
    oy = m[3]*x + m[4]*y + m[5];
}

// ── 圆角矩形几何（与可移植渲染器一致）──────────────────────
void build_round_rect(float x, float y, float w, float h, float radius)
{
    path_.clear();
    radius = std::clamp(radius, 0.f, std::min(w, h) * .5f);
    if (radius <= 0.f)
    {
        path_ = { {x,y}, {x+w,y}, {x+w,y+h}, {x,y+h} };
        path_closed_ = true;
        return;
    }
    append_arc(x + w - radius, y + radius,     radius, -1.5707963f, 0.f);
    append_arc(x + w - radius, y + h - radius, radius, 0.f,         1.5707963f);
    append_arc(x + radius,     y + h - radius, radius, 1.5707963f,  3.1415926f);
    append_arc(x + radius,     y + radius,     radius, 3.1415926f,  4.712389f);
    path_closed_ = true;
}

void append_arc(float cx, float cy, float radius, float a0, float a1)
{
    for (int i = 0; i <= 8; ++i)
    {
        const float t = static_cast<float>(i) / 8.f;
        const float a = a0 + (a1 - a0) * t;
        path_.push_back({ cx + std::cos(a) * radius, cy + std::sin(a) * radius });
    }
}

static ScissorBox intersect(const ScissorBox& a, const ScissorBox& b)
{
    int x0 = std::max(a.x, b.x);
    int y0 = std::max(a.y, b.y);
    int x1 = std::min(a.x + a.w, b.x + b.w);
    int y1 = std::min(a.y + a.h, b.y + b.h);
    return { x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0) };
}

// ── 统一绘制：把路径点经当前变换写入暂存缓冲，shader 绘制 ──
void draw_arrays(GLenum mode, const std::vector<Point>& pts, const Color& color)
{
    if (program_ == 0 || pts.empty())
        return;
    const Mat3& m = transform_stack_.back();
    vbo_scratch_.clear();
    vbo_scratch_.reserve(pts.size() * 2);
    for (const Point& p : pts)
    {
        float ox, oy;
        apply(m, p.x, p.y, ox, oy);
        vbo_scratch_.push_back(ox);
        vbo_scratch_.push_back(oy);
    }

    const float opacity = opacity_stack_.empty() ? 1.f : opacity_stack_.back();
    glUniform4f(u_color_, color.r, color.g, color.b, color.a * opacity);

    glEnableVertexAttribArray(static_cast<GLuint>(a_pos_));
    glVertexAttribPointer(static_cast<GLuint>(a_pos_), 2, GL_FLOAT, GL_FALSE, 0, vbo_scratch_.data());
    glDrawArrays(mode, 0, static_cast<GLsizei>(pts.size()));
    glDisableVertexAttribArray(static_cast<GLuint>(a_pos_));
}

// ── UTF-16(wstring) → UTF-32 codepoints ─────────────────────
static std::vector<uint32_t> decode_utf16(const std::wstring& s)
{
    std::vector<uint32_t> out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        uint32_t c = static_cast<uint16_t>(s[i]);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size())
        {
            uint32_t lo = static_cast<uint16_t>(s[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF)
            {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        out.push_back(c);
    }
    return out;
}

// ── 文字绘制：逐字形纹理四边形，批量上传 ────────────────────
void draw_text_impl(const std::wstring& content, float x, float y,
                    float max_width, float max_height, const TextStyle& style)
{
    if (!glyphs_ || !glyphs_->glyph_ready() || text_program_ == 0 || content.empty())
        return;

    const float px = std::max(1.f, style.font_size);
    std::vector<uint32_t> cps = decode_utf16(content);

    // 行宽(用于水平对齐)
    float line_w = 0.f;
    for (uint32_t cp : cps)
        line_w += glyphs_->glyph_quad(cp, px).adv + style.letter_spacing;

    // 水平对齐起点
    float pen_x = x;
    if (max_width > 0.f)
    {
        if (style.h_align == TextStyle::HAlign::Center)
            pen_x = x + (max_width - line_w) * 0.5f;
        else if (style.h_align == TextStyle::HAlign::Right)
            pen_x = x + (max_width - line_w);
    }

    // 垂直对齐：baseline = 顶部 + ascent，再按 valign 偏移
    const float ascent = glyphs_->glyph_ascent(px);
    const float lh = glyphs_->glyph_line_height(px);
    float pen_y = y + ascent;
    if (max_height > 0.f)
    {
        if (style.v_align == TextStyle::VAlign::Middle)
            pen_y = y + (max_height - lh) * 0.5f + ascent;
        else if (style.v_align == TextStyle::VAlign::Bottom)
            pen_y = y + (max_height - lh) + ascent;
    }

    // 上传图集脏数据
    glyphs_->glyph_flush_atlas();

    // 组装顶点：每字形 2 三角形 = 6 顶点，每顶点 (x,y,u,v)
    const Mat3& m = transform_stack_.back();
    text_scratch_.clear();
    for (uint32_t cp : cps)
    {
        IGlyphProvider::Quad q = glyphs_->glyph_quad(cp, px);
        if (q.found && q.w > 0.f && q.h > 0.f)
        {
            // 字形局部矩形(相对 pen 的 baseline)
            const float gx0 = pen_x + q.bx;
            const float gy0 = pen_y + q.by;   // by 通常为负(baseline 之上)
            const float gx1 = gx0 + q.w;
            const float gy1 = gy0 + q.h;

            float ax, ay, bx, by_, cx, cy, dx, dy;
            apply(m, gx0, gy0, ax, ay);
            apply(m, gx1, gy0, bx, by_);
            apply(m, gx1, gy1, cx, cy);
            apply(m, gx0, gy1, dx, dy);

            auto push = [&](float vx, float vy, float u, float v) {
                text_scratch_.push_back(vx); text_scratch_.push_back(vy);
                text_scratch_.push_back(u);  text_scratch_.push_back(v);
            };
            // 三角形 1: 左上,右上,右下
            push(ax, ay, q.u0, q.v0);
            push(bx, by_, q.u1, q.v0);
            push(cx, cy, q.u1, q.v1);
            // 三角形 2: 左上,右下,左下
            push(ax, ay, q.u0, q.v0);
            push(cx, cy, q.u1, q.v1);
            push(dx, dy, q.u0, q.v1);
        }
        pen_x += q.adv + style.letter_spacing;
    }

    if (text_scratch_.empty())
        return;

    const float opacity = opacity_stack_.empty() ? 1.f : opacity_stack_.back();
    const Color& c = style.color;

    glUseProgram(text_program_);
    glUniformMatrix4fv(t_proj_, 1, GL_FALSE, projection_.data());
    glUniform4f(t_color_, c.r, c.g, c.b, c.a * opacity);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, glyphs_->glyph_texture());
    glUniform1i(t_tex_, 0);

    const GLsizei stride = 4 * sizeof(float);
    const float* base = text_scratch_.data();
    glEnableVertexAttribArray(static_cast<GLuint>(t_pos_));
    glVertexAttribPointer(static_cast<GLuint>(t_pos_), 2, GL_FLOAT, GL_FALSE, stride, base);
    glEnableVertexAttribArray(static_cast<GLuint>(t_uv_));
    glVertexAttribPointer(static_cast<GLuint>(t_uv_), 2, GL_FLOAT, GL_FALSE, stride, base + 2);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(text_scratch_.size() / 4));
    glDisableVertexAttribArray(static_cast<GLuint>(t_pos_));
    glDisableVertexAttribArray(static_cast<GLuint>(t_uv_));

    // 恢复主着色器(后续 fill/stroke 依赖它已绑定)
    glUseProgram(program_);
    glUniformMatrix4fv(u_proj_, 1, GL_FALSE, projection_.data());
}
