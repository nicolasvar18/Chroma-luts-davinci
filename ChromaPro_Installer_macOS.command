#!/usr/bin/env bash
# Double-click launcher for macOS Finder
cd "$(dirname "$0")"

if command -v python3 &>/dev/null; then
    python3 installer_app.py
elif command -v python &>/dev/null; then
    python installer_app.py
else
    # Fallback to automated bash installer
    bash installers/install_mac.sh
fi
