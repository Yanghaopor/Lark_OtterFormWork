# ============================================================
#  CMakeLists.txt —— Otter 框架安卓 native 库构建
# ============================================================
# 由 Gradle 的 externalNativeBuild 调用。编译 android_main.cpp +
# native_app_glue,链接 EGL / GLESv2 / android / log，产出
# libotter_app.so（被 NativeActivity 加载）。
# ============================================================

cmake_minimum_required(VERSION 3.22.1)
project(otter_app LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 框架头文件根目录（android/ 的上两级 = 仓库根）
get_filename_component(OTTER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

# ── native_app_glue（NDK 自带，提供 android_main 桥接）──────
add_library(native_app_glue STATIC
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
target_include_directories(native_app_glue PUBLIC
    ${ANDROID_NDK}/sources/android/native_app_glue)

# ── 应用 native 库 ──────────────────────────────────────────
add_library(otter_app SHARED
    android_main.cpp)

target_include_directories(otter_app PRIVATE
    ${OTTER_ROOT}
    ${ANDROID_NDK}/sources/android/native_app_glue)

# 确保 native_app_glue 的 android_main 不被链接器丢弃
set_target_properties(otter_app PROPERTIES
    LINK_FLAGS "-u ANativeActivity_onCreate")

target_link_libraries(otter_app
    native_app_glue
    EGL
    GLESv2
    android
    log)
