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

# 1. Crear directorios de DaVinci Resolve si no existen
mkdir -p "${RESOLVE_LUT_DIR}/ChromaPro"

# 2. Instalar LUTs
echo "[+] Instalando 30 Conversion LUTs (Apple iPhone Log, Sony, Canon...)..."
echo "[+] Instalando 65 Creative LUTs (Commercial, Ethereal Green, Cinema Warm...)..."
echo "[+] Instalando 13 Finishing Profiles..."

if [ -d "${BASE_DIR}/dist/DaVinci_Resolve_Pack/LUT/ChromaPro" ]; then
    cp -R "${BASE_DIR}/dist/DaVinci_Resolve_Pack/LUT/ChromaPro/"* "${RESOLVE_LUT_DIR}/ChromaPro/"
    xattr -cr "${RESOLVE_LUT_DIR}/ChromaPro" 2>/dev/null || true
    echo "[OK] LUTs instalados exitosamente en: ${RESOLVE_LUT_DIR}/ChromaPro"
fi

# 3. Instalar Chroma_Pro.dctl (Aceleracion Metal nativa)
if [ -f "${BASE_DIR}/dctl/Chroma_Pro.dctl" ]; then
    cp "${BASE_DIR}/dctl/Chroma_Pro.dctl" "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
    xattr -cr "${RESOLVE_LUT_DIR}/Chroma_Pro.dctl" 2>/dev/null || true
    echo "[OK] Plugin DCTL con aceleracion Apple Metal instalado en: ${RESOLVE_LUT_DIR}/Chroma_Pro.dctl"
fi

# 4. Instalar OpenFX Bundle en /Library/OFX/Plugins/ (Ruta estandar de DaVinci Resolve)
if [ -d "${BASE_DIR}/dist/ChromaPro.ofx.bundle" ]; then
    echo "[+] Instalando Plugin OpenFX para Effects Library / Video Plugins..."
    
    # Intentar copiar a /Library/OFX/Plugins (si no tiene permisos, pide sudo)
    if [ -w "${OFX_SYSTEM_DIR}" ]; then
        cp -R "${BASE_DIR}/dist/ChromaPro.ofx.bundle" "${OFX_SYSTEM_DIR}/"
        xattr -cr "${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle" 2>/dev/null || true
        echo "[OK] Plugin OpenFX instalado en: ${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
    else
        echo "[i] Copiando a /Library/OFX/Plugins (se pueden requerir permisos de administrador)..."
        sudo mkdir -p "${OFX_SYSTEM_DIR}"
        sudo cp -R "${BASE_DIR}/dist/ChromaPro.ofx.bundle" "${OFX_SYSTEM_DIR}/"
        sudo xattr -cr "${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
        echo "[OK] Plugin OpenFX instalado exitosamente en: ${OFX_SYSTEM_DIR}/ChromaPro.ofx.bundle"
    fi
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
echo ""
