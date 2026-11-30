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

# Desactivar bloqueo de cuarentena de Apple Gatekeeper
echo "[*] Limpiando atributos de cuarentena de macOS (Gatekeeper)..."
xattr -cr "${SCRIPT_DIR}" 2>/dev/null || true
xattr -cr "${BASE_DIR}" 2>/dev/null || true

# Detect dist directory location
DIST_DIR=""
if [ -d "${SCRIPT_DIR}/dist" ]; then
    DIST_DIR="${SCRIPT_DIR}/dist"
elif [ -d "${BASE_DIR}/dist" ]; then
    DIST_DIR="${BASE_DIR}/dist"
elif [ -d "${SCRIPT_DIR}/../dist" ]; then
    DIST_DIR="${SCRIPT_DIR}/../dist"
fi

# 1. Crear directorios de DaVinci Resolve si no existen
mkdir -p "${RESOLVE_LUT_DIR}/ChromaPro"

# 2. Instalar LUTs
echo "[+] Instalando 51 Conversion LUTs (Apple iPhone Log, Sony, Canon, ARRI, RED...)..."
echo "[+] Instalando 65 Creative LUTs (Commercial, Ethereal Green, Cinema Warm...)..."
echo "[+] Instalando 16 Movie References + 13 Finishing Profiles..."

if [ -n "${DIST_DIR}" ] && [ -d "${DIST_DIR}/DaVinci_Resolve_Pack/LUT/ChromaPro" ]; then
    cp -R "${DIST_DIR}/DaVinci_Resolve_Pack/LUT/ChromaPro/"* "${RESOLVE_LUT_DIR}/ChromaPro/"
    xattr -cr "${RESOLVE_LUT_DIR}/ChromaPro" 2>/dev/null || true
    echo "[OK] LUTs instalados exitosamente en: ${RESOLVE_LUT_DIR}/ChromaPro"
elif [ -d "${BASE_DIR}/assets/LUTs" ]; then
    cp -R "${BASE_DIR}/assets/LUTs/"* "${RESOLVE_LUT_DIR}/ChromaPro/"
    xattr -cr "${RESOLVE_LUT_DIR}/ChromaPro" 2>/dev/null || true
    echo "[OK] LUTs instalados exitosamente en: ${RESOLVE_LUT_DIR}/ChromaPro"
fi

# 3. Instalar Chroma_Pro.dctl (Aceleracion Metal nativa)
if [ -n "${DIST_DIR}" ] && [ -f "${DIST_DIR}/DaVinci_Resolve_Pack/LUT/Chroma_Pro.dctl" ]; then
    cp "${DIST_DIR}/DaVinci_Resolve_Pack/LUT/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    xattr -cr "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl" 2>/dev/null || true
    echo "[OK] Plugin DCTL con aceleracion Apple Metal instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
elif [ -f "${BASE_DIR}/dctl/Chroma_Pro.dctl" ]; then
    cp "${BASE_DIR}/dctl/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    xattr -cr "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl" 2>/dev/null || true
    echo "[OK] Plugin DCTL con aceleracion Apple Metal instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
elif [ -f "${SCRIPT_DIR}/dctl/Chroma_Pro.dctl" ]; then
    cp "${SCRIPT_DIR}/dctl/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    xattr -cr "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl" 2>/dev/null || true
    echo "[OK] Plugin DCTL con aceleracion Apple Metal instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
fi

# 4. Instalar OpenFX Bundle en /Library/OFX/Plugins/ (Ruta estandar de DaVinci Resolve)
OFX_SRC=""
if [ -d "${BASE_DIR}/build/ChromaPro.ofx.bundle" ]; then
    OFX_SRC="${BASE_DIR}/build/ChromaPro.ofx.bundle"
elif [ -n "${DIST_DIR}" ] && [ -d "${DIST_DIR}/ChromaPro.ofx.bundle" ]; then
    OFX_SRC="${DIST_DIR}/ChromaPro.ofx.bundle"
elif [ -d "${BASE_DIR}/dist/ChromaPro.ofx.bundle" ]; then
    OFX_SRC="${BASE_DIR}/dist/ChromaPro.ofx.bundle"
fi

if [ -n "${OFX_SRC}" ]; then
    echo "[+] Instalando Plugin OpenFX para Effects Library / Video Plugins..."
    
    # Intentar copiar a /Library/OFX/Plugins (si no tiene permisos, pide sudo)
    if [ -w "${OFX_SYSTEM_DIR}" ]; then
        mkdir -p "${OFX_SYSTEM_DIR}"
        cp -R "${OFX_SRC}" "${OFX_SYSTEM_DIR}/"
        xattr -cr "${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle" 2>/dev/null || true
        echo "[OK] Plugin OpenFX instalado en: ${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
    else
        echo "[i] Copiando a /Library/OFX/Plugins (se requieren permisos de administrador)..."
        sudo mkdir -p "${OFX_SYSTEM_DIR}"
        sudo cp -R "${OFX_SRC}" "${OFX_SYSTEM_DIR}/"
        sudo xattr -cr "${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
        echo "[OK] Plugin OpenFX instalado exitosamente en: ${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
    fi
fi

# 5. Instalar Script de Flujo de Nodos Automático para DaVinci Resolve
RESOLVE_SCRIPTS_COLOR="${HOME}/Library/Application Support/Blackmagic Design/DaVinci Resolve/Fusion/Scripts/Color"
RESOLVE_SCRIPTS_UTIL="${HOME}/Library/Application Support/Blackmagic Design/DaVinci Resolve/Fusion/Scripts/Utility"
WORKFLOW_SRC="${BASE_DIR}/tools/ChromaPro_Studio_Workflow.py"

if [ -f "${WORKFLOW_SRC}" ]; then
    echo "[+] Instalando Chroma Pro Studio Workflow en el menu de DaVinci Resolve..."
    mkdir -p "${RESOLVE_SCRIPTS_COLOR}" "${RESOLVE_SCRIPTS_UTIL}"
    cp "${WORKFLOW_SRC}" "${RESOLVE_SCRIPTS_COLOR}/ChromaPro_Studio_Workflow.py"
    cp "${WORKFLOW_SRC}" "${RESOLVE_SCRIPTS_UTIL}/ChromaPro_Studio_Workflow.py"
    chmod +x "${RESOLVE_SCRIPTS_COLOR}/ChromaPro_Studio_Workflow.py" "${RESOLVE_SCRIPTS_UTIL}/ChromaPro_Studio_Workflow.py"
    xattr -cr "${RESOLVE_SCRIPTS_COLOR}/ChromaPro_Studio_Workflow.py" 2>/dev/null || true
    echo "[OK] Script de flujo instalado en: Workspace -> Scripts -> Color -> ChromaPro_Studio_Workflow"
fi

echo ""
echo "========================================================================="
echo "                   INSTALACION COMPLETADA EN MACOS"
echo "========================================================================="
echo ""
echo "Para usarlo en DaVinci Resolve:"
echo "1. Abre DaVinci Resolve -> Preferences -> Video Plugins (verifica que Chroma Pro este activo)."
echo "2. En la pagina Color:"
echo "   - Opción 1: En la pestaña 'Effects' -> 'Library', busca 'Chroma Pro' y arrastralo al nodo."
echo "   - Opción 2: Clic derecho en el nodo -> DCTL -> 'Chroma_Pro' (tiempo real en Apple Metal)."
echo "   - Opción 3: Menu superior 'Workspace' -> 'Scripts' -> 'Color' -> 'ChromaPro_Studio_Workflow'"
echo "     (Genera el arbol de 6 nodos profesional y aplica looks de cine en lote)."
echo ""
