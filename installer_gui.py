#!/usr/bin/env python3
"""White GUI installer for Otter Framework Standalone."""

from __future__ import annotations

import ctypes
import sys
import threading
import traceback
from pathlib import Path
import tkinter as tk
from tkinter import messagebox

from deploy_otter_framework import Installer, VsInstance, choose_instances, detect_visual_studio, is_admin


APP_TITLE = "Otter Framework 4.0 安装程序"
ACCENT = "#1677ff"
TEXT = "#1f2328"
MUTED = "#6b7280"
BORDER = "#d0d7de"

APACHE_2_LICENSE = "Apache License 2.0"


def resource_root() -> Path:
    if getattr(sys, "frozen", False) and hasattr(sys, "_MEIPASS"):
        return Path(sys._MEIPASS)
    return Path(__file__).resolve().parent


def latest_update_log() -> Path | None:
    update_docs = list(resource_root().glob("UPDATE_v*.md"))
    if not update_docs:
        return None

    def version_key(path: Path) -> tuple[int, ...]:
        version = path.stem.removeprefix("UPDATE_v")
        try:
            return tuple(int(part) for part in version.split("."))
        except ValueError:
            return ()

    return max(update_docs, key=version_key)


def latest_update_version() -> str:
    update_doc = latest_update_log()
    return update_doc.stem.removeprefix("UPDATE_") if update_doc else "未找到"


def load_license_text() -> str:
    license_path = resource_root() / "LICENSE_APACHE_2_0.txt"
    try:
        return license_path.read_text(encoding="utf-8")
    except OSError:
        return APACHE_2_LICENSE


def load_update_log_text() -> str:
    update_doc = latest_update_log()
    if not update_doc:
        return "UPDATE log not found."
    try:
        return update_doc.read_text(encoding="utf-8")
    except OSError:
        return f"{update_doc.name} not found."


def relaunch_as_admin() -> bool:
    if is_admin():
        return True
    if not messagebox.askyesno("需要管理员权限", "安装到 Visual Studio 目录需要管理员权限。是否以管理员身份重新打开安装器？"):
        return False

    if getattr(sys, "frozen", False):
        executable = sys.executable
        params = ""
    else:
        executable = sys.executable
        params = f'"{Path(__file__).resolve()}"'

    rc = ctypes.windll.shell32.ShellExecuteW(None, "runas", executable, params, None, 1)
    return rc > 32


class InstallerApp(tk.Tk):
    def __init__(self) -> None:
        super().__init__()
        self.title(APP_TITLE)
        self.geometry("760x760")
        self.minsize(720, 680)
        self.configure(bg="white")

        self.vs_instances: list[VsInstance] = []
        self.selected_vs = tk.StringVar(value="")
        self.accepted = tk.BooleanVar(value=False)
        self.status = tk.StringVar(value="正在检测 Visual Studio...")

        self.build_ui()
        self.after(80, self.refresh_vs)

    def build_ui(self) -> None:
        header = tk.Frame(self, bg="white")
        header.pack(fill="x", padx=28, pady=(24, 12))

        tk.Label(header, text="Otter Framework 4.0", bg="white", fg=TEXT, font=("Microsoft YaHei UI", 20, "bold")).pack(anchor="w")
        tk.Label(header, text="自动部署到 Visual Studio，配置头文件、库文件和运行时资源", bg="white", fg=MUTED, font=("Microsoft YaHei UI", 10)).pack(anchor="w", pady=(4, 0))

        body = tk.Frame(self, bg="white")
        body.pack(fill="both", expand=True, padx=28, pady=8)

        vs_box = tk.Frame(body, bg="white", highlightthickness=1, highlightbackground=BORDER)
        vs_box.pack(fill="x")
        tk.Label(vs_box, text="Visual Studio 安装目录", bg="white", fg=TEXT, font=("Microsoft YaHei UI", 11, "bold")).pack(anchor="w", padx=14, pady=(12, 4))

        self.vs_list = tk.Listbox(vs_box, height=3, activestyle="none", borderwidth=0, highlightthickness=0, selectbackground=ACCENT, font=("Consolas", 9))
        self.vs_list.pack(fill="x", padx=14, pady=(0, 10))
        self.vs_list.bind("<<ListboxSelect>>", self.on_select_vs)

        tk.Label(body, textvariable=self.status, bg="white", fg=MUTED, font=("Microsoft YaHei UI", 9)).pack(anchor="w", pady=(8, 8))

        primary_actions = tk.Frame(body, bg="white")
        primary_actions.pack(fill="x", pady=(0, 10))
        self.install_btn_main = self.button(primary_actions, "安装 / 修复到 Visual Studio", self.install, width=24)
        self.install_btn_main.pack(side="left")
        self.uninstall_btn_main = self.button(primary_actions, "卸载", self.uninstall, secondary=True)
        self.uninstall_btn_main.pack(side="left", padx=(10, 0))

        license_frame = tk.Frame(body, bg="white", highlightthickness=1, highlightbackground=BORDER)
        license_frame.pack(fill="both", expand=True, pady=(4, 10))
        tk.Label(license_frame, text="开源协议：Apache License 2.0", bg="white", fg=TEXT, font=("Microsoft YaHei UI", 11, "bold")).pack(anchor="w", padx=14, pady=(12, 6))

        text_wrap = tk.Frame(license_frame, bg="white")
        text_wrap.pack(fill="both", expand=True, padx=14, pady=(0, 10))
        self.license_text = tk.Text(text_wrap, wrap="word", height=12, bg="white", fg=TEXT, borderwidth=0, highlightthickness=1, highlightbackground="#e5e7eb", font=("Consolas", 9))
        scrollbar = tk.Scrollbar(text_wrap, command=self.license_text.yview)
        self.license_text.configure(yscrollcommand=scrollbar.set)
        self.license_text.pack(side="left", fill="both", expand=True)
        scrollbar.pack(side="right", fill="y")
        self.license_text.insert("1.0", load_license_text())
        self.license_text.configure(state="disabled")

        update_frame = tk.Frame(body, bg="white", highlightthickness=1, highlightbackground=BORDER)
        update_frame.pack(fill="x", pady=(0, 10))
        tk.Label(update_frame, text=f"更新日志：{latest_update_version()}", bg="white", fg=TEXT, font=("Microsoft YaHei UI", 11, "bold")).pack(anchor="w", padx=14, pady=(10, 6))

        update_wrap = tk.Frame(update_frame, bg="white")
        update_wrap.pack(fill="x", padx=14, pady=(0, 10))
        self.update_log_text = tk.Text(update_wrap, wrap="word", height=6, bg="#f6f8fa", fg=TEXT, borderwidth=0, highlightthickness=1, highlightbackground="#e5e7eb", font=("Consolas", 9))
        update_scrollbar = tk.Scrollbar(update_wrap, command=self.update_log_text.yview)
        self.update_log_text.configure(yscrollcommand=update_scrollbar.set)
        self.update_log_text.pack(side="left", fill="x", expand=True)
        update_scrollbar.pack(side="right", fill="y")
        self.update_log_text.insert("1.0", load_update_log_text())
        self.update_log_text.configure(state="disabled")

        agree = tk.Checkbutton(body, text="我已阅读并同意 Apache License 2.0", variable=self.accepted, command=self.update_buttons, bg="white", fg=TEXT, activebackground="white", font=("Microsoft YaHei UI", 10))
        agree.pack(anchor="w", pady=(0, 10))

        self.log = tk.Text(body, height=6, bg="#f6f8fa", fg=TEXT, borderwidth=0, highlightthickness=1, highlightbackground="#e5e7eb", font=("Consolas", 9))
        self.log.pack(fill="x")
        self.log.configure(state="disabled")

        footer = tk.Frame(self, bg="white")
        footer.pack(fill="x", padx=28, pady=(10, 24))

        self.install_btn = self.button(footer, "安装 / 修复", self.install)
        self.install_btn.pack(side="right", padx=(8, 0))
        self.uninstall_btn = self.button(footer, "卸载", self.uninstall, secondary=True)
        self.uninstall_btn.pack(side="right", padx=(8, 0))
        self.refresh_btn = self.button(footer, "重新检测", self.refresh_vs, secondary=True)
        self.refresh_btn.pack(side="right", padx=(8, 0))
        self.close_btn = self.button(footer, "关闭", self.destroy, secondary=True)
        self.close_btn.pack(side="left")

        self.update_buttons()

    def button(self, parent: tk.Widget, text: str, command, secondary: bool = False, width: int = 12) -> tk.Button:
        return tk.Button(
            parent,
            text=text,
            command=command,
            width=width,
            height=1,
            bg="#f6f8fa" if secondary else ACCENT,
            fg=TEXT if secondary else "white",
            activebackground="#eef2f7" if secondary else "#0958d9",
            activeforeground=TEXT if secondary else "white",
            relief="flat",
            font=("Microsoft YaHei UI", 10),
            cursor="hand2",
        )

    def refresh_vs(self) -> None:
        self.vs_instances = detect_visual_studio()
        self.vs_list.delete(0, "end")
        for vs in self.vs_instances:
            title = f"{vs.name} {vs.version}".strip()
            self.vs_list.insert("end", f"{title}  |  {vs.path}")

        if self.vs_instances:
            self.vs_list.selection_set(0)
            self.selected_vs.set(str(self.vs_instances[0].path))
            self.status.set(f"已检测到 {len(self.vs_instances)} 个 Visual Studio。")
        else:
            self.selected_vs.set("")
            self.status.set("未检测到 Visual Studio。请安装带 C++ 工作负载的 Visual Studio 后重试。")
        self.update_buttons()

    def on_select_vs(self, _event=None) -> None:
        index = self.selected_index()
        self.selected_vs.set(str(self.vs_instances[index].path) if index is not None else "")
        self.update_buttons()

    def selected_index(self) -> int | None:
        selection = self.vs_list.curselection()
        if not selection:
            return None
        index = int(selection[0])
        if index < 0 or index >= len(self.vs_instances):
            return None
        return index

    def update_buttons(self) -> None:
        can_install = bool(self.vs_instances) and self.accepted.get()
        state = "normal" if can_install else "disabled"
        for button in (self.install_btn, self.install_btn_main):
            button.configure(state=state)
        for button in (self.uninstall_btn, self.uninstall_btn_main):
            button.configure(state="normal" if self.vs_instances else "disabled")

    def install(self) -> None:
        if not self.accepted.get():
            messagebox.showwarning("需要同意协议", "请先勾选同意 Apache License 2.0。")
            return
        if not relaunch_as_admin():
            return
        if not is_admin():
            self.destroy()
            return
        self.run_install_task(uninstall=False)

    def uninstall(self) -> None:
        if not relaunch_as_admin():
            return
        if not is_admin():
            self.destroy()
            return
        self.run_install_task(uninstall=True)

    def run_install_task(self, uninstall: bool) -> None:
        index = self.selected_index()
        if index is None:
            messagebox.showwarning("未选择 VS", "请选择一个 Visual Studio 安装目录。")
            return

        vs = self.vs_instances[index]
        self.set_busy(True)
        self.write_log("开始卸载...\n" if uninstall else "开始安装...\n")

        def worker() -> None:
            try:
                installer = Installer(resource_root(), log_fn=self.write_log_threadsafe)
                if uninstall:
                    installer.uninstall_from_vs(vs)
                else:
                    installer.validate_source()
                    installer.install_to_vs(vs)
                self.after(0, lambda: self.finish_task(True, "卸载完成。" if uninstall else "安装完成。"))
            except Exception:
                detail = traceback.format_exc()
                self.after(0, lambda: self.finish_task(False, detail))

        threading.Thread(target=worker, daemon=True).start()

    def set_busy(self, busy: bool) -> None:
        state = "disabled" if busy else "normal"
        for button in (self.install_btn, self.install_btn_main, self.uninstall_btn, self.uninstall_btn_main, self.refresh_btn, self.close_btn):
            button.configure(state=state)

    def finish_task(self, ok: bool, message: str) -> None:
        self.set_busy(False)
        self.update_buttons()
        self.write_log(message + "\n")
        if ok:
            messagebox.showinfo(APP_TITLE, message)
        else:
            messagebox.showerror(APP_TITLE, message)

    def write_log_threadsafe(self, message: str) -> None:
        self.after(0, lambda: self.write_log(message + "\n"))

    def write_log(self, message: str) -> None:
        self.log.configure(state="normal")
        self.log.insert("end", message)
        self.log.see("end")
        self.log.configure(state="disabled")


def main() -> int:
    app = InstallerApp()
    app.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
