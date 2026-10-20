#!/usr/bin/env bash
# =============================================================================
# Chroma Pro - macOS Double-Click Launcher with Gatekeeper Fix
# =============================================================================

DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR"

# Quitar cuarentena de Apple automáticamente a todos los archivos
echo "Desbloqueando atributos de seguridad de macOS..."
xattr -cr "$DIR" 2>/dev/null || true

if [ -f "$DIR/install_mac.sh" ]; then
    bash "$DIR/install_mac.sh"
elif [ -f "$DIR/installers/install_mac.sh" ]; then
    bash "$DIR/installers/install_mac.sh"
elif command -v python3 &>/dev/null; then
    python3 "$DIR/installer_app.py"
elif command -v python &>/dev/null; then
    python "$DIR/installer_app.py"
else
    echo "[!] No se encontro un ejecutor compatible en este Mac."
fi
