#!/usr/bin/env python3
"""
Deploy Otter Framework Standalone into Visual Studio, EasyX-style.

Run as Administrator when installing into Visual Studio under Program Files:

    python deploy_otter_framework.py --yes
    python deploy_otter_framework.py --dry-run
    python deploy_otter_framework.py --uninstall --yes

The installer copies framework headers and native libraries into
VC\\Auxiliary\\VS, creates a BuildCustomizations props file, and records a
manifest so uninstall only removes files this script installed.
"""

from __future__ import annotations

import argparse
import ctypes
import json
import os
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Iterable
from xml.sax.saxutils import escape


APP_NAME = "OtterFramework"
MANIFEST_NAME = "OtterFrameworkStandalone.install.json"
PROPS_NAME = "OtterFramework.props"
USER_PROPS_TEMPLATE = "Microsoft.Cpp.{platform}.user.props"

SYSTEM_LIBS = [
    "d2d1.lib",
    "dwrite.lib",
    "windowscodecs.lib",
    "dwmapi.lib",
    "imm32.lib",
    "opengl32.lib",
    "gdi32.lib",
    "winhttp.lib",
    "ws2_32.lib",
    "user32.lib",
    "ole32.lib",
    "oleaut32.lib",
    "shell32.lib",
    "d3d11.lib",
    "dxgi.lib",
    "comctl32.lib",
    "rpcrt4.lib",
    "version.lib",
    "winmm.lib",
    "shlwapi.lib",
    "advapi32.lib",
    "crypt32.lib",
    "psapi.lib",
]

OPTIONAL_LIBS = [
    "raylibdll.lib",
    "WebView2Loader.dll.lib",
    "libcef.lib",
    "libcef_dll_wrapper.lib",
]

ROOT_RUNTIME_SUFFIXES = {".dll", ".pak", ".dat", ".json", ".bin"}
SKIP_DIRS = {".git", "__pycache__"}


@dataclass(frozen=True)
class VsInstance:
    name: str
    version: str
    path: Path

    @property
    def auxiliary_vs(self) -> Path:
        return self.path / "VC" / "Auxiliary" / "VS"

    @property
    def build_customizations(self) -> Path:
        return self.path / "VC" / "Auxiliary" / "BuildCustomizations"


class Installer:
    def __init__(
        self,
        source_root: Path,
        dry_run: bool = False,
        verbose: bool = False,
        log_fn: Callable[[str], None] | None = None,
    ) -> None:
        self.source_root = source_root.resolve()
        self.dry_run = dry_run
        self.verbose = verbose
        self.installed: list[str] = []
        self.log_fn = log_fn or print

    def validate_source(self) -> None:
        required = [
            self.source_root / "OtterWindow.h",
            self.source_root / "OtterLayer.h",
            self.source_root / "app" / "OtterBrowserBackend.h",
            self.source_root / "app" / "OtterBrowserFactory.h",
            self.source_root / "app" / "OtterChromeNode.cpp",
            self.source_root / "app" / "OtterWebView2Node.cpp",
            self.source_root / "packages" / "raylib.5.5.0" / "build" / "native" / "include" / "raylib.h",
            self.source_root / "packages" / "Microsoft.Web.WebView2.1.0.3800.47" / "build" / "native" / "include" / "WebView2.h",
        ]
        missing = [str(path) for path in required if not path.exists()]
        if missing:
            raise RuntimeError("Source folder is incomplete:\n  " + "\n  ".join(missing))

    def install_to_vs(self, vs: VsInstance) -> None:
        self.installed = []
        include_dir = vs.auxiliary_vs / "include"
        lib_dir = vs.auxiliary_vs / "lib"
        redist_dir = vs.auxiliary_vs / "redist" / APP_NAME

        self.log(f"\nInstalling to {vs.name} {vs.version}")
        self.log(f"  {vs.path}")

        self.copy_framework_headers(include_dir)
        self.copy_third_party_headers(include_dir)
        self.copy_native_libraries(lib_dir)
        self.copy_runtime_files(redist_dir)
        self.copy_docs_and_samples(redist_dir)
        self.write_props(vs, include_dir, lib_dir, redist_dir)
        self.write_user_props(vs)
        self.write_manifest(vs.auxiliary_vs / MANIFEST_NAME)

    def uninstall_from_vs(self, vs: VsInstance) -> None:
        manifest_path = vs.auxiliary_vs / MANIFEST_NAME
        self.log(f"\nUninstalling from {vs.name} {vs.version}")
        if not manifest_path.exists():
            self.log("  No Otter manifest found; skipping.")
            return

        data = json.loads(manifest_path.read_text(encoding="utf-8"))
        paths = [Path(p) for p in data.get("installed_paths", [])]
        for path in sorted(paths, key=lambda p: len(str(p)), reverse=True):
            self.remove_path(path)
        self.remove_path(manifest_path)
        self.prune_empty_dirs(vs.auxiliary_vs / "redist" / APP_NAME)
        self.prune_empty_dirs(vs.auxiliary_vs / "lib")
        self.prune_empty_dirs(vs.auxiliary_vs / "include")
        self.remove_user_props(vs)

    def copy_framework_headers(self, include_dir: Path) -> None:
        for header in self.source_root.glob("Otter*.h"):
            self.copy_file(header, include_dir / header.name)
        for dirname in ("app", "platform"):
            self.copy_tree(self.source_root / dirname, include_dir / dirname)

    def copy_third_party_headers(self, include_dir: Path) -> None:
        raylib_include = self.source_root / "packages" / "raylib.5.5.0" / "build" / "native" / "include"
        webview2_include = self.source_root / "packages" / "Microsoft.Web.WebView2.1.0.3800.47" / "build" / "native" / "include"
        cef_include = self.source_root / "packages" / "cef.sdk.146.0.10" / "CEF" / "include"
        self.copy_tree_contents(raylib_include, include_dir)
        self.copy_tree_contents(webview2_include, include_dir)
        self.copy_tree_contents(cef_include, include_dir / "include")

    def copy_native_libraries(self, lib_dir: Path) -> None:
        self.copy_lib_dir(self.source_root / "lib" / "x64", lib_dir / "x64")
        self.copy_lib_dir(self.source_root / "lib" / "x86", lib_dir / "x86")

        raylib_lib = self.source_root / "packages" / "raylib.5.5.0" / "build" / "native" / "lib"
        webview2_lib = self.source_root / "packages" / "Microsoft.Web.WebView2.1.0.3800.47" / "build" / "native"
        cef_root = self.source_root / "packages" / "cef.sdk.146.0.10" / "CEF"

        self.copy_lib_dir(raylib_lib / "x64", lib_dir / "x64")
        self.copy_lib_dir(raylib_lib / "win32", lib_dir / "x86")

        self.copy_lib_dir(webview2_lib / "x64", lib_dir / "x64")
        self.copy_lib_dir(webview2_lib / "x86", lib_dir / "x86")
        self.copy_lib_dir(webview2_lib / "arm64", lib_dir / "arm64")

        self.copy_lib_dir(cef_root / "x64" / "debug", lib_dir / "x64" / "debug")
        self.copy_lib_dir(cef_root / "x64" / "release", lib_dir / "x64" / "release")
        self.copy_lib_dir(cef_root / "x64" / "debug" / "VS2022", lib_dir / "x64" / "debug")
        self.copy_lib_dir(cef_root / "x64" / "release" / "VS2022", lib_dir / "x64" / "release")
        self.copy_lib_dir(cef_root / "win32" / "debug", lib_dir / "x86" / "debug")
        self.copy_lib_dir(cef_root / "win32" / "release", lib_dir / "x86" / "release")
        self.copy_lib_dir(cef_root / "win32" / "debug" / "VS2022", lib_dir / "x86" / "debug")
        self.copy_lib_dir(cef_root / "win32" / "release" / "VS2022", lib_dir / "x86" / "release")

    def copy_runtime_files(self, redist_dir: Path) -> None:
        x64_dir = redist_dir / "x64"
        raylib_lib = self.source_root / "packages" / "raylib.5.5.0" / "build" / "native" / "lib"
        webview2_root = self.source_root / "packages" / "Microsoft.Web.WebView2.1.0.3800.47" / "build" / "native"
        cef_root = self.source_root
        self.copy_file_if_exists(raylib_lib / "win32" / "raylib.dll", redist_dir / "x86" / "raylib.dll")
        self.copy_file_if_exists(raylib_lib / "x64" / "raylib.dll", x64_dir / "raylib.dll")
        self.copy_file_if_exists(webview2_root / "x86" / "WebView2Loader.dll", redist_dir / "x86" / "WebView2Loader.dll")
        self.copy_file_if_exists(webview2_root / "x64" / "WebView2Loader.dll", x64_dir / "WebView2Loader.dll")
        self.copy_file_if_exists(webview2_root / "arm64" / "WebView2Loader.dll", redist_dir / "arm64" / "WebView2Loader.dll")
        for pattern in ("*.dll", "*.pak", "*.dat", "*.bin", "*.json"):
            for file_path in cef_root.glob(pattern):
                self.copy_file_if_exists(file_path, x64_dir / file_path.name)
        self.copy_tree(self.source_root / "locales", x64_dir / "locales")

    def copy_docs_and_samples(self, redist_dir: Path) -> None:
        # 把示例、测试、AI 技能、文档一并部署到 redist 下，方便用户在 VS 中
        # 直接参考/编译。这些是纯源码与文档，不影响编译链路，仅作随附资料。
        samples_root = redist_dir / "samples"
        self.copy_tree(self.source_root / "examples", samples_root / "examples")
        self.copy_tree(self.source_root / "tests", samples_root / "tests")
        self.copy_tree(self.source_root / "docs", samples_root / "docs")
        # AI 技能（教 AI 使用框架）
        self.copy_tree(self.source_root / ".claude" / "skills", samples_root / "skills")
        # 文档：接口说明 + 所有版本更新日志 + 说明
        for doc in ("接口.md", "README_STANDALONE.md"):
            self.copy_file_if_exists(self.source_root / doc, samples_root / doc)
        for update_doc in self.source_root.glob("UPDATE_v*.md"):
            self.copy_file_if_exists(update_doc, samples_root / update_doc.name)

    def write_props(self, vs: VsInstance, include_dir: Path, lib_dir: Path, redist_dir: Path) -> None:
        props_path = vs.build_customizations / PROPS_NAME
        include_xml = escape(str(include_dir))
        deps_xml = escape(";".join(SYSTEM_LIBS + OPTIONAL_LIBS + ["%(AdditionalDependencies)"]))
        lib_x64 = escape(str(lib_dir / "x64"))
        lib_x86 = escape(str(lib_dir / "x86"))
        lib_arm64 = escape(str(lib_dir / "arm64"))
        lib_x64_debug = escape(str(lib_dir / "x64" / "debug"))
        lib_x64_release = escape(str(lib_dir / "x64" / "release"))
        lib_x86_debug = escape(str(lib_dir / "x86" / "debug"))
        lib_x86_release = escape(str(lib_dir / "x86" / "release"))
        redist_x64 = escape(str(redist_dir / "x64" / "**" / "*.*"))
        redist_x86 = escape(str(redist_dir / "x86" / "**" / "*.*"))
        redist_arm64 = escape(str(redist_dir / "arm64" / "**" / "*.*"))

        content = f"""<?xml version="1.0" encoding="utf-8"?>
<Project ToolsVersion="4.0" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <ItemDefinitionGroup>
    <ClCompile>
      <AdditionalIncludeDirectories>{include_xml};%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
      <PreprocessorDefinitions>OTTER_CHROME_NO_AUTOLINK;%(PreprocessorDefinitions)</PreprocessorDefinitions>
      <LanguageStandard>stdcpp20</LanguageStandard>
      <AdditionalOptions>/utf-8 %(AdditionalOptions)</AdditionalOptions>
    </ClCompile>
    <Link>
      <AdditionalDependencies>{deps_xml}</AdditionalDependencies>
    </Link>
  </ItemDefinitionGroup>
  <ItemGroup>
    <ClCompile Include="{escape(str(include_dir / 'app' / 'OtterChromeNode.cpp'))}" />
    <ClCompile Include="{escape(str(include_dir / 'app' / 'OtterWebView2Node.cpp'))}" />
  </ItemGroup>

  <ItemDefinitionGroup Condition="'$(Platform)'=='x64'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x64};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='x64' and '$(Configuration)'=='Debug'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x64_debug};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='x64' and '$(Configuration)'!='Debug'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x64_release};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='Win32'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x86};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='Win32' and '$(Configuration)'=='Debug'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x86_debug};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='Win32' and '$(Configuration)'!='Debug'">
    <Link>
      <AdditionalLibraryDirectories>{lib_x86_release};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Platform)'=='ARM64'">
    <Link>
      <AdditionalLibraryDirectories>{lib_arm64};%(AdditionalLibraryDirectories)</AdditionalLibraryDirectories>
    </Link>
  </ItemDefinitionGroup>

  <Target Name="OtterCopyRuntime" AfterTargets="Build">
    <ItemGroup Condition="'$(Platform)'=='x64'">
      <OtterRuntimeFiles Include="{redist_x64}" />
    </ItemGroup>
    <ItemGroup Condition="'$(Platform)'=='Win32'">
      <OtterRuntimeFiles Include="{redist_x86}" />
    </ItemGroup>
    <ItemGroup Condition="'$(Platform)'=='ARM64'">
      <OtterRuntimeFiles Include="{redist_arm64}" />
    </ItemGroup>
    <Copy
      SourceFiles="@(OtterRuntimeFiles)"
      DestinationFiles="@(OtterRuntimeFiles->'$(OutDir)%(RecursiveDir)%(Filename)%(Extension)')"
      SkipUnchangedFiles="true"
      Condition="'@(OtterRuntimeFiles)'!=''" />
  </Target>
</Project>
        """
        self.write_text(props_path, content)

    def write_user_props(self, vs: VsInstance) -> None:
        if os.name != "nt":
            return
        for platform in ("x64", "Win32", "ARM64"):
            user_props = self.user_props_path(platform)
            if user_props is None:
                continue
            self.merge_user_props(user_props, vs.build_customizations / PROPS_NAME)

    def remove_user_props(self, vs: VsInstance) -> None:
        if os.name != "nt":
            return
        for platform in ("x64", "Win32", "ARM64"):
            user_props = self.user_props_path(platform)
            if user_props is None or not user_props.exists():
                continue
            self.strip_otter_block(user_props)

    def write_manifest(self, manifest_path: Path) -> None:
        data = {
            "name": APP_NAME,
            "source_root": str(self.source_root),
            "installed_paths": sorted(set(self.installed)),
        }
        self.write_text(manifest_path, json.dumps(data, indent=2, ensure_ascii=True))

    def copy_lib_dir(self, src: Path, dst: Path) -> None:
        if not src.exists():
            return
        for file_path in src.iterdir():
            if file_path.is_file() and file_path.suffix.lower() in {".lib", ".pdb", ".dll"}:
                self.copy_file(file_path, dst / file_path.name)

    def copy_tree_contents(self, src: Path, dst: Path) -> None:
        for child in src.iterdir():
            if child.name in SKIP_DIRS:
                continue
            target = dst / child.name
            if child.is_dir():
                self.copy_tree(child, target)
            elif child.is_file():
                self.copy_file(child, target)

    def copy_tree(self, src: Path, dst: Path) -> None:
        if not src.exists():
            return
        for file_path in src.rglob("*"):
            if any(part in SKIP_DIRS for part in file_path.parts):
                continue
            if file_path.is_file():
                self.copy_file(file_path, dst / file_path.relative_to(src))

    def copy_file_if_exists(self, src: Path, dst: Path) -> None:
        if src.exists():
            self.copy_file(src, dst)

    def user_props_path(self, platform: str) -> Path | None:
        local_app_data = os.environ.get("LOCALAPPDATA")
        if not local_app_data:
            return None
        return Path(local_app_data) / "Microsoft" / "MSBuild" / "v4.0" / USER_PROPS_TEMPLATE.format(platform=platform)

    def merge_user_props(self, user_props: Path, otter_props: Path) -> None:
        otter_path = escape(str(otter_props))
        otter_import = (
            "  <!-- BEGIN OtterFramework -->\n"
            f"  <Import Project=\"{otter_path}\" Condition=\"Exists('{otter_path}')\" Label=\"OtterFramework\" />\n"
            "  <!-- END OtterFramework -->\n"
        )
        if user_props.exists():
            content = user_props.read_text(encoding="utf-8")
            if "<!-- BEGIN OtterFramework -->" in content:
                content = self.replace_otter_block(content, otter_import)
            else:
                content = self.insert_otter_block(content, otter_import)
        else:
            content = (
                "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                "<Project ToolsVersion=\"4.0\" xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">\n"
                f"{otter_import}</Project>\n"
            )
        self.log_action("WRITE", None, user_props)
        if self.dry_run:
            return
        user_props.parent.mkdir(parents=True, exist_ok=True)
        user_props.write_text(content, encoding="utf-8", newline="\n")

    def strip_otter_block(self, user_props: Path) -> None:
        content = user_props.read_text(encoding="utf-8")
        if "<!-- BEGIN OtterFramework -->" not in content:
            return
        content = self.remove_otter_block(content)
        self.log_action("WRITE", None, user_props)
        if self.dry_run:
            return
        user_props.write_text(content, encoding="utf-8", newline="\n")

    @staticmethod
    def insert_otter_block(content: str, block: str) -> str:
        marker = "</Project>"
        if marker in content:
            return content.replace(marker, f"{block}{marker}", 1)
        return content + block + "</Project>\n"

    @staticmethod
    def replace_otter_block(content: str, block: str) -> str:
        start = content.find("  <!-- BEGIN OtterFramework -->")
        end = content.find("  <!-- END OtterFramework -->")
        if start == -1 or end == -1:
            return content
        end = content.find("\n", end)
        if end == -1:
            end = len(content)
        return content[:start] + block + content[end:]

    @staticmethod
    def remove_otter_block(content: str) -> str:
        start = content.find("  <!-- BEGIN OtterFramework -->")
        end = content.find("  <!-- END OtterFramework -->")
        if start == -1 or end == -1:
            return content
        end = content.find("\n", end)
        if end == -1:
            end = len(content)
        return content[:start] + content[end:]

    def copy_file(self, src: Path, dst: Path) -> None:
        self.log_action("COPY", src, dst)
        self.installed.append(str(dst))
        if self.dry_run:
            return
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)

    def write_text(self, dst: Path, content: str) -> None:
        self.log_action("WRITE", None, dst)
        self.installed.append(str(dst))
        if self.dry_run:
            return
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(content, encoding="utf-8", newline="\n")

    def remove_path(self, path: Path) -> None:
        self.log_action("REMOVE", path, None)
        if self.dry_run:
            return
        try:
            if path.is_dir():
                shutil.rmtree(path)
            elif path.exists():
                path.unlink()
        except FileNotFoundError:
            pass

    def prune_empty_dirs(self, root: Path) -> None:
        if self.dry_run or not root.exists():
            return
        for path in sorted([p for p in root.rglob("*") if p.is_dir()], key=lambda p: len(str(p)), reverse=True):
            try:
                path.rmdir()
            except OSError:
                pass

    def log_action(self, action: str, src: Path | None, dst: Path | None) -> None:
        if not self.verbose and action == "COPY":
            return
        if src and dst:
            self.log(f"  {action} {src} -> {dst}")
        elif dst:
            self.log(f"  {action} {dst}")
        elif src:
            self.log(f"  {action} {src}")

    def log(self, message: str) -> None:
        self.log_fn(message)


def is_admin() -> bool:
    if os.name != "nt":
        return True
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def locale_encoding() -> str:
    try:
        import locale

        return locale.getpreferredencoding(False)
    except Exception:
        return ""


def decode_process_output(data: bytes) -> str:
    for encoding in ("utf-8-sig", "utf-8", "mbcs", locale_encoding()):
        if not encoding:
            continue
        try:
            return data.decode(encoding)
        except (LookupError, UnicodeDecodeError):
            continue
    return data.decode(errors="replace")


def detect_visual_studio() -> list[VsInstance]:
    instances: list[VsInstance] = []
    seen: set[Path] = set()

    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.exists():
        try:
            result = subprocess.run(
                [
                    str(vswhere),
                    "-all",
                    "-prerelease",
                    "-products",
                    "*",
                    "-format",
                    "json",
                ],
                check=True,
                capture_output=True,
            )
            for item in json.loads(decode_process_output(result.stdout)):
                path = Path(item.get("installationPath", "")).resolve()
                if not path or not (path / "VC" / "Auxiliary").exists() or path in seen:
                    continue
                seen.add(path)
                instances.append(
                    VsInstance(
                        name=item.get("displayName") or path.name,
                        version=item.get("installationVersion") or "",
                        path=path,
                    )
                )
        except (subprocess.SubprocessError, UnicodeDecodeError, json.JSONDecodeError):
            pass

    roots = [
        Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Microsoft Visual Studio",
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio",
    ]
    for root in roots:
        if not root.exists():
            continue
        for aux in root.glob("*/*/VC/Auxiliary"):
            path = aux.parents[1].resolve()
            if path in seen:
                continue
            seen.add(path)
            instances.append(VsInstance(name=path.parent.name + " " + path.name, version="", path=path))

    return sorted(instances, key=lambda vs: str(vs.path).lower())


def choose_instances(instances: list[VsInstance], selector: str) -> list[VsInstance]:
    if selector.lower() == "all":
        return instances
    requested = {part.strip().lower() for part in selector.split(",") if part.strip()}
    chosen: list[VsInstance] = []
    for vs in instances:
        text = f"{vs.name} {vs.version} {vs.path}".lower()
        if any(token in text for token in requested):
            chosen.append(vs)
    return chosen


def confirm(prompt: str) -> bool:
    answer = input(prompt + " [y/N] ").strip().lower()
    return answer in {"y", "yes"}


def parse_args(argv: Iterable[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Deploy Otter Framework Standalone into Visual Studio.")
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parent, help="Otter framework source folder.")
    parser.add_argument("--vs", default="all", help="VS selector: all, 2022, 2026, Community, or comma-separated tokens.")
    parser.add_argument("--list", action="store_true", help="List detected Visual Studio instances and exit.")
    parser.add_argument("--dry-run", action="store_true", help="Print actions without writing files.")
    parser.add_argument("--uninstall", action="store_true", help="Remove files recorded in the install manifest.")
    parser.add_argument("--yes", "-y", action="store_true", help="Do not ask for confirmation.")
    parser.add_argument("--verbose", "-v", action="store_true", help="Print every copied file.")
    return parser.parse_args(list(argv))


def main(argv: Iterable[str] = sys.argv[1:]) -> int:
    args = parse_args(argv)
    instances = detect_visual_studio()
    if args.list:
        if not instances:
            print("No Visual Studio installations were detected.")
            return 1
        for index, vs in enumerate(instances, 1):
            print(f"{index}. {vs.name} {vs.version}\n   {vs.path}")
        return 0

    chosen = choose_instances(instances, args.vs)
    if not chosen:
        print("No matching Visual Studio installations were detected.")
        print("Use --list to inspect detected instances, or install Visual Studio with C++ workload.")
        return 1

    installer = Installer(args.source, dry_run=args.dry_run, verbose=args.verbose)
    if not args.uninstall:
        installer.validate_source()

    action = "uninstall from" if args.uninstall else "install to"
    print(f"Will {action} {len(chosen)} Visual Studio instance(s):")
    for vs in chosen:
        print(f"  - {vs.name} {vs.version}: {vs.path}")

    if not args.dry_run and not is_admin():
        print("\nWarning: not running as Administrator. Program Files installs may fail with PermissionError.")

    if not args.yes and not confirm("Continue?"):
        print("Cancelled.")
        return 2

    try:
        for vs in chosen:
            if args.uninstall:
                installer.uninstall_from_vs(vs)
            else:
                installer.install_to_vs(vs)
    except PermissionError as exc:
        print(f"\nPermission denied: {exc}")
        print("Run this script from an Administrator terminal, or choose a VS path writable by this user.")
        return 5
    except RuntimeError as exc:
        print(f"\nError: {exc}")
        return 4

    print("\nDone.")
    if not args.uninstall:
        print(f"Property sheet: {PROPS_NAME}")
        print("In Visual Studio, import it from Property Manager if you want automatic libs and runtime copy.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
