"""
Chroma Pro - Universal Cross-Platform Installer for DaVinci Resolve
Supports: Windows (.exe), macOS (.app / .command), Linux (.desktop)
"""

import os
import sys
import shutil
import platform
import threading
import tkinter as tk
from tkinter import ttk, messagebox, filedialog

def get_resource_path(relative_path):
    """Get absolute path to resource, works for dev and for PyInstaller bundle."""
    if hasattr(sys, '_MEIPASS'):
        return os.path.join(sys._MEIPASS, relative_path)
    return os.path.abspath(os.path.join(os.path.dirname(__file__), relative_path))

def detect_default_paths():
    """Detect default DaVinci Resolve LUT and OFX directories according to OS."""
    system = platform.system()
    lut_dir = ""
    ofx_dir = ""

    if system == "Windows":
        appdata = os.environ.get("APPDATA", "")
        lut_dir = os.path.join(appdata, "Blackmagic Design", "DaVinci Resolve", "Support", "LUT")
        ofx_dir = r"C:\Program Files\Common Files\OFX\Plugins"
    elif system == "Darwin": # macOS
        home = os.path.expanduser("~")
        lut_dir = os.path.join(home, "Library", "Application Support", "Blackmagic Design", "DaVinci Resolve", "LUT")
        ofx_dir = "/Library/OFX/Plugins"
    else: # Linux
        home = os.path.expanduser("~")
        lut_dir = os.path.join(home, ".local", "share", "DaVinciResolve", "LUT")
        ofx_dir = os.path.join(home, ".local", "share", "OFX", "Plugins")

    return lut_dir, ofx_dir

class ChromaInstallerApp(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Chroma Pro — DaVinci Resolve Installer")
        self.geometry("640x580")
        self.minsize(600, 520)
        self.configure(bg="#121214")

        # Detect paths
        self.system_os = platform.system()
        self.default_lut_dir, self.default_ofx_dir = detect_default_paths()

        self.lut_path_var = tk.StringVar(value=self.default_lut_dir)
        self.ofx_path_var = tk.StringVar(value=self.default_ofx_dir)

        # Options
        self.opt_luts = tk.BooleanVar(value=True)
        self.opt_dctl = tk.BooleanVar(value=True)
        self.opt_ofx = tk.BooleanVar(value=True)

        self._setup_styles()
        self._build_ui()

    def _setup_styles(self):
        style = ttk.Style(self)
        style.theme_use("clam")

        # Custom Dark Palette
        style.configure("TProgressbar",
            troughcolor="#222226",
            background="#F97316",
            lightcolor="#F97316",
            darkcolor="#EA580C",
            bordercolor="#18181B"
        )

    def _build_ui(self):
        # 1. Header Banner
        header = tk.Frame(self, bg="#18181B", height=90)
        header.pack(fill="x", side="top")

        title_frame = tk.Frame(header, bg="#18181B")
        title_frame.pack(fill="both", padx=24, pady=16)

        title_lbl = tk.Label(
            title_frame,
            text="CHROMA PRO",
            font=("Segoe UI", 18, "bold"),
            fg="#F4F4F5",
            bg="#18181B"
        )
        title_lbl.pack(side="left")

        badge = tk.Label(
            title_frame,
            text=f" v1.1.0 • {self.system_os} ",
            font=("Segoe UI", 9, "bold"),
            fg="#121214",
            bg="#F97316",
            padx=6,
            pady=2
        )
        badge.pack(side="left", padx=12)

        subtitle = tk.Label(
            header,
            text="Universal Color Grading & Camera Log Plugin Suite for DaVinci Resolve",
            font=("Segoe UI", 9),
            fg="#A1A1AA",
            bg="#18181B"
        )
        subtitle.place(x=24, y=56)

        # 2. Main Content Card
        container = tk.Frame(self, bg="#121214")
        container.pack(fill="both", expand=True, padx=24, pady=16)

        # Components to install
        sec_label = tk.Label(
            container,
            text="COMPONENTS TO INSTALL",
            font=("Segoe UI", 10, "bold"),
            fg="#F97316",
            bg="#121214"
        )
        sec_label.pack(anchor="w", pady=(0, 6))

        comp_box = tk.Frame(container, bg="#1E1E22", padx=14, pady=10, relief="flat")
        comp_box.pack(fill="x", pady=(0, 14))

        cb1 = tk.Checkbutton(
            comp_box,
            text="51 Camera Conversion LUTs (Apple iPhone Log, Sony, Canon, Fuji, DJI, ARRI, RED, BMD, Nikon)",
            variable=self.opt_luts,
            font=("Segoe UI", 9),
            fg="#E4E4E7",
            bg="#1E1E22",
            selectcolor="#121214",
            activebackground="#1E1E22",
            activeforeground="#FFFFFF"
        )
        cb1.pack(anchor="w", pady=2)

        cb2 = tk.Checkbutton(
            comp_box,
            text="65 Creative Looks & 13 Finishing Tones (Commercial, Ethereal Green, Cinema Warm...)",
            variable=self.opt_luts,
            font=("Segoe UI", 9),
            fg="#E4E4E7",
            bg="#1E1E22",
            selectcolor="#121214",
            activebackground="#1E1E22",
            activeforeground="#FFFFFF"
        )
        cb2.pack(anchor="w", pady=2)

        cb3 = tk.Checkbutton(
            comp_box,
            text="Chroma Pro GPU DCTL (same colour engine, Metal / CUDA / OpenCL)",
            variable=self.opt_dctl,
            font=("Segoe UI", 9),
            fg="#E4E4E7",
            bg="#1E1E22",
            selectcolor="#121214",
            activebackground="#1E1E22",
            activeforeground="#FFFFFF"
        )
        cb3.pack(anchor="w", pady=2)

        cb4 = tk.Checkbutton(
            comp_box,
            text="Chroma Pro OpenFX Plugin (Effects Library > Color, real-time baked LUT engine)",
            variable=self.opt_ofx,
            font=("Segoe UI", 9),
            fg="#E4E4E7",
            bg="#1E1E22",
            selectcolor="#121214",
            activebackground="#1E1E22",
            activeforeground="#FFFFFF"
        )
        cb4.pack(anchor="w", pady=2)

        # Destination paths
        dest_lbl = tk.Label(
            container,
            text="DAVINCI RESOLVE DIRECTORY",
            font=("Segoe UI", 10, "bold"),
            fg="#F97316",
            bg="#121214"
        )
        dest_lbl.pack(anchor="w", pady=(0, 6))

        path_box = tk.Frame(container, bg="#1E1E22", padx=10, pady=8)
        path_box.pack(fill="x", pady=(0, 16))

        self.path_entry = tk.Entry(
            path_box,
            textvariable=self.lut_path_var,
            font=("Consolas", 9),
            fg="#F4F4F5",
            bg="#121214",
            relief="flat",
            highlightthickness=1,
            highlightbackground="#3F3F46"
        )
        self.path_entry.pack(side="left", fill="x", expand=True, padx=(0, 8), ipady=4)

        browse_btn = tk.Button(
            path_box,
            text="Browse...",
            command=self._browse_lut_path,
            font=("Segoe UI", 9),
            fg="#FFFFFF",
            bg="#27272A",
            activebackground="#3F3F46",
            relief="flat",
            padx=12,
            pady=2,
            cursor="hand2"
        )
        browse_btn.pack(side="right")

        # Progress & Status
        self.status_lbl = tk.Label(
            container,
            text="Ready to install Chroma Pro.",
            font=("Segoe UI", 9),
            fg="#A1A1AA",
            bg="#121214"
        )
        self.status_lbl.pack(anchor="w", pady=(0, 4))

        self.progress = ttk.Progressbar(container, style="TProgressbar", mode="determinate")
        self.progress.pack(fill="x", pady=(0, 16))

        # 3. Footer Action Button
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
            cursor="hand2"
        )
        self.install_btn.pack(fill="x")

    def _browse_lut_path(self):
        chosen = filedialog.askdirectory(initialdir=self.lut_path_var.get(), title="Select DaVinci Resolve LUT Directory")
        if chosen:
            self.lut_path_var.set(chosen)

    def _start_installation(self):
        self.install_btn.config(state="disabled", text="INSTALLING...")
        self.progress["value"] = 10
        threading.Thread(target=self._run_install_worker, daemon=True).start()

    def _run_install_worker(self):
        try:
            target_lut = self.lut_path_var.get().strip()
            target_ofx = self.ofx_path_var.get().strip()

            self._update_status("Locating plugin assets...", 20)

            # Locate source assets
            base_dist = get_resource_path("dist")
            if not os.path.exists(base_dist):
                # Try finding in parent or project folder
                base_dist = os.path.abspath(os.path.join(os.path.dirname(__file__), "dist"))

            luts_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "LUT", "ChromaPro")
            dctl_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "LUT", "Chroma_Pro.dctl")
            ofx_src = os.path.join(base_dist, "ChromaPro.ofx.bundle")

            # Fallback to direct assets if dist was not yet built
            if not os.path.exists(luts_src):
                luts_src = get_resource_path(os.path.join("assets", "LUTs"))
                dctl_src = get_resource_path(os.path.join("dctl", "Chroma_Pro.dctl"))

            # 1. Install LUTs
            if self.opt_luts.get():
                self._update_status("Installing 3D LUTs (Apple Log, Sony, Canon, Creative looks)...", 45)
                dest_luts = os.path.join(target_lut, "ChromaPro")
                os.makedirs(dest_luts, exist_ok=True)
                if os.path.exists(luts_src):
                    for item in os.listdir(luts_src):
                        s = os.path.join(luts_src, item)
                        d = os.path.join(dest_luts, item)
                        if os.path.isdir(s):
                            if os.path.exists(d): shutil.rmtree(d)
                            shutil.copytree(s, d)
                        else:
                            shutil.copy2(s, d)

            # 2. Install DCTL
            if self.opt_dctl.get():
                self._update_status("Installing GPU-Accelerated DCTL plugin...", 70)
                os.makedirs(target_lut, exist_ok=True)
                dest_dctl = os.path.join(target_lut, "Chroma_Pro.dctl")
                if os.path.exists(dctl_src):
                    shutil.copy2(dctl_src, dest_dctl)

            # 2b. Install Resolve Multi-Layer Workflow Script
            script_src = os.path.join(base_dist, "DaVinci_Resolve_Pack", "Scripts", "ChromaPro_Studio_Workflow.py")
            if not os.path.exists(script_src):
                script_src = get_resource_path(os.path.join("tools", "ChromaPro_Studio_Workflow.py"))
            if os.path.exists(script_src):
                resolve_root = os.path.dirname(target_lut)
                for folder in ("Color", "Utility"):
                    scripts_dest = os.path.join(resolve_root, "Fusion", "Scripts", folder)
                    os.makedirs(scripts_dest, exist_ok=True)
                    shutil.copy2(script_src, os.path.join(scripts_dest, "ChromaPro_Studio_Workflow.py"))

            # 3. Install OFX Bundle
            if self.opt_ofx.get() and os.path.exists(ofx_src):
                self._update_status("Installing OpenFX Bundle...", 85)
                try:
                    os.makedirs(target_ofx, exist_ok=True)
                    dest_ofx = os.path.join(target_ofx, "ChromaPro.ofx.bundle")
                    if os.path.exists(dest_ofx): shutil.rmtree(dest_ofx)
                    shutil.copytree(ofx_src, dest_ofx)
                except Exception as ofx_err:
                    print(f"Notice: OFX system install skipped ({ofx_err}), LUTs and DCTL successfully installed.")

            self._update_status("Installation complete!", 100)
            self.after(200, self._show_success_dialog)

        except Exception as e:
            self._update_status(f"Error: {e}", 0)
            self.after(0, lambda: messagebox.showerror("Installation Failed", f"An error occurred:\n{e}"))
            self.after(0, lambda: self.install_btn.config(state="normal", text="RETRY INSTALLATION"))

    def _update_status(self, text, progress_val):
        self.after(0, lambda: self.status_lbl.config(text=text))
        self.after(0, lambda: self.progress.configure(value=progress_val))

    def _show_success_dialog(self):
        self.install_btn.config(state="normal", text="INSTALLATION COMPLETE", bg="#10B981")
        msg = (
            "Chroma Pro was successfully installed!\n\n"
            "Next Steps in DaVinci Resolve:\n"
            "1. Open DaVinci Resolve.\n"
            "2. Go to Project Settings -> Color Management -> Click 'Update Lists'.\n"
            "3. On the Color Page, right-click on any node -> DCTL -> 'Chroma_Pro'.\n"
            "4. Your Apple Log (iPhone 15/16 Pro), Sony, Canon, or RAW clip will instantly transform with full interactive controls!"
        )
        messagebox.showinfo("Installation Complete", msg)

if __name__ == "__main__":
    app = ChromaInstallerApp()
    app.mainloop()
