#include "../OtterWindow.h"

#include <cstdio>
#include <functional>

namespace
{
int failures = 0;

void check(bool condition, const char* label)
{
    if (condition) return;
    std::printf("[FAIL] %s\n", label);
    ++failures;
}
}

int main()
{
    unsigned char attributes[] = {
        ATTR_INPUT,
        ATTR_TARGET_CONVERTED,
        ATTR_TARGET_NOTCONVERTED,
        ATTR_CONVERTED,
        ATTR_INPUT,
    };
    int begin = -1;
    int end = -1;
    Otter::ime_target_span_from_attributes(attributes, 5, 5, begin, end);
    check(begin == 1 && end == 3, "IME target span selects converted segment");

    unsigned char no_target[] = { ATTR_INPUT, ATTR_CONVERTED };
    Otter::ime_target_span_from_attributes(no_target, 2, 2, begin, end);
    check(begin == 0 && end == 2, "IME target span falls back to full composition");

    using Window = Otter::otterwindow;
    void (Window::*dpi_callback)(std::function<void(float)>) = &Window::on_dpi_changed;
    void (Window::*escape_callback)(std::function<bool()>) = &Window::on_escape;
    void (Window::*composition_callback)(std::function<void(const Otter::ImeComposition&)>) =
        &Window::on_ime_composition;
    void (Window::*result_callback)(std::function<void(const std::wstring&)>) =
        &Window::on_ime_result;
    void (Window::*inline_enabled_callback)(std::function<bool()>) =
        &Window::on_ime_inline_enabled;
    void (Window::*cancel_composition)() = &Window::cancel_ime_composition;
    (void)dpi_callback;
    (void)escape_callback;
    (void)composition_callback;
    (void)result_callback;
    (void)inline_enabled_callback;
    (void)cancel_composition;

    std::printf("Window IME API: %s\n", failures == 0 ? "passed" : "failed");
    return failures == 0 ? 0 : 1;
}
