#!/usr/bin/env python3
"""Build OtterChromeNode static libraries for x64 and Win32."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parent
VSDEV = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat")
WEBVIEW2_INCLUDE = ROOT / "packages" / "Microsoft.Web.WebView2.1.0.3800.47" / "build" / "native" / "include"
SOURCE = ROOT / "app" / "OtterChromeNode.cpp"
OUT_ROOT = ROOT / "lib"


def run_build(arch: str, host_arch: str, debug: bool) -> None:
    platform = "x64" if arch == "x64" else "x86"
    config = "Debug" if debug else "Release"
    lib_name = "OtterChromeNode_d.lib" if debug else "OtterChromeNode.lib"
    out_dir = OUT_ROOT / platform
    obj_dir = ROOT / "build" / "otterchrome" / platform / config
    obj_dir.mkdir(parents=True, exist_ok=True)
    out_dir.mkdir(parents=True, exist_ok=True)

    cl_flags = [
        "/nologo",
        "/utf-8",
        "/std:c++20",
        "/EHsc",
        "/c",
        "/MDd" if debug else "/MD",
        "/DUNICODE",
        "/D_UNICODE",
        "/DWIN32",
        "/D_WINDOWS",
        "/DNOMINMAX",
        "/DOTTER_USE_WEBVIEW2",
        "/DOTTER_CHROME_NO_AUTOLINK",
        f"/I\"{ROOT}\"",
        f"/I\"{WEBVIEW2_INCLUDE}\"",
        f"/Fo\"{obj_dir / 'OtterChromeNode.obj'}\"",
        f"/Fd\"{obj_dir}\\OtterChromeNode.pdb\"",
        f"\"{SOURCE}\"",
    ]

    script = "\n".join(
        [
            "@echo off",
            f"call \"{VSDEV}\" -arch={arch} -host_arch={host_arch}",
            "if errorlevel 1 exit /b %errorlevel%",
            f"cl {' '.join(cl_flags)}",
            "if errorlevel 1 exit /b %errorlevel%",
            f"lib /nologo /OUT:\"{out_dir / lib_name}\" \"{obj_dir / 'OtterChromeNode.obj'}\"",
            "if errorlevel 1 exit /b %errorlevel%",
        ]
    )
    cmd_file = obj_dir / "build.cmd"
    cmd_file.write_text(script, encoding="utf-8")
    print(f"Building {platform} {config} -> {out_dir / lib_name}")
    subprocess.run(["cmd", "/d", "/c", str(cmd_file)], cwd=ROOT, check=True)


def main() -> int:
    if not VSDEV.exists():
        raise SystemExit(f"VsDevCmd not found: {VSDEV}")

    for arch, host_arch in (("x64", "x64"), ("x86", "x64")):
        for debug in (True, False):
            run_build(arch, host_arch, debug)

    print("Done.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
