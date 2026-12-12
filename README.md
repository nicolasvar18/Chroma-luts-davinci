# Chroma Pro — Plugin de Color para DaVinci Resolve
*(Conversión de cámara Log → Rec.709, 65 looks creativos, 13 acabados, grano, halación y más. Windows, macOS y Linux)*

[![Latest Release](https://img.shields.io/github/v/release/nicolasvar18/Chroma-luts-davinci?color=orange&label=Version)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20macOS%20%7C%20Linux-blue)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
[![DaVinci Resolve](https://img.shields.io/badge/DaVinci%20Resolve-17%20%7C%2018%20%7C%2019%20%7C%2020-orange)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)

> ### 📥 [Descargar la última versión — v1.2.1 (GitHub Releases)](https://github.com/nicolasvar18/Chroma-luts-davinci/releases/latest)
> * **Windows**: `ChromaPro_Windows_Setup.exe` (instalador de doble clic con elevación UAC para OpenFX + LUTs + DCTL)
> * **macOS**: `ChromaPro_macOS.zip` (Universal 2: Apple Silicon + Intel)
> * **Linux**: `ChromaPro_Linux.tar.gz`

**Chroma Pro** convierte material **LOG** (con soporte de máxima precisión para **Apple Log de iPhone 15/16/17 Pro**) a **Rec.709** y añade en un solo nodo todo lo que necesitas para un acabado cinematográfico profesional: 65 LUTs creativas, 16 referencias de películas (*Movie References*), 13 perfiles de *finishing*, protección de piel, split toning 3-vías con densidad fílmica, color punch, viñeta, grano fílmico, halación + Pro-Mist Glow, asistente IA y automatización multicapa en DaVinci Resolve.

---

## 🆕 Novedades de la v1.2.1 (Grano más rápido en CPU)

* **Film Grain ~2× más rápido en la ruta CPU** (la que usa Resolve en Windows con NVIDIA en modo CUDA): el ruido se calcula por filas reutilizando la parte común, con el mismo resultado visual.
* **Recomendación Windows + NVIDIA**: para que el plugin use la GPU, elegir *Preferences → System → Memory and GPU → GPU Processing Mode → OpenCL* (desmarcando *Auto*) y reiniciar Resolve.

---

## 🆕 Novedades de la v1.2.0 (Edición fluida + color más limpio)

* **Edición fluida**: al mover un control solo se recalcula la parte del color que cambia (antes se recalculaba todo el LUT 65³). Mover la intensidad de un look pasó de ~33 ms a ~1 ms por paso, con resultado idéntico bit a bit.
* **Reproducción sin tirones**: ya no se copia cada cuadro de la GPU a memoria para la miniatura del asistente IA; solo se captura al estar detenido en un cuadro o cuando la IA lo pide.
* **LUT directo a GPU** (Metal / OpenCL) sin remuestreo, y bucle de render CPU más ajustado.
* **Neutros y pieles más limpios**: las ventanas de tono de los looks y la máscara de piel entran de forma gradual con la saturación, lo que reduce ~3× la amplificación de ruido de cámara en grises, cielos y sombras de piel. Se regeneraron los `.cube` y el DCTL.
* **Nota Windows + NVIDIA**: el plugin acelera por OpenCL; en modo CUDA Resolve lo ejecuta por CPU. Para máxima fluidez usar *Preferences → Memory and GPU → GPU Processing Mode → OpenCL*.

---

## 🆕 Novedades de la v1.1.1 (Fix Windows OpenFX + Instalador)

* **Plugin OpenFX visible en Color Page (Windows)**: compilación con runtime estático (`/MT`) + `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR` para eliminar fallos silenciosos de carga en Windows (`msvcp140.dll` / VC++ Redistributable) dentro de DaVinci Resolve.
* **Instalador Windows con permisos Administrador (UAC)**: `ChromaPro_Windows_Setup.exe` solicita elevación UAC, instala `ChromaPro.ofx.bundle` en `C:\Program Files\Common Files\OFX\Plugins`, los LUTs + `Chroma_Pro.dctl` en `C:\ProgramData\Blackmagic Design\DaVinci Resolve\Support\LUT`, el script multicapa en `Fusion\Scripts` y limpia automáticamente cachés antiguos (`OFXPluginCache*.xml`) para que DaVinci Resolve muestre **Chroma Pro** al reiniciar en **Color → Effects → OpenFX → Filters → Color**.

---

## 🆕 Novedades de la v1.1.0

* **Motor fotoquímico de LUTs renovado**: matriz de tintes `3x3` en luz lineal, *Hue-vs-Luma* en 6 ventanas de tono, *toe* anclado en cero sin aplastar negros y preservación natural de neutros para que cada LUT muestre separación real de tintes (Kodak 2383, Fuji 3513, etc.) sin verse plana ni amarillenta.
* **16 Movie References (.cube + OpenFX + DCTL)**: Oppenheimer, Dune, Blade Runner 2049, The Matrix, The Batman, Joker, Top Gun: Maverick, Mad Max: Fury Road, The Godfather, Grand Budapest Hotel, Fight Club, La La Land, Interstellar, Amelie, Drive y Euphoria, con controles propios de calidez, *skin protect*, *highlight roll-off* y *shadow lift*.
* **Ciencia Log → Rec.709 mejorada**: compresión de gamut suave estilo ACES, gris medio calibrado al 42 %, primarios Rec.709 reales en **DJI D-Log M** y curva independiente para **BMD Film Gen 4**.
* **Nuevos controles y capas espaciales**: `Shadows` y `Midtones` monotónicos, `Temperature` Planckiano, rueda de 3 vías (`Highlight`/`Midtone`/`Shadow`) + `Film Density`, `Glow / Pro-Mist` (`HaloDiffusion`) y pools thread-safe para halación GPU.
* **Asistente IA (Visión + Motor Offline por Prompt)**: análisis automático desde el primer clic, soporte offline completo desde prompt (`✦ Generate Color from Prompt (Offline) ✦`) e índices de cámara sincronizados.
* **Flujo Multicapa DaVinci Resolve** (`Workspace → Scripts → Color → ChromaPro_Studio_Workflow`): manipula todas las pistas de video, respalda versión local y crea Color Groups (Pre-Clip Log + CDL + Post-Clip Look/Finishing) o Node Stack Layers automáticamente.

---

## 🆕 Novedades anteriores (v1.0.4)

* **Render en GPU**: Metal en macOS (Apple Silicon e Intel) y OpenCL en Windows/Linux.
* **Un único motor de color** en C++ para el plugin OpenFX, el DCTL (`TIMELINE_FRAME_INDEX` para grano animado) y los archivos `.cube`.
* **Mapeo tonal calibrado**: gris 18 % al 42 %, blanco 90 % al ~76 %, sombras abiertas y hombro fílmico suave. *Conversion output* funcional (Gamma 2.4 / 2.2 / BT.709 escena / sRGB).
* **Custom LUT** con botón *Browse Folder…*, carpeta, índice, Prev/Next y soporte de `.cube` 3D y 1D.
* **Interfaz bilingüe ES/EN** automática y suite de 4 pruebas CTest (`chroma_dctlcheck`, `chroma_gputest`, `chroma_selftest`, `chroma_mockhost`).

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
| **DJI** | D-Log, D-Log M* | D-Gamut / Rec.709 (D-Log M) |
| **ARRI** | LogC3 (EI 800), LogC4 | AWG3 / AWG4 |
| **RED** | Log3G10 | REDWideGamutRGB |
| **Nikon** | N-Log | N-Gamut (BT.2020) |

\* BMD Film Gen 4 usa curva independiente adaptada; DJI D-Log M usa curva D-Log M con primarios Rec.709 oficiales.

Salidas disponibles: **Rec.709 Gamma 2.4 (BT.1886)**, **Rec.709 Gamma 2.2**, **Rec.709 escena (OETF BT.709)** y **sRGB**.

### 2. Módulos del inspector (OpenFX)

```
[Material Log / RAW]
        │
        ▼
1.  LUTs                 Conversion LUT · Conversion output · Creative LUT (65) · Prev/Next · Intensity 0–200 %
2.  Movie References     16 referencias de cine · Intensity · Warmth · Skin Preservation · Highlight Roll-off · Shadow Lift · Auto-Match
3.  Basic Adjustments    Exposure · Temperature · Tint · Saturation · Contrast · Highlights · Shadows · Midtones · Fade · Colour Richness · Bleach Bypass
4.  Black & White Point  Preset · Black Point · White Point · Color Mode (Normal / Luma / Hue Preserved)
5.  Custom LUT           Browse Folder… (Finder/Explorador) · LUT Folder · LUT Number · LUT File · Prev/Next · Intensity
6.  Finishing Tones      13 perfiles · Intensity
7.  Split Tone           Highlight / Midtone / Shadow Hue & Sat · Balance · Film Density
8.  Skin Tones           Preset · Skin Protection · Skin Hue Shift · Skin Smoothness
9.  Color Punch          Preset · Red / Yellow / Green / Cyan / Blue / Magenta Boost
10. Advanced Vignette    Amount · Size · Feather · Roundness · Center X/Y
11. Film Grain           Preset · Size · Roughness · Shadows / Midtones / Highlights · Intensity
12. Halation             Preset · Threshold · Spread · Smoothness · Inner Glow · Glow / Pro-Mist · Intensity
13. AI Assistant         Provider · API Key · API Base URL · Model · Target Style · Context · Analyze / Offline Prompt Generate · Status
        │
        ▼
[Salida Rec.709]
```

Los módulos 1–8 son transformaciones de color puras y se hornean en una sola LUT 3D; los módulos 9–11 son espaciales y se calculan por píxel (la halación hace un desenfoque real de las altas luces).

Todos los módulos empiezan **desactivados**: al mover cualquiera de sus controles o elegir un preajuste el módulo se activa solo. La interfaz aparece **en español** cuando DaVinci Resolve está configurado en español (Preferences → User → UI Settings → Language) y en inglés en cualquier otro caso; el idioma se lee al cargar el plugin, así que hay que reiniciar Resolve tras cambiarlo.

### 3. Colección de LUTs `.cube` (33³ — 145 LUTs)

* **51 Conversion LUTs**: 17 perfiles × 3 codificaciones (`Gamma 2.4`, `_Gamma22`, `_sRGB`).
* **65 Creative Looks**, calibrados con matriz de tintes `3x3`, *Hue-vs-Luma* en 6 ventanas, *toe* suave y preservación balanceada de neutros y piel:
  * **Commercial (12)** — entrevistas, producto, YouTube: Clean Daylight, Soft Beauty, Crisp Studio, Warm Interview, Cool Tech, Punchy Social, Matte Lifestyle, Bright Airy, Rich Product, Magazine Glow, Night Neon, Pastel Pop.
  * **Ethereal Green (5)** — naturaleza y viajes: Emerald Forest, Jade Mist, Mossy Film, Spring Fresh, Teal Jungle.
  * **Cinema Warm (10)** — atardeceres, viajes, interiores cálidos: Golden Hour, Amber Film, Sunset Teal, Desert Dust, Honey Skin, Vintage 70s, Mediterranean, Caramel Matte, Tungsten Night, Fire & Ice.
  * **Cinema Blue (10)** — thriller, ciudad, noche: Steel Blue, Teal Noir, Arctic, Midnight, Cyan Dream, Blue Hour, Ocean Travel, Cold Interview, Neon Nights, Slate Film.
  * **Terra Tones (13)** — lifestyle, influencer, documental: Terracotta, Olive Grove, Clay Matte, Sand & Sea, Rust Film, Autumn Leaves, Coffee Tones, Earth Pastel, Dusty Road, Canyon, Safari, Brick & Stone, Harvest Gold.
  * **Signature Creative (15)** — emulaciones de película: Kodak 2383 (neutro, cálido, frío), Fuji 3513, Vision3 500T, Vision3 250D, Portra Film, Ektachrome, Cinestill 800T, Bleach Bypass Film, Technicolor, Black & White Noir, Faded Print, Teal & Orange Blockbuster, Modern Streaming.
* **16 Movie References (`References/`)**: Oppenheimer, Dune, Blade Runner 2049, The Matrix, The Batman, Joker, Top Gun: Maverick, Mad Max: Fury Road, The Godfather, Grand Budapest Hotel, Fight Club, La La Land, Interstellar, Amelie, Drive, Euphoria.
* **13 Finishing Profiles**: Hollywood Glow, Gold Mist, Deep Teal & Orange, Vintage Print Kodak 2383, Pastel Dream, Fuji Film Stock 3510, Silverscreen Mono, High Fashion Editorial, Nordic Cold Grade, Desert Sun Warmth, Moody Shadow Balance, Clean Commercial Pop, Cinematic Soft Rolloff.

## 🤖 Asistente IA (MiniMax-M3.1-Flash)

El grupo **AI Assistant** del plugin analiza el frame actual con un modelo de lenguaje con visión y aplica automáticamente la mejor configuración (look, intensidad, exposición, balance, contraste, protección de piel, viñeta, grano, halación…).

1. Crea una clave en [platform.minimax.io](https://platform.minimax.io) y pégala en **API Key**. Pulsa **Save API key on this computer** para guardarla en tu carpeta de usuario (`~/Library/Application Support/ChromaPro/ai.json`, `%APPDATA%\ChromaPro\ai.json` o `~/.config/ChromaPro/ai.json`): la clave no se guarda dentro del proyecto.
2. **Test Connection** envía una petición mínima y muestra en **Status** el modelo y la latencia, o el error exacto que devuelve la API.
3. Elige el **Target Style** (Auto, Cinematic, Clean & Natural, Social / Vibrant, Film Emulation, Moody / Dark, Interview, Travel / Vlog) y escribe en **Context for the AI** qué es el vídeo y qué buscas (cámara, escena, intención: "iPhone 15 Pro Apple Log, vlog en la playa, cálido pero piel natural"). Coloca el cabezal en un frame representativo y pulsa **Analyze Frame & Auto-Grade**. El plugin captura tres frames (un segundo antes, el actual y un segundo después), calcula estadísticas (histograma, cast de color, saturación, recortes, cobertura de piel, tonos dominantes), envía una tira de miniaturas y aplica la respuesta. **Status** resume lo que hizo y por qué, en el idioma de la interfaz.
4. Si el material es LOG y no has elegido perfil de cámara, el asistente **asigna el perfil** (usa tu contexto para saber la cámara; un iPhone es Apple Log) y luego grada sobre la imagen convertida.
5. La IA tiene prohibido teñir toda la imagen de amarillo: los blancos y grises se mantienen neutros, la temperatura queda acotada a ±30 y la calidez se pone en piel, altas luces y look.

Detalles técnicos:

* API compatible con OpenAI (`/chat/completions`), base URL por defecto `https://api.minimax.io/v1` y modelo `MiniMax-M3.1-Flash`. Puedes apuntar a cualquier otro proveedor compatible cambiando **API Base URL** y **Model**.
* El modelo recibe un prompt de colorista con todos los parámetros, sus rangos y el catálogo de los 65 looks, y responde con un JSON que el plugin valida y acota a los rangos del plugin antes de aplicarlo.
* **Send frame preview** desactivado = se envían solo estadísticas, sin imagen.
* Todo lo que se envía es la miniatura y las estadísticas; el vídeo nunca sale de tu equipo.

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
3. **Opción B — DCTL GPU:** clic derecho en un nodo → **DCTL → Chroma_Pro**. Mismo motor de color con Movie References, grano animado en timeline (`TIMELINE_FRAME_INDEX`) y aproximación por píxel de halación/Pro-Mist.
4. **Opción C — Flujo Multicapa (`Workspace → Scripts → Color → ChromaPro_Studio_Workflow`):** crea Color Groups Pre/Post-Clip o capas Node Stack en todas las pistas de video con respaldo de versión.
5. **Opción D — LUTs sueltas:** pestaña LUTs → carpeta **ChromaPro** (`Conversion`, `Creative`, `References`, `Finishing`).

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
* `build/chroma_mockhost` — host OpenFX mínimo que carga el `.ofx` real y comprueba describe/render/botones/IA sin abrir Resolve, incluido un barrido que mueve cada uno de los 81 controles y verifica que cambia la imagen.
* `build/chroma_dctlcheck` — compila el DCTL como C++ y lo compara con el motor.
* `build/chroma_gputest` — ejecuta los kernels Metal/OpenCL y los compara con la ruta CPU (bit-exacto).

Estructura del código:

| Archivo | Contenido |
| :--- | :--- |
| `src/ColorScience.cpp` | Decodificadores Log, matrices desde primarios, mapeo tonal, módulos de ajuste |
| `src/Looks.cpp` | Motor paramétrico de looks fotoquímicos + 65 creativos, 16 Movie References y 13 finishing |
| `src/ColorPipeline.cpp` | Cadena completa de color y horneado en LUT 3D |
| `src/LutEngine.cpp` | Lectura/escritura `.cube` (3D y 1D), interpolación tetraédrica, LUTs personalizadas |
| `src/ChromaPlugin.cpp` | Integración OpenFX (parámetros, presets, render CPU/GPU, halación/Pro-Mist, IA) |
| `src/AiAssistant.cpp` | Asistente IA (OpenAI/MiniMax/Groq/Ollama con visión + motor offline desde prompt) |
| `src/GpuKernels.cpp`, `src/GpuMetal.mm`, `src/GpuOpenCL.cpp` | Kernels GPU compartidos y back ends Metal / OpenCL con pools seguros |
| `dctl/Chroma_Pro.dctl` | Puerto GPU del mismo motor |
| `tools/ChromaPro_Studio_Workflow.py` | Automatización multicapa (Color Groups y Node Stack Layers) para DaVinci Resolve |
