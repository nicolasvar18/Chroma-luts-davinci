#!/usr/bin/env bash
# =============================================================================
# Chroma Pro - macOS Installer for DaVinci Resolve
# =============================================================================

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BASE_DIR="${SCRIPT_DIR}/.."
RESOLVE_LUT_DIR="${HOME}/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT"
OFX_SYSTEM_DIR="/Library/OFX/Plugins"
OFX_USER_DIR="${HOME}/Library/OFX/Plugins"

echo "========================================================================="
echo "               CHROMA PRO - INSTALADOR PARA MAC (macOS)"
echo "========================================================================="
echo ""

# 1. Crear directorios de DaVinci Resolve si no existen
mkdir -p "${RESOLVE_LUT_DIR}/ChromaPro"

# 2. Instalar LUTs
echo "[+] Instalando 30 Conversion LUTs (Apple iPhone Log, Sony, Canon...)..."
echo "[+] Instalando 65 Creative LUTs (Commercial, Ethereal Green, Cinema Warm...)..."
echo "[+] Instalando 13 Finishing Profiles..."

cp -R "${BASE_DIR}/dist/DaVinci_Resolve_Pack/LUT/ChromaPro/"* "${RESOLVE_LUT_DIR}/ChromaPro/"
echo "[OK] LUTs instalados exitosamente en: ${RESOLVE_LUT_DIR}/ChromaPro"

# 3. Instalar Chroma_Pro.dctl (Aceleracion Metal nativa)
if [ -f "${BASE_DIR}/dctl/Chroma_Pro.dctl" ]; then
    cp "${BASE_DIR}/dctl/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    echo "[OK] Plugin DCTL con aceleracion Apple Metal instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
fi

# 4. Instalar OpenFX Bundle
mkdir -p "${OFX_USER_DIR}"
if [ -d "${BASE_DIR}/dist/ChromaPro.ofx.bundle" ]; then
    cp -R "${BASE_DIR}/dist/ChromaPro.ofx.bundle" "${OFX_USER_DIR}/"
    echo "[OK] Bundle OpenFX instalado en: ${OFX_USER_DIR}/ChromaPro.ofx.bundle"
fi

echo ""
echo "========================================================================="
echo "                   INSTALACION COMPLETADA EN MACOS"
echo "========================================================================="
echo ""
echo "Para usarlo en DaVinci Resolve:"
echo "1. Abre DaVinci Resolve -> Settings -> Color Management -> Haz clic en 'Update Lists'."
echo "2. En la pagina Color, haz clic derecho sobre un nodo -> DCTL -> 'Chroma_Pro'."
echo "3. Disfruta de la transformacion nativa de Apple Log (iPhone 15/16 Pro) a Rec.709 y todos los controles!"
echo ""
