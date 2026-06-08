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

    for header in sorted(ROOT.glob("Otter*.h")):
        add(header, ".")

    for name in ("app", "platform", "locales", "packages", "lib"):
        add(ROOT / name, name)

    for pattern in ("*.dll", "*.pak", "*.dat", "*.json", "*.bin"):
        for file_path in sorted(ROOT.glob(pattern)):
            add(file_path, ".")

    for name in ("packages.config", "README_STANDALONE.md", "LICENSE_APACHE_2_0.txt", "UPDATE_v1.0.1.md", "UPDATE_v1.0.2.md", "接口.md"):
        add(ROOT / name, ".")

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
