"""
Packaging and Distribution Tool for Chroma Pro
Creates:
1. OpenFX Bundle directory hierarchy: ChromaPro.ofx.bundle/
2. Standalone DaVinci Resolve LUT & DCTL pack: Chroma_LUTs_DaVinci/
"""

import os
import shutil

BASE_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
DIST_DIR = os.path.join(BASE_DIR, "dist")
BUNDLE_DIR = os.path.join(DIST_DIR, "ChromaPro.ofx.bundle")
CONTENTS_DIR = os.path.join(BUNDLE_DIR, "Contents")
LUTS_DIR = os.path.join(BASE_DIR, "assets", "LUTs")
DCTL_DIR = os.path.join(BASE_DIR, "dctl")

def package():
    print(f"Creating distribution packages in: {DIST_DIR}")
    os.makedirs(DIST_DIR, exist_ok=True)

    # 1. OpenFX Bundle Architecture
    win64_dir = os.path.join(CONTENTS_DIR, "Win64")
    macos_dir = os.path.join(CONTENTS_DIR, "MacOS")
    linux_dir = os.path.join(CONTENTS_DIR, "Linux-x86-64")
    res_dir = os.path.join(CONTENTS_DIR, "Resources", "LUTs")

    os.makedirs(win64_dir, exist_ok=True)
    os.makedirs(macos_dir, exist_ok=True)
    os.makedirs(linux_dir, exist_ok=True)
    os.makedirs(res_dir, exist_ok=True)

    # Create macOS Info.plist
    info_plist = os.path.join(CONTENTS_DIR, "Info.plist")
    with open(info_plist, "w", encoding="utf-8") as f:
        f.write("""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>English</string>
    <key>CFBundleExecutable</key>
    <string>ChromaPro.ofx</string>
    <key>CFBundleIdentifier</key>
    <string>com.chromalab.chromapro</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>ChromaPro</string>
    <key>CFBundlePackageType</key>
    <string>BNDL</string>
    <key>CFBundleSignature</key>
    <string>????</string>
    <key>CFBundleVersion</key>
    <string>1.0</string>
</dict>
</plist>
""")
    print("  [+] Created Info.plist for macOS bundle")

    # Copy LUTs into bundle
    if os.path.exists(LUTS_DIR):
        for item in os.listdir(LUTS_DIR):
            s = os.path.join(LUTS_DIR, item)
            d = os.path.join(res_dir, item)
            if os.path.isdir(s):
                if os.path.exists(d): shutil.rmtree(d)
                shutil.copytree(s, d)
            else:
                shutil.copy2(s, d)
        print("  [+] Synchronized all 3D LUT assets into bundle Resources")

    # 2. Standalone DaVinci Resolve Direct Installation Pack
    standalone_dir = os.path.join(DIST_DIR, "DaVinci_Resolve_Pack")
    standalone_luts = os.path.join(standalone_dir, "LUT", "ChromaPro")
    standalone_dctl = os.path.join(standalone_dir, "LUT")
    os.makedirs(standalone_luts, exist_ok=True)

    if os.path.exists(LUTS_DIR):
        for item in os.listdir(LUTS_DIR):
            s = os.path.join(LUTS_DIR, item)
            d = os.path.join(standalone_luts, item)
            if os.path.isdir(s):
                if os.path.exists(d): shutil.rmtree(d)
                shutil.copytree(s, d)
            else:
                shutil.copy2(s, d)

    dctl_file = os.path.join(DCTL_DIR, "Chroma_Pro.dctl")
    if os.path.exists(dctl_file):
        shutil.copy2(dctl_file, os.path.join(standalone_dctl, "Chroma_Pro.dctl"))
        print("  [+] Packaged Chroma_Pro.dctl with GPU acceleration")

    print("\nPackage generation complete! Ready for DaVinci Resolve installation.")

if __name__ == "__main__":
    package()
