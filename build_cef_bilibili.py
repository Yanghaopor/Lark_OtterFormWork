#!/usr/bin/env python3
# ============================================================
#  build_cef_bilibili.py —— 编译 examples/cef_bilibili.cpp 为可运行 exe
#
#  为什么要用 MSVC（cl）而不是 g++：
#    CEF 的 libcef.lib / libcef_dll_wrapper.lib 是 VS2022（MSVC ABI）编译的，
#    MinGW g++ 的 C++ ABI 与之不兼容，无法链接。必须用 cl + VsDevCmd。
#
#  产物：cef_bilibili.exe（放在仓库根目录，与 libcef.dll 等运行时同目录）。
#
#  用法：python build_cef_bilibili.py
# ============================================================

from __future__ import annotations
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent
VSDEV = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat")

CEF_ROOT = ROOT / "packages" / "cef.sdk.146.0.10" / "CEF"
CEF_INC  = CEF_ROOT / "include"
CEF_LIB  = CEF_ROOT / "x64" / "release"                 # libcef.lib
CEF_WRAP = CEF_ROOT / "x64" / "release" / "VS2022"      # libcef_dll_wrapper.lib

SRC_EXAMPLE = ROOT / "examples" / "cef_bilibili.cpp"
SRC_NODE    = ROOT / "app" / "OtterChromeNode.cpp"
OUT_EXE     = ROOT / "cef_bilibili.exe"
OBJ_DIR     = ROOT / "build" / "cef_bilibili"


def main() -> int:
    if not VSDEV.exists():
        raise SystemExit(f"VsDevCmd 未找到（请按实际 VS 安装路径修改 VSDEV）: {VSDEV}")
    if not (CEF_LIB / "libcef.lib").exists():
        raise SystemExit(f"libcef.lib 未找到: {CEF_LIB}")

    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    # 编译开关：与 build_otter_chrome_libs.py 对齐（C++20 / UTF-8 / Unicode / NOMINMAX）。
    # 关闭自动链接（OTTER_CHROME_NO_AUTOLINK），改为本脚本显式 /link 指定 CEF 库，
    # 因为 OtterChromeNode.h 的 #pragma comment 默认找的是 lib/ 下的静态库名。
    cl_flags = [
        "/nologo", "/utf-8", "/std:c++20", "/EHsc", "/MD",
        "/DUNICODE", "/D_UNICODE", "/DWIN32", "/D_WINDOWS", "/DNOMINMAX",
        "/DOTTER_CHROME_NO_AUTOLINK",
        f'/I"{ROOT}"',
        f'/I"{CEF_INC}"',
        f'/I"{CEF_ROOT}"',
        f'/Fo"{OBJ_DIR}\\\\"',
        f'/Fd"{OBJ_DIR}\\cef_bilibili.pdb"',
        f'"{SRC_EXAMPLE}"',
        f'"{SRC_NODE}"',
    ]

    # 链接：CEF + Windows GUI + D3D/DXGI（共享纹理）+ WinHTTP（图片下载）。
    link_flags = [
        "/link", "/SUBSYSTEM:WINDOWS",
        f'/OUT:"{OUT_EXE}"',
        f'/LIBPATH:"{CEF_LIB}"',
        f'/LIBPATH:"{CEF_WRAP}"',
        "libcef.lib", "libcef_dll_wrapper.lib",
        "d3d11.lib", "dxgi.lib", "user32.lib", "ole32.lib", "oleaut32.lib",
        "shell32.lib", "gdi32.lib", "winhttp.lib", "d2d1.lib", "dwrite.lib",
        "windowscodecs.lib", "dwmapi.lib", "imm32.lib", "opengl32.lib",
    ]

    script = "\n".join([
        "@echo off",
        f'call "{VSDEV}" -arch=x64 -host_arch=x64',
        "if errorlevel 1 exit /b %errorlevel%",
        f"cl {' '.join(cl_flags)} {' '.join(link_flags)}",
        "if errorlevel 1 exit /b %errorlevel%",
    ])
    cmd_file = OBJ_DIR / "build.cmd"
    cmd_file.write_text(script, encoding="utf-8")

    print(f"编译 -> {OUT_EXE}")
    subprocess.run(["cmd", "/d", "/c", str(cmd_file)], cwd=ROOT, check=True)
    print("完成。运行：./cef_bilibili.exe（需与 libcef.dll / icudtl.dat / resources.pak / locales 同目录）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
