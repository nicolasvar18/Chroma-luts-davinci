#include "Localization.h"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <cctype>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace Chroma {

namespace {

Lang gLang = Lang::English;
bool gDetected = false;

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

// Returns the <Language> value from Resolve's config.user.xml ("en", "es", "auto", ...) or "".
std::string ResolveConfigLanguage() {
    std::vector<std::string> candidates;
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/Library/Preferences/Blackmagic Design/DaVinci Resolve/config.user.xml");
        candidates.push_back(std::string(home) + "/Library/Application Support/Blackmagic Design/DaVinci Resolve/configs/config.user.xml");
    }
#elif defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA")) {
        candidates.push_back(std::string(appdata) + "\\Blackmagic Design\\DaVinci Resolve\\Preferences\\config.user.xml");
    }
    if (const char* pd = std::getenv("PROGRAMDATA")) {
        candidates.push_back(std::string(pd) + "\\Blackmagic Design\\DaVinci Resolve\\Preferences\\config.user.xml");
    }
#else
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/.local/share/DaVinciResolve/configs/config.user.xml");
        candidates.push_back(std::string(home) + "/.local/share/DaVinciResolve/Preferences/config.user.xml");
    }
    candidates.push_back("/opt/resolve/configs/config.user.xml");
#endif
    for (const auto& path : candidates) {
        std::ifstream f(path);
        if (!f.is_open()) continue;
        std::string line;
        while (std::getline(f, line)) {
            size_t a = line.find("<Language>");
            if (a == std::string::npos) continue;
            size_t b = line.find("</Language>", a);
            if (b == std::string::npos) continue;
            a += 10;
            std::string v = Lower(line.substr(a, b - a));
            while (!v.empty() && (v.back() == ' ' || v.back() == '\r')) v.pop_back();
            return v;
        }
    }
    return "";
}

std::string SystemLanguage() {
#if defined(__APPLE__)
    CFArrayRef langs = CFLocaleCopyPreferredLanguages();
    std::string out;
    if (langs && CFArrayGetCount(langs) > 0) {
        CFStringRef first = (CFStringRef)CFArrayGetValueAtIndex(langs, 0);
        char buf[64] = {0};
        if (first && CFStringGetCString(first, buf, sizeof(buf), kCFStringEncodingUTF8)) out = buf;
    }
    if (langs) CFRelease(langs);
    return Lower(out);
#elif defined(_WIN32)
    LANGID id = GetUserDefaultUILanguage();
    return (PRIMARYLANGID(id) == LANG_SPANISH) ? "es" : "en";
#else
    const char* envs[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (const char* e : envs) {
        if (const char* v = std::getenv(e)) { if (*v) return Lower(v); }
    }
    return "en";
#endif
}

const std::unordered_map<std::string, std::string>& Spanish() {
    static const std::unordered_map<std::string, std::string> m = {
        // Groups
        {"LUTs", "LUTs"},
        {"Basic Adjustments", "Ajustes básicos"},
        {"Black & White Point", "Punto negro y blanco"},
        {"Custom LUT", "LUT personalizada"},
        {"Finishing Tones", "Tonos de acabado"},
        {"Split Tone", "Tono dividido"},
        {"Skin Tones", "Tonos de piel"},
        {"Color Punch", "Realce de color"},
        {"Advanced Vignette", "Viñeta avanzada"},
        {"Film Grain", "Grano de película"},
        {"Halation", "Halación"},
        // Generic
        {"Enable", "Activar"},
        {"Intensity", "Intensidad"},
        {"Preset", "Preajuste"},
        {"Custom", "Personalizado"},
        {"None", "Ninguno"},
        {"Prev LUT", "LUT anterior"},
        {"Next LUT", "LUT siguiente"},
        // LUTs
        {"Conversion LUT", "LUT de conversión"},
        {"Conversion output", "Salida de conversión"},
        {"Creative LUT", "LUT creativa"},
        {"Camera log profile of the source clip. Converts it to display referred Rec.709 before any other module.",
         "Perfil Log de la cámara del clip. Lo convierte a Rec.709 antes de cualquier otro módulo."},
        {"Output encoding of the camera conversion. Gamma 2.4 matches a Rec.709 timeline in DaVinci Resolve.",
         "Codificación de salida de la conversión. Gamma 2.4 coincide con un timeline Rec.709 en DaVinci Resolve."},
        {"65 creative looks: Commercial, Ethereal Green, Cinema Warm, Cinema Blue, Terra Tones, Signature Creative.",
         "65 looks creativos: Commercial, Ethereal Green, Cinema Warm, Cinema Blue, Terra Tones, Signature Creative."},
        {"Creative look strength. Above 100% extrapolates the look.", "Fuerza del look creativo. Por encima de 100 % se extrapola."},
        {"Rec.709 Gamma 2.4 (BT.1886)", "Rec.709 Gamma 2.4 (BT.1886)"},
        {"Rec.709 Gamma 2.2", "Rec.709 Gamma 2.2"},
        {"Rec.709 Scene (BT.709 OETF)", "Rec.709 escena (OETF BT.709)"},
        {"sRGB", "sRGB"},
        // Basic
        {"Exposure", "Exposición"},
        {"Temperature", "Temperatura"},
        {"Tint", "Matiz"},
        {"Saturation", "Saturación"},
        {"Contrast", "Contraste"},
        {"Highlights", "Altas luces"},
        {"Fade", "Desvanecido"},
        {"Colour Richness", "Riqueza de color"},
        {"Bleach Bypass", "Bleach Bypass"},
        {"Reset Basic Adjustments", "Restablecer ajustes básicos"},
        {"Exposure in stops (applied in linear light).", "Exposición en pasos (aplicada en luz lineal)."},
        {"Warm (+) / cool (-) white balance.", "Balance de blancos cálido (+) / frío (-)."},
        {"Green (+) / magenta (-) tint.", "Matiz verde (+) / magenta (-)."},
        {"Pivoted S-curve contrast.", "Contraste con curva S pivotada."},
        {"Recover (-) or boost (+) highlights.", "Recupera (-) o realza (+) las altas luces."},
        {"Matte / lifted blacks.", "Negros mate / levantados."},
        {"Vibrance: boosts muted colours more than saturated ones.", "Vibranza: realza más los colores apagados que los saturados."},
        {"Silver retention look: high contrast, low saturation.", "Look de retención de plata: alto contraste, baja saturación."},
        // BW
        {"Deep Film Blacks", "Negros profundos de película"},
        {"Soft Shadows", "Sombras suaves"},
        {"Super Clean Whites", "Blancos súper limpios"},
        {"Black Point", "Punto negro"},
        {"White Point", "Punto blanco"},
        {"Color Mode", "Modo de color"},
        {"Normal", "Normal"},
        {"Luma Only", "Solo luma"},
        {"Hue Preserved", "Tono preservado"},
        {"Reset Black White Point", "Restablecer punto negro/blanco"},
        {"Presets set the Black / White Point sliders.", "Los preajustes fijan los deslizadores de punto negro / blanco."},
        {"Positive crushes blacks, negative lifts them.", "Positivo aplasta los negros, negativo los levanta."},
        {"Positive compresses whites, negative stretches them.", "Positivo comprime los blancos, negativo los estira."},
        // Custom LUT
        {"LUT Folder", "Carpeta de LUTs"},
        {"Browse Folder...", "Buscar carpeta..."},
        {"LUT Number", "Número de LUT"},
        {"LUT File", "Archivo LUT"},
        {"Folder with your own .cube files. Pick it once, then use LUT Number or Prev/Next to browse.",
         "Carpeta con tus archivos .cube. Elígela una vez y usa Número de LUT o Anterior/Siguiente para recorrerla."},
        {"Opens a folder picker and loads the first .cube inside.", "Abre un selector de carpeta y carga el primer .cube que contenga."},
        {"Index of the .cube file inside LUT Folder (sorted by name). 0 = none.", "Índice del archivo .cube dentro de la carpeta (ordenado por nombre). 0 = ninguno."},
        {"Full path of the .cube (3D or 1D) in use. Filled in automatically from LUT Folder + LUT Number, or pick a file directly.",
         "Ruta completa del .cube (3D o 1D) en uso. Se rellena sola desde Carpeta + Número, o elige un archivo directamente."},
        {"Previous .cube file in LUT Folder.", "Archivo .cube anterior de la carpeta."},
        {"Next .cube file in LUT Folder.", "Archivo .cube siguiente de la carpeta."},
        // Finishing
        {"Profile", "Perfil"},
        // Split
        {"Highlight Hue", "Tono de altas luces"},
        {"Highlight Saturation", "Saturación de altas luces"},
        {"Shadow Hue", "Tono de sombras"},
        {"Shadow Saturation", "Saturación de sombras"},
        {"Balance", "Balance"},
        {"Moves the pivot between shadows and highlights.", "Mueve el pivote entre sombras y altas luces."},
        // Skin
        {"Skin Preset", "Preajuste de piel"},
        {"Natural Warmth", "Calidez natural"},
        {"Golden Glow", "Brillo dorado"},
        {"Fair Skin", "Piel clara"},
        {"Deep Tone", "Tono profundo"},
        {"Rose Tint", "Matiz rosado"},
        {"Skin Protection", "Protección de piel"},
        {"Skin Hue Shift", "Desplazamiento de tono de piel"},
        {"Skin Smoothness", "Suavidad de piel"},
        {"Presets set the sliders below.", "Los preajustes fijan los deslizadores de abajo."},
        {"Keeps skin close to the camera-converted image regardless of the look.", "Mantiene la piel cercana a la imagen convertida de cámara, sea cual sea el look."},
        {"Negative = rosier, positive = more golden.", "Negativo = más rosado, positivo = más dorado."},
        {"Evens out blotchy saturation and tonal contrast on skin.", "Empareja la saturación manchada y el contraste tonal en la piel."},
        // Punch
        {"Vivid Punch", "Realce vívido"},
        {"Deep Reds", "Rojos profundos"},
        {"Ocean Pop", "Océano vivo"},
        {"Foliage Boost", "Realce de follaje"},
        {"Sunset Glow", "Resplandor de atardecer"},
        {"Red Boost", "Realce rojo"},
        {"Green Boost", "Realce verde"},
        {"Blue Boost", "Realce azul"},
        {"Cyan Boost", "Realce cian"},
        {"Magenta Boost", "Realce magenta"},
        {"Yellow Boost", "Realce amarillo"},
        {"Presets set the six boost sliders.", "Los preajustes fijan los seis deslizadores de realce."},
        // Vignette
        {"Amount", "Cantidad"},
        {"Size", "Tamaño"},
        {"Feather", "Difuminado"},
        {"Roundness", "Redondez"},
        {"Center X", "Centro X"},
        {"Center Y", "Centro Y"},
        {"Negative darkens the edges, positive brightens them.", "Negativo oscurece los bordes, positivo los aclara."},
        // Grain
        {"8mm Vintage", "8 mm vintage"},
        {"16mm Indie", "16 mm indie"},
        {"35mm Fine", "35 mm fino"},
        {"35mm Dirty", "35 mm sucio"},
        {"65mm Ultra-Clean", "65 mm ultralimpio"},
        {"Documentary Raw", "Documental crudo"},
        {"B&W Film Grain", "Grano blanco y negro"},
        {"Roughness", "Rugosidad"},
        {"Shadows", "Sombras"},
        {"Midtones", "Medios tonos"},
        {"Presets set the grain sliders (including Intensity).", "Los preajustes fijan los deslizadores del grano (incluida la intensidad)."},
        {"Grain diameter in pixels (at 1080p).", "Diámetro del grano en píxeles (a 1080p)."},
        {"Soft organic clumps (0) to sharp crystals (100).", "De grumos orgánicos suaves (0) a cristales nítidos (100)."},
        // Halation
        {"Subtle 35mm", "Sutil 35 mm"},
        {"Classic Kodak 2383", "Kodak 2383 clásico"},
        {"16mm Red Glow", "Resplandor rojo 16 mm"},
        {"Dream Bleed", "Sangrado de ensueño"},
        {"Threshold", "Umbral"},
        {"Spread", "Extensión"},
        {"Smoothness", "Suavidad"},
        {"Inner Glow", "Brillo interior"},
        {"Presets set the halation sliders (including Intensity).", "Los preajustes fijan los deslizadores de halación (incluida la intensidad)."},
        {"Brightness above which highlights start to bleed.", "Brillo a partir del cual las altas luces empiezan a sangrar."},
        {"Blur radius of the bleed (relative to frame height).", "Radio de desenfoque del sangrado (relativo a la altura del cuadro)."},
        {"Softness of the highlight threshold.", "Suavidad del umbral de altas luces."},
        {"How much the glow also fills the bright area itself.", "Cuánto rellena el resplandor también la zona brillante."},
        // Plugin description
        {"Camera log to Rec.709 conversion (Apple Log, Sony, Canon, ARRI, RED, BMD, Fuji, DJI, Nikon, Panasonic), "
         "65 creative looks, 13 finishing profiles, skin tones, split toning, colour punch, vignette, film grain and halation.",
         "Conversión Log de cámara a Rec.709 (Apple Log, Sony, Canon, ARRI, RED, BMD, Fuji, DJI, Nikon, Panasonic), "
         "65 looks creativos, 13 perfiles de acabado, tonos de piel, tono dividido, realce de color, viñeta, grano y halación."},
    };
    return m;
}

} // namespace

Lang DetectUiLanguage() {
    std::string lang = ResolveConfigLanguage();
    if (lang.empty() || lang == "auto" || lang == "system") lang = SystemLanguage();
    return (lang.rfind("es", 0) == 0) ? Lang::Spanish : Lang::English;
}

void SetUiLanguage(Lang l) { gLang = l; gDetected = true; }

Lang CurrentUiLanguage() {
    if (!gDetected) { gLang = DetectUiLanguage(); gDetected = true; }
    return gLang;
}

const char* T(const char* english) {
    if (!english) return "";
    if (CurrentUiLanguage() != Lang::Spanish) return english;
    const auto& m = Spanish();
    auto it = m.find(english);
    return (it != m.end()) ? it->second.c_str() : english;
}

} // namespace Chroma
