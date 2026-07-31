#!/usr/bin/env python3
"""Build OtterFrameworkInstaller.exe with PyInstaller."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parent
EXE_NAME = "OtterFrameworkInstaller"


def add_data_args() -> list[str]:
    args: list[str] = []

    def add(src: Path, dst: str) -> None:
        if src.exists():
            args.extend(["--add-data", f"{src};{dst}"])

    # 框架头文件
    for header in sorted(ROOT.glob("Otter*.h")):
        add(header, ".")

    # 目录资源：源码组件、平台后端、CEF 运行时本地化、第三方包、预编译库、
    # 新增：示例(examples)、测试(tests)、AI 技能(.claude/skills)、文档(docs)
    for name in ("app", "platform", "locales", "packages", "lib",
                 "examples", "tests", "docs"):
        add(ROOT / name, name)

    # AI 技能目录（教 AI 使用框架）——保留 .claude/skills 层级
    add(ROOT / ".claude" / "skills", ".claude/skills")

    # 运行时二进制（CEF/GPU/ICU 等）
    for pattern in ("*.dll", "*.pak", "*.dat", "*.json", "*.bin"):
        for file_path in sorted(ROOT.glob(pattern)):
            add(file_path, ".")

    # 固定文档
    for name in ("packages.config", "README_STANDALONE.md",
                 "LICENSE_APACHE_2_0.txt", "接口.md"):
        add(ROOT / name, ".")

    # 所有版本更新日志（自动收集，不再硬编码版本号，避免遗漏 v1.0.3+）
    for update_doc in sorted(ROOT.glob("UPDATE_v*.md")):
        add(update_doc, ".")

    # 构建脚本（供用户在目标机自行编译示例 / CEF 目标）
    for script in ("build_cef_bilibili.py", "build_otter_chrome_libs.py",
                   "deploy_otter_framework.py"):
        add(ROOT / script, ".")

    return args


def ensure_pyinstaller() -> None:
    result = subprocess.run([sys.executable, "-m", "PyInstaller", "--version"], capture_output=True, text=True)
    if result.returncode == 0:
        return
    raise SystemExit(
        "PyInstaller is not installed. Install it first:\n"
        f"  {sys.executable} -m pip install --user pyinstaller"
    )


def main() -> int:
    ensure_pyinstaller()
    command = [
        sys.executable,
        "-m",
        "PyInstaller",
        "--noconfirm",
        "--clean",
        "--onefile",
        "--windowed",
        "--name",
        EXE_NAME,
        "--collect-submodules",
        "tkinter",
        *add_data_args(),
        str(ROOT / "installer_gui.py"),
    ]
    print("Building installer exe...")
    subprocess.run(command, cwd=ROOT, check=True)
    print(f"Done: {ROOT / 'dist' / (EXE_NAME + '.exe')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
