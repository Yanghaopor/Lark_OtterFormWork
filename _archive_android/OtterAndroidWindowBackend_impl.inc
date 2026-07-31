// ============================================================
//  OtterAndroidWindowBackend_impl.inc —— AndroidWindowBackend 私有实现
// ============================================================
// 通过 #include 嵌入 AndroidWindowBackend 类的 private 区域。
// 内容：EGL 初始化 / surface 创建销毁、绘制一帧、生命周期命令处理、
//       触摸输入处理、native_app_glue 回调 thunk。
// ============================================================

// ── EGL 上下文初始化（仅一次，display + context）────────────
bool init_egl()
{
    if (display_ != EGL_NO_DISPLAY)
        return true;

    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY)
        return false;
    if (!eglInitialize(display_, nullptr, nullptr))
        return false;

    const EGLint cfg_attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_BLUE_SIZE,  8,
        EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE,   8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0,
        EGL_NONE
    };
    EGLint num_configs = 0;
    if (!eglChooseConfig(display_, cfg_attribs, &config_, 1, &num_configs) || num_configs < 1)
        return false;

    const EGLint ctx_attribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctx_attribs);
    if (context_ == EGL_NO_CONTEXT)
        return false;

    return true;
}

// ── 为 ANativeWindow 创建 EGL surface 并绑定上下文 ──────────
void create_surface()
{
    if (!app_->window)
        return;
    if (!init_egl())
    {
        OTTER_LOG_ERROR("window", "init_egl failed");
        return;
    }

    // 让 ANativeWindow 的缓冲格式匹配所选 EGLConfig
    EGLint native_vis = 0;
    eglGetConfigAttrib(display_, config_, EGL_NATIVE_VISUAL_ID, &native_vis);
    ANativeWindow_setBuffersGeometry(app_->window, 0, 0, native_vis);

    surface_ = eglCreateWindowSurface(display_, config_, app_->window, nullptr);
    if (surface_ == EGL_NO_SURFACE)
    {
        OTTER_LOG_ERROR("window", "eglCreateWindowSurface failed");
        return;
    }

    if (!eglMakeCurrent(display_, surface_, surface_, context_))
    {
        OTTER_LOG_ERROR("window", "eglMakeCurrent failed");
        return;
    }

    eglSwapInterval(display_, 1);  // VSync 默认开启

    EGLint w = 0, h = 0;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &w);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &h);
    width_  = std::max(1, static_cast<int>(w));
    height_ = std::max(1, static_cast<int>(h));

    renderer_.initialize_native(app_->window,
                                static_cast<unsigned int>(width_),
                                static_cast<unsigned int>(height_));

    // 初始化文字后端(需 GL context 已 current)。仅一次。
    if (!glyphs_inited_)
    {
        if (glyphs_.init())
        {
            renderer_.set_glyph_provider(&glyphs_);
            OTTER_LOG_INFO("text", "glyph provider ready (system font loaded)");
        }
        else
        {
            OTTER_LOG_WARN("text", "no system font loaded; text will not render");
        }
        glyphs_inited_ = true;
    }
    else
    {
        // surface 重建：渲染器实例不变，重新注入即可
        renderer_.set_glyph_provider(&glyphs_);
    }

    surface_ready_ = true;
    OTTER_LOG_INFO("window", "EGL surface ready");
}

void destroy_surface()
{
    surface_ready_ = false;
    if (display_ != EGL_NO_DISPLAY && surface_ != EGL_NO_SURFACE)
    {
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(display_, surface_);
    }
    surface_ = EGL_NO_SURFACE;
}

// ── 绘制一帧 ────────────────────────────────────────────────
void draw_frame()
{
    if (!surface_ready_ || display_ == EGL_NO_DISPLAY)
        return;

    // 尺寸可能因旋转变化，重新查询
    EGLint w = 0, h = 0;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &w);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &h);
    if (w > 0 && h > 0 && (w != width_ || h != height_))
    {
        width_ = w; height_ = h;
        renderer_.resize(static_cast<unsigned int>(width_), static_cast<unsigned int>(height_));
    }

    renderer_.begin_frame(clear_color_);
    canvas_.flush(renderer_);
    if (render_cb_)
        render_cb_(renderer_);
    renderer_.end_frame();
    eglSwapBuffers(display_, surface_);
}

// ── 生命周期命令 ────────────────────────────────────────────
void handle_cmd(int32_t cmd)
{
    switch (cmd)
    {
    case APP_CMD_INIT_WINDOW:
        if (app_->window)
            create_surface();
        break;
    case APP_CMD_TERM_WINDOW:
        destroy_surface();
        break;
    case APP_CMD_GAINED_FOCUS:
        focused_ = true;
        break;
    case APP_CMD_LOST_FOCUS:
        focused_ = false;
        break;
    default:
        break;
    }
}

// ── 触摸输入 → MouseEvent ───────────────────────────────────
int32_t handle_input(AInputEvent* event)
{
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION)
        return 0;

    const int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
    const float x = AMotionEvent_getX(event, 0);
    const float y = AMotionEvent_getY(event, 0);

    MouseEvent e;
    e.x = x;
    e.y = y;

    switch (action)
    {
    case AMOTION_EVENT_ACTION_DOWN:
        e.delta_x = 0.f; e.delta_y = 0.f;
        e.left_down = true;
        touch_down_ = true;
        touch_x_ = x; touch_y_ = y;
        canvas_.dispatch_mouse_down(e);
        return 1;
    case AMOTION_EVENT_ACTION_MOVE:
        e.delta_x = x - touch_x_;
        e.delta_y = y - touch_y_;
        e.left_down = touch_down_;
        touch_x_ = x; touch_y_ = y;
        canvas_.dispatch_mouse_move(e);
        return 1;
    case AMOTION_EVENT_ACTION_UP:
    case AMOTION_EVENT_ACTION_CANCEL:
        e.left_down = false;
        touch_down_ = false;
        // 松开即视为一次点击（与 GLFW 后端策略一致）
        canvas_.dispatch_mouse_up(e, /*is_click=*/action == AMOTION_EVENT_ACTION_UP, /*is_right=*/false);
        return 1;
    default:
        return 0;
    }
}

// ── native_app_glue 回调 thunk（C 回调 → 成员函数）──────────
static void handle_cmd_thunk(struct android_app* app, int32_t cmd)
{
    auto* self = static_cast<AndroidWindowBackend*>(app->userData);
    if (self)
        self->handle_cmd(cmd);
}

static int32_t handle_input_thunk(struct android_app* app, AInputEvent* event)
{
    auto* self = static_cast<AndroidWindowBackend*>(app->userData);
    return self ? self->handle_input(event) : 0;
}
