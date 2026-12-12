"""
Chroma Pro - Universal Cross-Platform Installer for DaVinci Resolve
Supports: Windows (.exe), macOS (.app / .command), Linux (.desktop)
"""

import ctypes
import os
import platform
import shutil
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk


def is_windows_admin():
    """Return True on non-Windows or when running with Windows Administrator privileges."""
    if platform.system() != "Windows":
        return True
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def relaunch_as_admin():
    """Request UAC elevation on Windows if launched without Administrator privileges."""
    if platform.system() != "Windows" or is_windows_admin() or "--elevated" in sys.argv:
        return False
    try:
        args = []
        if not getattr(sys, "frozen", False):
            args.append(os.path.abspath(__file__))
        args.extend(a for a in sys.argv[1:] if a != "--elevated")
        args.append("--elevated")
        params = subprocess.list2cmdline(args)
        rc = ctypes.windll.shell32.ShellExecuteW(None, "runas", sys.executable, params, None, 1)
        return rc > 32
    except Exception:
        return False


def get_resource_path(relative_path):
    """Get absolute path to resource, works for dev and for PyInstaller bundle."""
    if hasattr(sys, "_MEIPASS"):
        return os.path.join(sys._MEIPASS, relative_path)
    return os.path.abspath(os.path.join(os.path.dirname(__file__), relative_path))


def detect_default_paths():
    """Detect default DaVinci Resolve LUT and OFX directories according to OS."""
    system = platform.system()
    lut_dir = ""
    ofx_dir = ""

    if system == "Windows":
        # DaVinci Resolve on Windows reads LUTs & DCTL from ProgramData\...\Support\LUT
        # (this works for all users even when running elevated via UAC).
        program_data = os.environ.get("PROGRAMDATA") or r"C:\ProgramData"
        program_files = os.environ.get("ProgramW6432") or os.environ.get("ProgramFiles") or r"C:\Program Files"
        lut_dir = os.path.join(program_data, "Blackmagic Design", "DaVinci Resolve", "Support", "LUT")
        ofx_dir = os.path.join(program_files, "Common Files", "OFX", "Plugins")
    elif system == "Darwin":  # macOS
        home = os.path.expanduser("~")
        lut_dir = os.path.join(home, "Library", "Application Support", "Blackmagic Design", "DaVinci Resolve", "LUT")
        ofx_dir = "/Library/OFX/Plugins"
    else:  # Linux
        home = os.path.expanduser("~")
        lut_dir = os.path.join(home, ".local", "share", "DaVinciResolve", "LUT")
        ofx_dir = os.path.join(home, ".local", "share", "OFX", "Plugins")

    return lut_dir, ofx_dir


def is_resolve_running_windows():
    """Check if DaVinci Resolve is currently open on Windows."""
    if platform.system() != "Windows":
        return False
    try:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        res = subprocess.run(
            ["tasklist", "/FI", "IMAGENAME eq Resolve.exe", "/NH"],
            capture_output=True,
            text=True,
            creationflags=flags,
            timeout=5,
        )
        return "resolve.exe" in res.stdout.lower()
    except Exception:
        return False


def clear_windows_ofx_cache():
    """Remove cached OpenFX scan XMLs on Windows so Resolve rescans ChromaPro.ofx cleanly."""
    if platform.system() != "Windows":
        return
    support_dirs = [
        os.path.join(os.environ.get("PROGRAMDATA") or r"C:\ProgramData", "Blackmagic Design", "DaVinci Resolve", "Support"),
    ]
    appdata = os.environ.get("APPDATA", "")
    if appdata:
        support_dirs.append(os.path.join(appdata, "Blackmagic Design", "DaVinci Resolve", "Support"))
    for base in support_dirs:
        for xml_name in ("OFXPluginCache.xml", "OFXPluginCacheV2.xml"):
            p = os.path.join(base, xml_name)
            if os.path.exists(p):
                try:
                    os.remove(p)
                except OSError:
                    pass


class ChromaInstallerApp(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Chroma Pro — DaVinci Resolve Installer")
        self.geometry("680x660")
        self.minsize(620, 600)
        self.configure(bg="#121214")

        self.system_os = platform.system()
        self.default_lut_dir, self.default_ofx_dir = detect_default_paths()

        self.lut_path_var = tk.StringVar(value=self.default_lut_dir)
        self.ofx_path_var = tk.StringVar(value=self.default_ofx_dir)

        self.opt_luts = tk.BooleanVar(value=True)
        self.opt_dctl = tk.BooleanVar(value=True)
        self.opt_ofx = tk.BooleanVar(value=True)

        self._installed_summary = []
        self._setup_styles()
        self._build_ui()

        if self.system_os == "Windows" and not is_windows_admin():
            self.after(
                150,
                lambda: self.status_lbl.config(
                    text="Warning: Not running as Administrator — OFX install into Program Files requires Admin rights.",
                    fg="#FBBF24",
                ),
            )

    def _setup_styles(self):
        style = ttk.Style(self)
        style.theme_use("clam")
        style.configure(
            "TProgressbar",
            troughcolor="#222226",
            background="#F97316",
            lightcolor="#F97316",
            darkcolor="#EA580C",
            bordercolor="#18181B",
        )

    def _build_ui(self):
        header = tk.Frame(self, bg="#18181B", height=90)
        header.pack(fill="x", side="top")

        title_frame = tk.Frame(header, bg="#18181B")
        title_frame.pack(fill="both", padx=24, pady=16)

        tk.Label(
            title_frame,
            text="CHROMA PRO",
            font=("Segoe UI", 18, "bold"),
            fg="#F4F4F5",
            bg="#18181B",
        ).pack(side="left")

        tk.Label(
            title_frame,
            text=f" v1.2.0 • {self.system_os} ",
            font=("Segoe UI", 9, "bold"),
            fg="#121214",
            bg="#F97316",
            padx=6,
            pady=2,
        ).pack(side="left", padx=12)

        tk.Label(
            header,
            text="Universal Color Grading & Camera Log Plugin Suite for DaVinci Resolve",
            font=("Segoe UI", 9),
            fg="#A1A1AA",
            bg="#18181B",
        ).place(x=24, y=56)

        container = tk.Frame(self, bg="#121214")
        container.pack(fill="both", expand=True, padx=24, pady=14)

        tk.Label(
            container,
            text="COMPONENTS TO INSTALL",
            font=("Segoe UI", 10, "bold"),
            fg="#F97316",
            bg="#121214",
        ).pack(anchor="w", pady=(0, 6))

        comp_box = tk.Frame(container, bg="#1E1E22", padx=14, pady=10, relief="flat")
        comp_box.pack(fill="x", pady=(0, 12))

        for label, var in [
            ("51 Camera Conversion LUTs (Apple iPhone Log, Sony, Canon, Fuji, DJI, ARRI, RED, BMD, Nikon)", self.opt_luts),
            ("65 Creative Looks, 16 Movie References & 13 Finishing Profiles (.cube)", self.opt_luts),
            ("Chroma Pro GPU DCTL (same colour engine, Metal / CUDA / OpenCL)", self.opt_dctl),
            ("Chroma Pro OpenFX Plugin + Resolve Multi-Layer Script (Effects > OpenFX > Color)", self.opt_ofx),
        ]:
            tk.Checkbutton(
                comp_box,
                text=label,
                variable=var,
                font=("Segoe UI", 9),
                fg="#E4E4E7",
                bg="#1E1E22",
                selectcolor="#121214",
                activebackground="#1E1E22",
                activeforeground="#FFFFFF",
            ).pack(anchor="w", pady=2)

        self._build_path_selector(container, "DAVINCI RESOLVE LUT / DCTL DIRECTORY", self.lut_path_var, self._browse_lut_path)
        self._build_path_selector(container, "OPENFX PLUGIN DIRECTORY (Effects > OpenFX > Color)", self.ofx_path_var, self._browse_ofx_path)

        self.status_lbl = tk.Label(
            container,
            text="Ready to install Chroma Pro.",
            font=("Segoe UI", 9),
            fg="#A1A1AA",
            bg="#121214",
        )
        self.status_lbl.pack(anchor="w", pady=(4, 4))

        self.progress = ttk.Progressbar(container, style="TProgressbar", mode="determinate")
        self.progress.pack(fill="x", pady=(0, 12))

        footer = tk.Frame(self, bg="#121214")
        footer.pack(fill="x", side="bottom", padx=24, pady=(0, 20))

        self.install_btn = tk.Button(
            footer,
            text="INSTALL CHROMA PRO NOW",
            command=self._start_installation,
            font=("Segoe UI", 11, "bold"),
            fg="#FFFFFF",
            bg="#F97316",
            activebackground="#EA580C",
            activeforeground="#FFFFFF",
            relief="flat",
            pady=10,
            cursor="hand2",
        )
        self.install_btn.pack(fill="x")

    def _build_path_selector(self, parent, heading, var, browse_cmd):
        tk.Label(
            parent,
            text=heading,
            font=("Segoe UI", 9, "bold"),
            fg="#F97316",
            bg="#121214",
        ).pack(anchor="w", pady=(2, 4))

        box = tk.Frame(parent, bg="#1E1E22", padx=10, pady=7)
        box.pack(fill="x", pady=(0, 10))

        tk.Entry(
            box,
            textvariable=var,
            font=("Consolas", 9),
            fg="#F4F4F5",
            bg="#121214",
            relief="flat",
            highlightthickness=1,
            highlightbackground="#3F3F46",
        ).pack(side="left", fill="x", expand=True, padx=(0, 8), ipady=4)

        tk.Button(
            box,
            text="Browse...",
            command=browse_cmd,
            font=("Segoe UI", 9),
            fg="#FFFFFF",
            bg="#27272A",
            activebackground="#3F3F46",
            relief="flat",
            padx=12,
            pady=2,
            cursor="hand2",
        ).pack(side="right")

    def _browse_lut_path(self):
        chosen = filedialog.askdirectory(initialdir=self.lut_path_var.get(), title="Select DaVinci Resolve LUT Directory")
        if chosen:
            self.lut_path_var.set(chosen)

    def _browse_ofx_path(self):
        chosen = filedialog.askdirectory(initialdir=self.ofx_path_var.get(), title="Select OpenFX Plugins Directory")
        if chosen:
            self.ofx_path_var.set(chosen)

    def _start_installation(self):
        if self.system_os == "Windows" and self.opt_ofx.get() and is_resolve_running_windows():
            proceed = messagebox.askokcancel(
                "DaVinci Resolve is Running",
                "DaVinci Resolve is currently open and may lock the OpenFX plugin file.\n\n"
                "Please close DaVinci Resolve completely, then click OK to continue.",
            )
            if not proceed:
                return

        self.install_btn.config(state="disabled", text="INSTALLING...")
        self.status_lbl.config(fg="#A1A1AA")
        self.progress["value"] = 10
        threading.Thread(target=self._run_install_worker, daemon=True).start()

    def _copy_tree_overwrite(self, src, dst):
        if os.path.exists(dst):
            shutil.rmtree(dst)
        shutil.copytree(src, dst)

    def _install_workflow_scripts(self, script_src, target_lut):
        candidates = []
        if self.system_os == "Windows":
            program_data = os.environ.get("PROGRAMDATA") or r"C:\ProgramData"
            candidates.append(os.path.join(program_data, "Blackmagic Design", "DaVinci Resolve", "Fusion", "Scripts"))
            appdata = os.environ.get("APPDATA", "")
            if appdata:
                candidates.append(os.path.join(appdata, "Blackmagic Design", "DaVinci Resolve", "Support", "Fusion", "Scripts"))
        else:
            candidates.append(os.path.join(os.path.dirname(target_lut), "Fusion", "Scripts"))

        seen = set()
        for base in candidates:
            norm = os.path.normcase(os.path.abspath(base))
            if norm in seen:
                continue
            seen.add(norm)
            for folder in ("Color", "Utility"):
                scripts_dest = os.path.join(base, folder)
                try:
                    os.makedirs(scripts_dest, exist_ok=True)
                    shutil.copy2(script_src, os.path.join(scripts_dest, "ChromaPro_Studio_Workflow.py"))
                except OSError:
                    pass

    def _install_ofx_bundle(self, ofx_src, target_ofx):
        bin_map = {
            "Windows": ("Win64", "ChromaPro.ofx"),
            "Darwin": ("MacOS", "ChromaPro.ofx"),
            "Linux": ("Linux-x86-64", "ChromaPro.ofx"),
        }
        arch_dir, bin_name = bin_map.get(self.system_os, ("Linux-x86-64", "ChromaPro.ofx"))
        expected_src_bin = os.path.join(ofx_src, "Contents", arch_dir, bin_name)
        if not os.path.exists(ofx_src) or not os.path.isfile(expected_src_bin):
            raise FileNotFoundError(
                f"OpenFX binary for {self.system_os} ({arch_dir}/{bin_name}) was not found inside installer resources."
            )

        dest_ofx = os.path.join(target_ofx, "ChromaPro.ofx.bundle")
        try:
            os.makedirs(target_ofx, exist_ok=True)
            self._copy_tree_overwrite(ofx_src, dest_ofx)
        except PermissionError as perm_err:
            if self.system_os == "Darwin":
                user_ofx = os.path.expanduser("~/Library/OFX/Plugins")
                os.makedirs(user_ofx, exist_ok=True)
                dest_ofx = os.path.join(user_ofx, "ChromaPro.ofx.bundle")
                self._copy_tree_overwrite(ofx_src, dest_ofx)
            elif self.system_os == "Windows":
                raise PermissionError(
                    f"Permission denied writing OpenFX plugin to:\n{dest_ofx}\n\n"
                    "Please close DaVinci Resolve completely and run ChromaPro_Windows_Setup.exe as Administrator."
                ) from perm_err
            else:
                raise
        except OSError as os_err:
            if self.system_os == "Windows":
                raise RuntimeError(
                    f"Could not install OpenFX plugin into:\n{dest_ofx}\n\n"
                    f"Details: {os_err}\n\nMake sure DaVinci Resolve is closed and run as Administrator."
                ) from os_err
            raise

        installed_bin = os.path.join(dest_ofx, "Contents", arch_dir, bin_name)
        if not os.path.isfile(installed_bin):
            raise RuntimeError(f"OpenFX installation verification failed: {installed_bin} missing after copy.")

        if self.system_os == "Windows":
            clear_windows_ofx_cache()
        elif self.system_os == "Darwin":
            try:
                subprocess.run(["xattr", "-cr", dest_ofx], capture_output=True, timeout=10)
            except Exception:
                pass
        return dest_ofx

    def _run_install_worker(self):
        try:
            target_lut = self.lut_path_var.get().strip()
            target_ofx = self.ofx_path_var.get().strip()
            summary = []

            self._update_status("Locating plugin assets...", 20)

            base_dist = get_resource_path("dist")
            if not os.path.exists(base_dist):
                base_dist = os.path.abspath(os.path.join(os.path.dirname(__file__), "dist"))

            luts_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "LUT", "ChromaPro")
            dctl_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "LUT", "Chroma_Pro.dctl")
            ofx_src = os.path.join(base_dist, "ChromaPro.ofx.bundle")

            if not os.path.exists(luts_src):
                luts_src = get_resource_path(os.path.join("assets", "LUTs"))
                dctl_src = get_resource_path(os.path.join("dctl", "Chroma_Pro.dctl"))

            # 1. Install LUTs
            if self.opt_luts.get():
                self._update_status("Installing 145 3D LUTs (Camera Log, Creative, Movie, Finishing)...", 40)
                dest_luts = os.path.join(target_lut, "ChromaPro")
                os.makedirs(dest_luts, exist_ok=True)
                if not os.path.exists(luts_src):
                    raise FileNotFoundError(f"LUT assets not found at {luts_src}")
                for item in os.listdir(luts_src):
                    s = os.path.join(luts_src, item)
                    d = os.path.join(dest_luts, item)
                    if os.path.isdir(s):
                        self._copy_tree_overwrite(s, d)
                    else:
                        shutil.copy2(s, d)
                summary.append(f"LUTs: {dest_luts}")

            # 2. Install DCTL
            if self.opt_dctl.get():
                self._update_status("Installing GPU-Accelerated DCTL plugin...", 62)
                os.makedirs(target_lut, exist_ok=True)
                dest_dctl = os.path.join(target_lut, "Chroma_Pro.dctl")
                if os.path.exists(dctl_src):
                    shutil.copy2(dctl_src, dest_dctl)
                    summary.append(f"DCTL: {dest_dctl}")

            # 2b. Install Resolve Multi-Layer Workflow Script
            script_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "Scripts", "ChromaPro_Studio_Workflow.py")
            if not os.path.exists(script_src):
                script_src = get_resource_path(os.path.join("tools", "ChromaPro_Studio_Workflow.py"))
            if os.path.exists(script_src):
                self._install_workflow_scripts(script_src, target_lut)
                summary.append("Workflow Script: Workspace > Scripts > Color / Utility")

            # 3. Install OFX Bundle
            if self.opt_ofx.get():
                self._update_status("Installing OpenFX Plugin Bundle...", 84)
                dest_ofx = self._install_ofx_bundle(ofx_src, target_ofx)
                summary.append(f"OpenFX Plugin: {dest_ofx}")

            self._installed_summary = summary
            self._update_status("Installation complete!", 100)
            self.after(200, self._show_success_dialog)

        except Exception as e:
            err_msg = str(e)
            self._update_status(f"Error: {err_msg.splitlines()[0]}", 0)
            self.after(0, lambda m=err_msg: messagebox.showerror("Installation Failed", f"An error occurred:\n\n{m}"))
            self.after(0, lambda: self.install_btn.config(state="normal", text="RETRY INSTALLATION"))

    def _update_status(self, text, progress_val):
        self.after(0, lambda: self.status_lbl.config(text=text))
        self.after(0, lambda: self.progress.configure(value=progress_val))

    def _show_success_dialog(self):
        self.install_btn.config(state="normal", text="INSTALLATION COMPLETE", bg="#10B981")
        details = "\n".join(f"  • {line}" for line in self._installed_summary)
        msg = (
            "Chroma Pro v1.2.0 was successfully installed!\n\n"
            f"Installed Components:\n{details}\n\n"
            "How to find Chroma Pro in DaVinci Resolve:\n"
            "1. Restart DaVinci Resolve completely (so it rescans OpenFX plugins).\n"
            "2. OpenFX Plugin: Color Page -> Effects -> OpenFX -> Filters -> Color -> Chroma Pro.\n"
            "   (If hidden, check Preferences -> System -> Video Plugins).\n"
            "3. LUTs & DCTL: Project Settings -> Color Management -> 'Update Lists'.\n"
            "   Right-click a node -> LUTs -> 'ChromaPro' or DCTL -> 'Chroma_Pro'."
        )
        messagebox.showinfo("Installation Complete", msg)


if __name__ == "__main__":
    if relaunch_as_admin():
        sys.exit(0)
    app = ChromaInstallerApp()
    app.mainloop()
