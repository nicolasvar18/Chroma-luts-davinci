#!/usr/bin/env bash
# =============================================================================
# Chroma Pro - Linux Installer for DaVinci Resolve
# =============================================================================

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BASE_DIR="${SCRIPT_DIR}/.."
RESOLVE_LUT_DIR="${HOME}/.local/share/DaVinciResolve/LUT"
OFX_USER_DIR="${HOME}/.local/share/OFX/Plugins"

echo "========================================================================="
echo "               CHROMA PRO - INSTALADOR PARA LINUX"
echo "========================================================================="
echo ""

mkdir -p "${RESOLVE_LUT_DIR}/ChromaPro"

echo "[+] Instalando coleccion de LUTs..."
cp -R "${BASE_DIR}/dist/DaVinci_Resolve_Pack/LUT/ChromaPro/"* "${RESOLVE_LUT_DIR}/ChromaPro/"
echo "[OK] LUTs instalados en: ${RESOLVE_LUT_DIR}/ChromaPro"

if [ -f "${BASE_DIR}/dctl/Chroma_Pro.dctl" ]; then
    cp "${BASE_DIR}/dctl/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    echo "[OK] Plugin DCTL con aceleracion OpenCL/CUDA instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
fi

mkdir -p "${OFX_USER_DIR}"
if [ -d "${BASE_DIR}/dist/ChromaPro.ofx.bundle" ]; then
    cp -R "${BASE_DIR}/dist/ChromaPro.ofx.bundle" "${OFX_USER_DIR}/"
    echo "[OK] Bundle OpenFX instalado en: ${OFX_USER_DIR}/ChromaPro.ofx.bundle"
fi

echo ""
echo "========================================================================="
echo "                   INSTALACION COMPLETADA EN LINUX"
echo "========================================================================="
echo ""
