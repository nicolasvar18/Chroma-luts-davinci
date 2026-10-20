# Chroma Pro - Plugin Suite para DaVinci Resolve
*(Equivalente de Alto Rendimiento a ToneLab Chroma para Windows, macOS y Linux)*

[![Latest Release](https://img.shields.io/github/v/release/nicolasvar18/Chroma-luts-davinci?color=orange&label=Version)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20macOS%20%7C%20Linux-blue)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![DaVinci Resolve](https://img.shields.io/badge/DaVinci%20Resolve-17%20%7C%2018%20%7C%2019%20Studio-orange)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)

> ### 📥 [Descargar Instaladores Oficiales (GitHub Releases v1.0.0)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/tag/v1.0.0)
> * **Windows**: [`ChromaPro_Windows_Setup.exe`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_Windows_Setup.exe) (Instalador ejecutable de doble clic)
> * **macOS**: [`ChromaPro_macOS.zip`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_macOS.zip) (Universal 2: Apple Silicon M1/M2/M3/M4 + Intel)
> * **Linux**: [`ChromaPro_Linux.tar.gz`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_Linux.tar.gz)

**Chroma Pro** es un plugin profesional todo-en-uno para **DaVinci Resolve** diseñado para transformar material grabado en perfiles planos **LOG o RAW** (con soporte de máxima precisión para **Apple Log de iPhone 15/16 Pro**) a espacio de color estándar **Rec.709**, integrando además 65 LUTs creativas, 13 perfiles de acabado (*finishing*), grano fílmico analógico, halación óptica y controles avanzados de corrección de color en un único panel/nodo.

---

## 🚀 Características Principales

### 1. Conversión de Cámara Técnica (Log to Rec.709)
Normalización matemática con soporte de espacios de color amplios (Wide Color Gamut) y decodificación precisa:
* **Apple iPhone Log (iPhone 15 Pro, 15 Pro Max, iPhone 16 Pro, ProRes Log y Blackmagic Camera App)**:
  * Curva híbrida parabólica/logarítmica según el *Apple Log Profile White Paper*.
  * Matriz de transformación de espacio de color **ITU-R BT.2020 a Rec.709**.
  * Mapeo de salida a **Rec.709 Gamma 2.4 / Gamma 2.2 / BT.1886**.
* **Sony**: S-Log3 (S-Gamut3.Cine), S-Log3 (BT.2020), S-Log2.
* **Canon**: C-Log, C-Log2 (Cinema Gamut), C-Log3 (Cinema Gamut y BT.2020).
* **Panasonic**: V-Log (V-Gamut).
* **Blackmagic Design**: Film Gen 5, Film Gen 4 (Pocket Cinema Camera 4K/6K, URSA Mini Pro).
* **Fujifilm**: F-Log, F-Log2 (F-Gamut).
* **DJI**: D-Log, D-Log M (Drones y Osmo Pocket 3 / Action 4).
* **ARRI**: LogC3 (EI 800), LogC4 (ALEXA 35).
* **RED**: Log3G10 (REDWideGamutRGB).
* **Nikon**: N-Log (N-Gamut).

---

## 🎛️ Módulos y Controles del Inspector

El plugin recrea la arquitectura exacta del panel inspector de ToneLab Chroma en 11 secciones:

```
[Material Log / RAW]
        │
        ▼
1.  LUTs (Conversion Log -> Rec709 + Creative LUT + Botones Prev/Next)
        │
        ▼
2.  Basic Adjustments (Exposure EV, Temp, Tint, Contrast, Bleach Bypass, Fade)
        │
        ▼
3.  Black & White Point (Control fino de punto negro y blanco con Color Mode)
        │
        ▼
4.  Custom LUT (Cargador dinámico de archivos .cube externos)
        │
        ▼
5.  Finishing Tones (13 perfiles de acabado Hollywood)
        │
        ▼
6.  Skin Tones (Aislamiento vectorial y protección de tono de piel)
        │
        ▼
7.  Split Toning (Tintado selectivo en sombras y altas luces)
        │
        ▼
8.  Color Punch (Refuerzo selectivo de sectores cromáticos)
        │
        ▼
9.  Advanced Vignette (Viñeta anamórfica/esférica con centro X/Y)
        │
        ▼
10. Film Grain (Grano procedural adaptativo ponderado por zonas tonales)
        │
        ▼
11. Halation (Sangrado rojizo/cálido en altas luces con dispersión óptica)
        │
        ▼
[Salida Master Rec.709]
```

### Detalle de Módulos:

| Módulo | Controles |
| :--- | :--- |
| **LUTs** | `Conversion LUT`, `Conversion output`, `Creative LUT` (65 looks), `Prev LUT`, `Next LUT`, `Intensity` (0 - 200%). |
| **Basic Adjustments** | `Enable`, `Exposure` (EV), `Temperature`, `Tint`, `Saturation`, `Contrast`, `Highlights`, `Fade` (Matte Blacks), `Colour Richness` (Vibrancia), `Bleach Bypass` (Retención de plata), `Intensity`, `Reset Basic Adjustments`. |
| **Black & White Point** | `Enable`, `Preset` (Custom, Deep Film Blacks, Soft Shadows, Super Clean Whites), `Black Point`, `White Point`, `Color Mode` (Normal, Luma Only, Hue Preserved), `Intensity`, `Reset Black White Point`. |
| **Custom LUT** | `File Name`, `Load Custom LUT...`, `Prev LUT`, `Next LUT`, `Intensity`. |
| **Finishing Tones** | `Enable`, `Profile` (13 perfiles: Hollywood Glow, Gold Mist, Deep Teal & Orange, Kodak 2383, Pastel Dream, etc.), `Intensity`. |
| **Split Toning** | `Enable`, `Highlight Hue/Sat`, `Shadow Hue/Sat`, `Balance`, `Intensity`. |
| **Skin Tones** | `Enable`, `Skin Preset` (Natural Warmth, Golden Glow, Fair Skin, Deep Tone, Rose Tint), `Skin Protection`, `Skin Hue Shift`, `Skin Smoothness`, `Intensity`. |
| **Color Punch** | `Enable`, `Preset` (Vivid Punch, Deep Reds, Ocean Pop, Foliage Boost, Sunset Glow), `Red/Green/Blue/Cyan/Magenta/Yellow Boosts`, `Intensity`. |
| **Advanced Vignette** | `Enable`, `Amount`, `Size`, `Feather`, `Roundness`, `Center X / Y`. |
| **Film Grain** | `Enable`, `Preset` (8mm Vintage, 16mm Indie, 35mm Fine, 35mm Dirty, 65mm Ultra-Clean), `Size`, `Roughness`, `Shadows`, `Midtones`, `Highlights`, `Intensity`. |
| **Halation** | `Enable`, `Preset` (Subtle 35mm, Classic Kodak 2383, 16mm Red Glow, Dream Bleed), `Threshold`, `Spread`, `Smoothness`, `Inner Glow`, `Intensity`. |

---

## 📦 Colección de LUTs Incluida

* **30 Conversion LUTs (3D 33x33x33 `.cube`)**:
  * `Apple_iPhone_Log_to_Rec709.cube`
  * `Apple_iPhone_Log_to_Rec709_Standard.cube`
  * `Sony_SLog3_SGamut3Cine_to_Rec709.cube`
  * `Sony_SLog3_BT2020_to_Rec709.cube`
  * `Canon_CLog3_CinemaGamut_to_Rec709.cube`
  * `Panasonic_VLog_VGamut_to_Rec709.cube`
  * `BMD_Film_Gen5_to_Rec709.cube`
  * `Fujifilm_FLog2_to_Rec709.cube`
  * `DJI_DLog_to_Rec709.cube`
  * `ARRI_LogC4_to_Rec709.cube`
  * `RED_Log3G10_RWG_to_Rec709.cube`
  * y más.

* **65 Creative Looks (3D 33x33x33 `.cube`)**:
  * **Commercial (12 LUTs)**: Look limpio de alta gama para publicidad y YouTube.
  * **Ethereal Green (5 LUTs)**: Verdes orgánicos esmeralda y tonos piel cuidados.
  * **Cinema Warm (10 LUTs)**: Estilo atardecer cálido y ámbar cinematográfico.
  * **Cinema Blue (10 LUTs)**: Tonos fríos y teals de ciencia ficción/thriller.
  * **Terra Tones (13 LUTs)**: Terracota, tonos tierra, olivas y negros mate.
  * **Signature Creative (15 LUTs)**: Densidad analógica estilo Kodak 2383.

* **13 Finishing Profiles (3D 33x33x33 `.cube`)**:
  * Perfiles maestros de cohesión cromática para unificar secuencias completas.

---

## 💻 Instalación y Uso

### Método 1: Instalación con los Ejecutables de Releases (Recomendado)

Descarga el paquete para tu sistema operativo desde [GitHub Releases v1.0.0](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/tag/v1.0.0):

#### 🪟 En Windows:
1. Descarga [`ChromaPro_Windows_Setup.exe`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_Windows_Setup.exe).
2. Haz doble clic en el instalador y presiona **"Instalar Chroma Pro Suite"**.
3. El instalador detecta automáticamente DaVinci Resolve e instala:
   * El plugin OpenFX en `C:\Program Files\Common Files\OFX\Plugins\ChromaPro.ofx.bundle`.
   * El plugin DCTL con aceleración GPU CUDA en la carpeta DCTL de Resolve.
   * La colección completa de 108 LUTs en la carpeta LUT de Resolve.

####  En macOS (Apple Silicon M1/M2/M3/M4 e Intel):
1. Descarga y descomprime [`ChromaPro_macOS.zip`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_macOS.zip).
2. **Importante (Desbloqueo de Gatekeeper / Cuarentena de macOS):**
   Al ser una descarga web, macOS puede mostrar el aviso *"La aplicación está dañada y debería trasladarse al basurero"*. Para quitar la cuarentena de Apple en 1 segundo:
   * Abre la **Terminal** de Mac.
   * Escribe `xattr -cr ` (con un espacio al final) y **arrastra la carpeta descomprimida `ChromaPro_macOS` a la Terminal**.
   * Presiona **Enter**.
   *(O ejecuta directamente: `xattr -cr ~/Downloads/ChromaPro_macOS`)*.
3. Haz doble clic en `ChromaPro_Installer_macOS.command`.
4. Se instalará el plugin OpenFX Universal 2 compilado para Mac en `/Library/OFX/Plugins/ChromaPro.ofx.bundle`, además de las LUTs y el DCTL con soporte nativo de **Apple Metal**.

#### 🐧 En Linux:
1. Descarga y extrae [`ChromaPro_Linux.tar.gz`](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/download/v1.0.0/ChromaPro_Linux.tar.gz).
2. Abre la carpeta en la Terminal y ejecuta:
   ```bash
   bash installers/install_linux.sh
   ```

---

### Cómo Usarlo dentro de DaVinci Resolve

1. Abre **DaVinci Resolve**.
2. Ve al menú superior **File** -> **Project Settings** -> **Color Management** y pulsa el botón **"Update Lists"** (para refrescar las LUTs y DCTLs recién instalados).
3. Ve a la **página de Color** (*Color Page*).
4. Crea un nuevo nodo en tu clip grabado en Log (por ejemplo, de tu iPhone).
5. **Opción A (Plugin DCTL con todos los sliders):**
   * Haz clic derecho sobre el nodo -> **DCTL** -> Selecciona **`Chroma_Pro`**.
   * En el panel de parámetros del nodo tendrás acceso inmediato a todos los controles (Conversión de cámara, Look, Exposición, Contraste, Puntos de blanco/negro, etc.).
6. **Opción B (Efecto OpenFX):**
   * Abre la librería de efectos (**Effects Library**) y busca **Chroma Pro**. Arrástralo a tu nodo.
7. **Opción C (LUTs individuales):**
   * Abre la pestaña **LUTs** en la esquina superior izquierda -> carpeta **ChromaPro** y arrastra cualquier LUT directamente a tus nodos.

---

## 🛠️ Compilación desde el Código Fuente (OpenFX C++)

Para compilar el binario `.ofx`:

```bash
mkdir build
cd build
cmake ..
cmake --build . --config Release
```

El script de post-compilación generará la estructura completa:
`ChromaPro.ofx.bundle/Contents/Win64/ChromaPro.ofx` (o `MacOS` / `Linux-x86-64`) junto con sus recursos embebidos.
