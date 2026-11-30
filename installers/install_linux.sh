#!/usr/bin/env bash
# =============================================================================
# Chroma Pro - Linux Installer for DaVinci Resolve
# =============================================================================

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BASE_DIR="${SCRIPT_DIR}/.."
RESOLVE_LUT_DIR="${HOME}/.local/share/DaVinciResolve/LUT"
RESOLVE_SCRIPTS_COLOR="${HOME}/.local/share/DaVinciResolve/Fusion/Scripts/Color"
RESOLVE_SCRIPTS_UTIL="${HOME}/.local/share/DaVinciResolve/Fusion/Scripts/Utility"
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

WORKFLOW_SRC="${BASE_DIR}/tools/ChromaPro_Studio_Workflow.py"
if [ ! -f "${WORKFLOW_SRC}" ]; then WORKFLOW_SRC="${BASE_DIR}/dist/DaVinci_Resolve_Pack/Scripts/ChromaPro_Studio_Workflow.py"; fi
if [ -f "${WORKFLOW_SRC}" ]; then
    mkdir -p "${RESOLVE_SCRIPTS_COLOR}" "${RESOLVE_SCRIPTS_UTIL}"
    cp "${WORKFLOW_SRC}" "${RESOLVE_SCRIPTS_COLOR}/ChromaPro_Studio_Workflow.py"
    cp "${WORKFLOW_SRC}" "${RESOLVE_SCRIPTS_UTIL}/ChromaPro_Studio_Workflow.py"
    chmod +x "${RESOLVE_SCRIPTS_COLOR}/ChromaPro_Studio_Workflow.py" "${RESOLVE_SCRIPTS_UTIL}/ChromaPro_Studio_Workflow.py"
    echo "[OK] Script multicapa instalado en Workspace -> Scripts -> Color -> ChromaPro_Studio_Workflow"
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
