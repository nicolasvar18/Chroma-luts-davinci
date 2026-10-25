# Chroma Pro — Plugin de Color para DaVinci Resolve
*(Conversión de cámara Log → Rec.709, 65 looks creativos, 13 acabados, grano, halación y más. Windows, macOS y Linux)*

[![Latest Release](https://img.shields.io/github/v/release/nicolasvar18/Chroma-luts-davinci?color=orange&label=Version)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20macOS%20%7C%20Linux-blue)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![DaVinci Resolve](https://img.shields.io/badge/DaVinci%20Resolve-17%20%7C%2018%20%7C%2019%20%7C%2020-orange)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)

> ### 📥 [Descargar la última versión — v1.0.4 (GitHub Releases)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
> * **Windows**: `ChromaPro_Windows_Setup.exe` (instalador de doble clic)
> * **macOS**: `ChromaPro_macOS.zip` (Universal 2: Apple Silicon + Intel)
> * **Linux**: `ChromaPro_Linux.tar.gz`

**Chroma Pro** convierte material **LOG** (con soporte de máxima precisión para **Apple Log de iPhone 15/16/17 Pro**) a **Rec.709** y añade en un solo nodo todo lo que necesitas para un acabado cinematográfico: 65 LUTs creativas, 13 perfiles de *finishing*, protección de piel, split toning, color punch, viñeta, grano fílmico y halación óptica real.

---

## 🆕 Novedades de la v1.0.4

Esta versión reescribe el plugin de arriba abajo respecto a la v1.0.3:

* **Render en GPU**: Metal en macOS (Apple Silicon e Intel) y OpenCL en Windows/Linux. Un frame 4K con todos los módulos y halación tarda ~6 ms en un M1 Pro; la reproducción es fluida como en los plugins GPU nativos. Si la GPU no está disponible cae a la ruta CPU multihilo.
* **Un único motor de color** en C++ para el plugin OpenFX, el DCTL y los archivos `.cube`: lo que ves en uno es exactamente lo que dan los otros.
* **Curvas de cámara corregidas** con las fórmulas publicadas por cada fabricante y matrices de gamut calculadas desde los primarios oficiales. Nuevo mapeo tonal (gris 18 % al 41 %, blanco 90 % al 85 %, hombro fílmico suave). *Conversion output* funciona de verdad (Gamma 2.4 / 2.2 / BT.709 escena / sRGB).
* **65 looks creativos distintos y con nombre** (Clean Daylight, Golden Hour, Teal Noir, Kodak 2383, Ektachrome…) sobre un motor con curvas por canal, brillo de medios tonos, saturación por zonas y ventanas de tono suaves. 13 perfiles de acabado rediseñados.
* **Halación real** con desenfoque, **grano procedural** con rugosidad, Skin Smoothness, Color Punch suave por vectores, split toning que conserva la luminancia, exposición y balance de blancos en luz lineal.
* **Custom LUT** con botón *Browse Folder…* (Finder / Explorador), carpeta, número de LUT, Prev/Next y soporte de `.cube` 3D y 1D.
* **Módulos desactivados al inicio** que se activan solos al tocar un control. **Interfaz en español o inglés** según el idioma de DaVinci Resolve.
* Corregidos el direccionamiento de píxeles del render, los presets aplicados dos veces, la intensidad del punto negro/blanco por encima de 100 % y el tamaño del grano en proxies.
* Suite de pruebas: motor de color, host OpenFX simulado con barrido de los 68 controles, DCTL contra C++ y GPU contra CPU (bit-exacto).

> **Windows con NVIDIA:** Resolve sólo usa la ruta OpenCL del plugin si en *Preferences → Memory and GPU → GPU processing mode* eliges **OpenCL**. En modo CUDA el plugin funciona pero en CPU.

---

## 🚀 Características

### 1. Conversión de cámara (Log → Rec.709)

| Fabricante | Perfiles | Gamut |
| :--- | :--- | :--- |
| **Apple** | iPhone Log (ProRes Log, Blackmagic Camera App, Final Cut Camera) | BT.2020 |
| **Sony** | S-Log3 | S-Gamut3.Cine |
| **Sony** | S-Log2 | S-Gamut |
| **Canon** | C-Log, C-Log2, C-Log3 | Rec.709 / Cinema Gamut |
| **Panasonic** | V-Log | V-Gamut |
| **Blackmagic** | Film Gen 5, Film Gen 4* | BMD Wide Gamut Gen 5 |
| **Fujifilm** | F-Log, F-Log2 | F-Gamut (BT.2020) |
| **DJI** | D-Log, D-Log M* | D-Gamut |
| **ARRI** | LogC3 (EI 800), LogC4 | AWG3 / AWG4 |
| **RED** | Log3G10 | REDWideGamutRGB |
| **Nikon** | N-Log | N-Gamut (BT.2020) |

\* BMD Film Gen 4 y DJI D-Log M no tienen curva publicada; se usan aproximaciones suaves (Gen 5 y una curva ajustada a la LUT oficial de DJI).

Salidas disponibles: **Rec.709 Gamma 2.4 (BT.1886)**, **Rec.709 Gamma 2.2**, **Rec.709 escena (OETF BT.709)** y **sRGB**.

### 2. Módulos del inspector (OpenFX)

```
[Material Log / RAW]
        │
        ▼
1.  LUTs                 Conversion LUT · Conversion output · Creative LUT (65) · Prev/Next · Intensity 0–200 %
2.  Basic Adjustments    Exposure (EV) · Temperature · Tint · Saturation · Contrast · Highlights · Fade · Colour Richness · Bleach Bypass
3.  Black & White Point  Preset · Black Point · White Point · Color Mode (Normal / Luma / Hue Preserved)
4.  Custom LUT           Browse Folder… (Finder/Explorador) · LUT Folder · LUT Number · LUT File · Prev/Next · Intensity
5.  Finishing Tones      13 perfiles · Intensity
6.  Split Tone           Highlight Hue/Sat · Shadow Hue/Sat · Balance
7.  Skin Tones           Preset · Skin Protection · Skin Hue Shift · Skin Smoothness
8.  Color Punch          Preset · Red / Yellow / Green / Cyan / Blue / Magenta Boost
9.  Advanced Vignette    Amount · Size · Feather · Roundness · Center X/Y
10. Film Grain           Preset · Size · Roughness · Shadows / Midtones / Highlights · Intensity
11. Halation             Preset · Threshold · Spread · Smoothness · Inner Glow · Intensity
        │
        ▼
[Salida Rec.709]
```

Los módulos 1–8 son transformaciones de color puras y se hornean en una sola LUT 3D; los módulos 9–11 son espaciales y se calculan por píxel (la halación hace un desenfoque real de las altas luces).

Todos los módulos empiezan **desactivados**: al mover cualquiera de sus controles o elegir un preajuste el módulo se activa solo. La interfaz aparece **en español** cuando DaVinci Resolve está configurado en español (Preferences → User → UI Settings → Language) y en inglés en cualquier otro caso; el idioma se lee al cargar el plugin, así que hay que reiniciar Resolve tras cambiarlo.

### 3. Colección de LUTs `.cube` (33³)

* **51 Conversion LUTs**: 17 perfiles × 3 codificaciones (`Gamma 2.4`, `_Gamma22`, `_sRGB`).
* **65 Creative Looks**, cada uno con nombre y propósito (ningún par es igual). El motor combina curvas por canal (slope / offset / power), brillo de medios tonos, contraste pivotado, pie y hombro, ventanas de tono, tintes por zona que preservan la luminancia y los blancos, densidad fílmica y saturación por zonas:
  * **Commercial (12)** — entrevistas, producto, YouTube: Clean Daylight, Soft Beauty, Crisp Studio, Warm Interview, Cool Tech, Punchy Social, Matte Lifestyle, Bright Airy, Rich Product, Magazine Glow, Night Neon, Pastel Pop.
  * **Ethereal Green (5)** — naturaleza y viajes: Emerald Forest, Jade Mist, Mossy Film, Spring Fresh, Teal Jungle.
  * **Cinema Warm (10)** — atardeceres, viajes, interiores cálidos: Golden Hour, Amber Film, Sunset Teal, Desert Dust, Honey Skin, Vintage 70s, Mediterranean, Caramel Matte, Tungsten Night, Fire & Ice.
  * **Cinema Blue (10)** — thriller, ciudad, noche: Steel Blue, Teal Noir, Arctic, Midnight, Cyan Dream, Blue Hour, Ocean Travel, Cold Interview, Neon Nights, Slate Film.
  * **Terra Tones (13)** — lifestyle, influencer, documental: Terracotta, Olive Grove, Clay Matte, Sand & Sea, Rust Film, Autumn Leaves, Coffee Tones, Earth Pastel, Dusty Road, Canyon, Safari, Brick & Stone, Harvest Gold.
  * **Signature Creative (15)** — emulaciones de película: Kodak 2383 (neutro, cálido, frío), Fuji 3513, Vision3 500T, Vision3 250D, Portra Film, Ektachrome, Cinestill 800T, Bleach Bypass Film, Technicolor, Black & White Noir, Faded Print, Teal & Orange Blockbuster, Modern Streaming.
* **13 Finishing Profiles**: Hollywood Glow, Gold Mist, Deep Teal & Orange, Vintage Print Kodak 2383, Pastel Dream, Fuji Film Stock 3510, Silverscreen Mono, High Fashion Editorial, Nordic Cold Grade, Desert Sun Warmth, Moody Shadow Balance, Clean Commercial Pop, Cinematic Soft Rolloff.

---

## 💻 Instalación

### Con los instaladores de Releases (recomendado)

#### 🪟 Windows
1. Descarga `ChromaPro_Windows_Setup.exe` y haz doble clic.
2. Instala el plugin OpenFX en `C:\Program Files\Common Files\OFX\Plugins\ChromaPro.ofx.bundle`, el DCTL y las LUTs en la carpeta LUT de Resolve.

#### 🍎 macOS (Apple Silicon e Intel)
1. Descomprime `ChromaPro_macOS.zip`.
2. Quita la cuarentena de Gatekeeper:
   ```bash
   xattr -cr ~/Downloads/ChromaPro_macOS
   ```
3. Doble clic en `ChromaPro_Installer_macOS.command`. Instala en `/Library/OFX/Plugins/ChromaPro.ofx.bundle` (puede pedir contraseña), más LUTs y DCTL.

#### 🐧 Linux
```bash
bash installers/install_linux.sh
```

### Uso en DaVinci Resolve

1. Reinicia Resolve tras instalar. En **Project Settings → Color Management** pulsa **Update Lists** (para LUTs y DCTL).
2. **Opción A — Plugin OpenFX (recomendado, todos los módulos):** en la página Color abre **Effects → Library → OpenFX → Color → Chroma Pro** y arrástralo a un nodo. Elige el perfil de tu cámara en **Conversion LUT** y a partir de ahí todo el panel trabaja en Rec.709.
3. **Opción B — DCTL GPU:** clic derecho en un nodo → **DCTL → Chroma_Pro**. Mismo motor de color; el grano es estático (no hay número de frame en DCTL) y la halación es una aproximación por píxel.
4. **Opción C — LUTs sueltas:** pestaña LUTs → carpeta **ChromaPro**.

> Consejo: si trabajas con **DaVinci YRGB Color Managed** o ACES, pon la gestión de color del clip en *Bypass* o usa un timeline Rec.709 Gamma 2.4, ya que la conversión de cámara del plugin espera el material Log original.
>
> **S-Log2 / S-Log3 / V-Log / LogC en archivos de cámara (MP4, XAVC, MOV):** haz clic derecho sobre el clip en Media Pool → *Clip Attributes* → **Data Levels: Full**. Las curvas Log se definen sobre el rango completo; con "Video" (el valor por defecto) Resolve expande el rango y el gris y los colores quedan desplazados en cualquier LUT de conversión, no sólo en este plugin.

---

## 🛠️ Compilación desde el código fuente

Requisitos: CMake ≥ 3.16 y un compilador C++17 (Xcode CLT, MSVC 2019+, GCC 9+).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Genera:

* `build/ChromaPro.ofx.bundle/` — plugin listo para copiar a la carpeta OFX de tu sistema.
* `build/chroma_lutgen` — exporta todos los `.cube` (`./build/chroma_lutgen assets/LUTs`) y regenera la tabla de looks del DCTL (`./build/chroma_lutgen --update-dctl dctl/Chroma_Pro.dctl`).
* `build/chroma_selftest` — pruebas numéricas del motor (`--chart <dir>` genera cartas de prueba PPM).
* `build/chroma_mockhost` — host OpenFX mínimo que carga el `.ofx` real y comprueba describe/render/botones sin abrir Resolve, incluido un barrido que mueve cada uno de los 68 controles y verifica que cambia la imagen.
* `build/chroma_dctlcheck` — compila el DCTL como C++ y lo compara con el motor.
* `build/chroma_gputest` — ejecuta los kernels Metal/OpenCL y los compara con la ruta CPU (bit-exacto).

Estructura del código:

| Archivo | Contenido |
| :--- | :--- |
| `src/ColorScience.cpp` | Decodificadores Log, matrices desde primarios, mapeo tonal, módulos de ajuste |
| `src/Looks.cpp` | Motor paramétrico de looks + catálogo de 65 creativos y 13 finishing |
| `src/ColorPipeline.cpp` | Cadena completa de color y horneado en LUT 3D |
| `src/LutEngine.cpp` | Lectura/escritura `.cube` (3D y 1D), interpolación tetraédrica, LUTs personalizadas |
| `src/ChromaPlugin.cpp` | Integración OpenFX (parámetros, presets, render CPU/GPU, halación) |
| `src/GpuKernels.cpp`, `src/GpuMetal.mm`, `src/GpuOpenCL.cpp` | Kernels GPU compartidos y back ends Metal / OpenCL (cargado en tiempo de ejecución, sin SDK) |
| `dctl/Chroma_Pro.dctl` | Puerto GPU del mismo motor |
