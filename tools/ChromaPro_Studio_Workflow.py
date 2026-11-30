#!/usr/bin/env python3
"""
=============================================================================
Chroma Pro Studio — Flujo de Color Profesional y Multicapa para DaVinci Resolve
=============================================================================
Crea y manipula capas reales de color en DaVinci Resolve:
  - Color Groups (Pre-Clip Log->709, Clip Primaries CDL, Post-Clip Look/Finishing)
  - Node Stack Layers (project.SetSetting("nodeStackLayers", "4") + GetNodeGraph(layer))
  - Todas las pistas de video de la linea de tiempo + respaldo de version local
  - 51 LUTs de conversion Log + 65 Creative LUTs + 16 Movie References + 13 Finishing

Compatible con DaVinci Resolve 18, 19, 20 y 21 (Free & Studio) en macOS, Windows y Linux.
=============================================================================
"""

import os
import sys

# Rutas multiplataforma de Scripting y LUTs de DaVinci Resolve
def _init_scripting_paths():
    candidates = []
    if sys.platform == "darwin":
        candidates += [
            "/Library/Application Support/Blackmagic Design/DaVinci Resolve/Developer/Scripting/Modules",
            os.path.expanduser("~/Library/Application Support/Blackmagic Design/DaVinci Resolve/Developer/Scripting/Modules"),
        ]
    elif sys.platform.startswith("win"):
        prog = os.environ.get("PROGRAMDATA", r"C:\ProgramData")
        candidates += [
            os.path.join(prog, r"Blackmagic Design\DaVinci Resolve\Support\Developer\Scripting\Modules"),
        ]
    else:
        candidates += [
            "/opt/resolve/Developer/Scripting/Modules",
            "/home/resolve/Developer/Scripting/Modules",
            os.path.expanduser("~/.local/share/DaVinciResolve/Developer/Scripting/Modules"),
        ]
    for p in candidates:
        if os.path.exists(p) and p not in sys.path:
            sys.path.append(p)


_init_scripting_paths()


def resolve_lut_roots():
    """Devuelve las carpetas base donde DaVinci Resolve busca LUTs en el sistema actual."""
    roots = []
    if sys.platform == "darwin":
        roots += [
            os.path.expanduser("~/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT"),
            "/Library/Application Support/Blackmagic Design/DaVinci Resolve/LUT",
        ]
    elif sys.platform.startswith("win"):
        appdata = os.environ.get("APPDATA", "")
        prog = os.environ.get("PROGRAMDATA", r"C:\ProgramData")
        if appdata:
            roots.append(os.path.join(appdata, r"Blackmagic Design\DaVinci Resolve\Support\LUT"))
        roots.append(os.path.join(prog, r"Blackmagic Design\DaVinci Resolve\Support\LUT"))
    else:
        roots += [
            os.path.expanduser("~/.local/share/DaVinciResolve/LUT"),
            "/opt/resolve/LUT",
        ]
    # Fallback al repositorio local en modo desarrollo
    repo_luts = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "assets", "LUTs"))
    if os.path.exists(repo_luts):
        roots.append(os.path.dirname(repo_luts))
    return roots


def find_lut_file(rel_subpath):
    """
    Dado un subpath relativo bajo ChromaPro/ (ej. 'References/Oppenheimer.cube'),
    devuelve la ruta resuelta para Resolve SetLUT (relativa a LUT/ si existe o absoluta si aplica).
    """
    if not rel_subpath:
        return ""
    rel_norm = rel_subpath.replace("\\", "/")
    rel_chroma = rel_norm if rel_norm.startswith("ChromaPro/") else f"ChromaPro/{rel_norm}"
    for root in resolve_lut_roots():
        cand = os.path.join(root, rel_chroma.replace("/", os.sep))
        if os.path.exists(cand):
            return rel_chroma
        cand_direct = os.path.join(root, "LUTs", rel_norm.replace("/", os.sep))
        if os.path.exists(cand_direct):
            return cand_direct
    return rel_chroma


def find_dctl_path():
    for root in resolve_lut_roots():
        cand = os.path.join(root, "Chroma_Pro.dctl")
        if os.path.exists(cand):
            return "Chroma_Pro.dctl"
    repo_dctl = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "dctl", "Chroma_Pro.dctl"))
    return repo_dctl if os.path.exists(repo_dctl) else "Chroma_Pro.dctl"


def get_resolve():
    """Conecta con la instancia activa de DaVinci Resolve (interna o externa)."""
    if "resolve" in globals() and globals()["resolve"] is not None:
        return globals()["resolve"]
    try:
        import DaVinciResolveScript as dvr
        res = dvr.scriptapp("Resolve")
        if res:
            return res
    except Exception:
        pass
    if "bmd" in globals():
        try:
            return globals()["bmd"].scriptapp("Resolve")
        except Exception:
            pass
    return None


MOVIE_REFERENCES = [
    ("None", ""),
    ("01 Oppenheimer (Vision3 70mm)", "References/Oppenheimer.cube"),
    ("02 Dune (Arrakis Golden Amber)", "References/Dune.cube"),
    ("03 Blade Runner 2049 (Neon Teal & Orange)", "References/Blade_Runner_2049.cube"),
    ("04 The Matrix (Emerald Green Shadow)", "References/The_Matrix.cube"),
    ("05 The Batman (Dark Amber Noir)", "References/The_Batman.cube"),
    ("06 Joker (70s Gotham Olive Cyan)", "References/Joker.cube"),
    ("07 Top Gun: Maverick (Golden Hour Cobalt)", "References/Top_Gun_Maverick.cube"),
    ("08 Mad Max: Fury Road (Turquoise & Sand)", "References/Mad_Max_Fury_Road.cube"),
    ("09 The Godfather (Prince of Darkness)", "References/The_Godfather.cube"),
    ("10 Grand Budapest Hotel (Pastel Symphony)", "References/Grand_Budapest_Hotel.cube"),
    ("11 Fight Club (Acid Grimy Shadow)", "References/Fight_Club.cube"),
    ("12 La La Land (Technicolor Romance)", "References/La_La_Land.cube"),
    ("13 Interstellar (Cosmic 65mm Film)", "References/Interstellar.cube"),
    ("14 Amelie (Paris Warm Green)", "References/Amelie.cube"),
    ("15 Drive (LA Neon Night)", "References/Drive.cube"),
    ("16 Euphoria (Ektachrome Glow)", "References/Euphoria.cube"),
]

CREATIVE_LOOKS = [
    ("None", ""),
    ("Commercial 1 - Clean Daylight", "Creative/Commercial/Commercial_01_Clean_Daylight.cube"),
    ("Commercial 2 - Soft Beauty", "Creative/Commercial/Commercial_02_Soft_Beauty.cube"),
    ("Commercial 4 - Warm Interview", "Creative/Commercial/Commercial_04_Warm_Interview.cube"),
    ("Commercial 6 - Punchy Social", "Creative/Commercial/Commercial_06_Punchy_Social.cube"),
    ("Ethereal Green 1 - Emerald Forest", "Creative/Ethereal_Green/Ethereal_Green_01_Emerald_Forest.cube"),
    ("Cinema Warm 1 - Golden Hour", "Creative/Cinema_Warm/Cinema_Warm_01_Golden_Hour.cube"),
    ("Cinema Warm 3 - Sunset Teal", "Creative/Cinema_Warm/Cinema_Warm_03_Sunset_Teal.cube"),
    ("Cinema Blue 1 - Steel Blue", "Creative/Cinema_Blue/Cinema_Blue_01_Steel_Blue.cube"),
    ("Cinema Blue 2 - Teal Noir", "Creative/Cinema_Blue/Cinema_Blue_02_Teal_Noir.cube"),
    ("Cinema Blue 7 - Ocean Travel", "Creative/Cinema_Blue/Cinema_Blue_07_Ocean_Travel.cube"),
    ("Terra Tones 1 - Terracotta", "Creative/Terra_Tones/Terra_Tones_01_Terracotta.cube"),
    ("Signature 1 - Kodak 2383", "Creative/Signature/Signature_Creative_01_Kodak_2383.cube"),
    ("Signature 4 - Fuji 3513", "Creative/Signature/Signature_Creative_04_Fuji_3513.cube"),
    ("Signature 7 - Portra Film", "Creative/Signature/Signature_Creative_07_Portra_Film.cube"),
    ("Signature 9 - Cinestill 800T", "Creative/Signature/Signature_Creative_09_Cinestill_800T.cube"),
    ("Signature 12 - Black & White Noir", "Creative/Signature/Signature_Creative_12_Black_White_Noir.cube"),
    ("Signature 14 - Teal & Orange Blockbuster", "Creative/Signature/Signature_Creative_14_Teal_Orange_Blockbuster.cube"),
    ("Signature 15 - Modern Streaming", "Creative/Signature/Signature_Creative_15_Modern_Streaming.cube"),
]

FINISHING_PROFILES = [
    ("None", ""),
    ("01 Hollywood Glow", "Finishing/01_Hollywood_Glow.cube"),
    ("02 Gold Mist", "Finishing/02_Gold_Mist.cube"),
    ("03 Deep Teal & Orange", "Finishing/03_Deep_Teal_Orange.cube"),
    ("04 Vintage Print Kodak 2383", "Finishing/04_Vintage_Print_Kodak2383.cube"),
    ("05 Pastel Dream", "Finishing/05_Pastel_Dream.cube"),
    ("06 Fuji Film Stock 3510", "Finishing/06_Fuji_Film_Stock_3510.cube"),
    ("07 Silverscreen Mono", "Finishing/07_Silverscreen_Mono.cube"),
    ("08 High Fashion Editorial", "Finishing/08_High_Fashion_Editorial.cube"),
    ("09 Nordic Cold Grade", "Finishing/09_Nordic_Cold_Grade.cube"),
    ("10 Desert Sun Warmth", "Finishing/10_Desert_Sun_Warmth.cube"),
    ("11 Moody Shadow Balance", "Finishing/11_Moody_Shadow_Balance.cube"),
    ("12 Clean Commercial Pop", "Finishing/12_Clean_Commercial_Pop.cube"),
    ("13 Cinematic Soft Rolloff", "Finishing/13_Cinematic_Soft_Rolloff.cube"),
]

CAMERA_PROFILES = [
    ("Auto-Detectar desde Prompt / Metadatos", ""),
    ("Rec.709 (Sin conversion Log)", ""),
    ("Apple iPhone Log (ProRes)", "Conversion/Apple_iPhone_Log_to_Rec709.cube"),
    ("Sony S-Log3 (S-Gamut3.Cine)", "Conversion/Sony_SLog3_SGamut3Cine_to_Rec709.cube"),
    ("Sony S-Log2 (S-Gamut)", "Conversion/Sony_SLog2_SGamut_to_Rec709.cube"),
    ("Canon C-Log", "Conversion/Canon_CLog_to_Rec709.cube"),
    ("Canon C-Log2 (Cinema Gamut)", "Conversion/Canon_CLog2_CinemaGamut_to_Rec709.cube"),
    ("Canon C-Log3 (Cinema Gamut)", "Conversion/Canon_CLog3_CinemaGamut_to_Rec709.cube"),
    ("Panasonic V-Log (V-Gamut)", "Conversion/Panasonic_VLog_VGamut_to_Rec709.cube"),
    ("Blackmagic Film Gen 5", "Conversion/BMD_Film_Gen5_to_Rec709.cube"),
    ("Blackmagic Film Gen 4", "Conversion/BMD_Film_Gen4_to_Rec709.cube"),
    ("Fujifilm F-Log", "Conversion/Fujifilm_FLog_to_Rec709.cube"),
    ("Fujifilm F-Log2", "Conversion/Fujifilm_FLog2_to_Rec709.cube"),
    ("DJI D-Log", "Conversion/DJI_DLog_to_Rec709.cube"),
    ("DJI D-Log M", "Conversion/DJI_DLog_M_to_Rec709.cube"),
    ("ARRI LogC3", "Conversion/ARRI_LogC3_to_Rec709.cube"),
    ("ARRI LogC4", "Conversion/ARRI_LogC4_to_Rec709.cube"),
    ("RED Log3G10 (RWG)", "Conversion/RED_Log3G10_RWG_to_Rec709.cube"),
    ("Nikon N-Log", "Conversion/Nikon_NLog_to_Rec709.cube"),
]


def detect_camera_profile(clip):
    """Inspecciona metadatos reales del clip en el Media Pool para identificar espacio Log o Rec.709."""
    try:
        mpi = clip.GetMediaPoolItem()
        if not mpi:
            return "Rec.709 (Sin conversion Log)"
        props = mpi.GetClipProperty() or {}
        name = str(clip.GetName() or "").lower()
        codec = str(props.get("Video Codec", "")).lower()
        camera = str(props.get("Camera Type", "")).lower()
        cs = str(props.get("Input Color Space", "") or props.get("Color Space", "")).lower()
        gamma = str(props.get("Gamma Notes", "") or props.get("Gamma", "")).lower()
        text = f"{name} {codec} {camera} {cs} {gamma}"

        if "apple" in text or "iphone" in text or ("prores" in text and "log" in text):
            return "Apple iPhone Log (ProRes)"
        if "slog3" in text or "s-log3" in text or "sgamut3" in text:
            return "Sony S-Log3 (S-Gamut3.Cine)"
        if "slog2" in text or "s-log2" in text:
            return "Sony S-Log2 (S-Gamut)"
        if "clog3" in text or "c-log3" in text:
            return "Canon C-Log3 (Cinema Gamut)"
        if "clog2" in text or "c-log2" in text:
            return "Canon C-Log2 (Cinema Gamut)"
        if "clog" in text or "c-log" in text:
            return "Canon C-Log"
        if "logc4" in text:
            return "ARRI LogC4"
        if "logc" in text or "arri" in text:
            return "ARRI LogC3"
        if "log3g10" in text or "redwidegamut" in text or "r3d" in text:
            return "RED Log3G10 (RWG)"
        if "gen 4" in text or "gen4" in text or "pocket 4k" in text:
            return "Blackmagic Film Gen 4"
        if "braw" in text or "blackmagic" in text or "gen 5" in text:
            return "Blackmagic Film Gen 5"
        if "vlog" in text or "v-log" in text:
            return "Panasonic V-Log (V-Gamut)"
        if "flog2" in text or "f-log2" in text:
            return "Fujifilm F-Log2"
        if "flog" in text or "f-log" in text:
            return "Fujifilm F-Log"
        if "dlog-m" in text or "dlog m" in text or "d-log m" in text:
            return "DJI D-Log M"
        if "dlog" in text or "d-log" in text:
            return "DJI D-Log"
        if "nlog" in text or "n-log" in text:
            return "Nikon N-Log"
        return "Rec.709 (Sin conversion Log)"
    except Exception:
        return "Rec.709 (Sin conversion Log)"


def camera_lut_rel(camera_name):
    for label, rel in CAMERA_PROFILES:
        if label == camera_name:
            return rel
    return ""


def parse_colorist_prompt(prompt, clip=None):
    """Analiza indicaciones en lenguaje natural y devuelve receta multicapa exacta (Camara, Look, Finishing, CDL)."""
    p = str(prompt or "").lower()

    # 1. Camera profile (None/Auto resolves from prompt or clip metadata)
    cam = "Auto-Detectar desde Prompt / Metadatos"
    if "rec709" in p or "rec.709" in p or "rec 709" in p or "sdr" in p:
        cam = "Rec.709 (Sin conversion Log)"
    elif "apple" in p or "iphone" in p or "prores" in p:
        cam = "Apple iPhone Log (ProRes)"
    elif "slog3" in p or "s-log3" in p or "sony" in p:
        cam = "Sony S-Log3 (S-Gamut3.Cine)"
    elif "slog2" in p or "s-log2" in p:
        cam = "Sony S-Log2 (S-Gamut)"
    elif "clog3" in p or "c-log3" in p:
        cam = "Canon C-Log3 (Cinema Gamut)"
    elif "clog2" in p or "c-log2" in p or "canon" in p:
        cam = "Canon C-Log2 (Cinema Gamut)"
    elif "clog" in p or "c-log" in p:
        cam = "Canon C-Log"
    elif "logc4" in p:
        cam = "ARRI LogC4"
    elif "logc" in p or "arri" in p or "alexa" in p:
        cam = "ARRI LogC3"
    elif "red" in p or "log3g10" in p or "komodo" in p:
        cam = "RED Log3G10 (RWG)"
    elif "gen4" in p or "gen 4" in p or "pocket 4k" in p:
        cam = "Blackmagic Film Gen 4"
    elif "blackmagic" in p or "bmd" in p or "braw" in p:
        cam = "Blackmagic Film Gen 5"
    elif "panasonic" in p or "vlog" in p or "v-log" in p or "lumix" in p:
        cam = "Panasonic V-Log (V-Gamut)"
    elif "flog2" in p or "f-log2" in p:
        cam = "Fujifilm F-Log2"
    elif "flog" in p or "f-log" in p or "fuji" in p:
        cam = "Fujifilm F-Log"
    elif "dlog-m" in p or "dlog m" in p or "d-log m" in p:
        cam = "DJI D-Log M"
    elif "dlog" in p or "d-log" in p or "dji" in p:
        cam = "DJI D-Log"
    elif "nikon" in p or "nlog" in p:
        cam = "Nikon N-Log"
    elif clip is not None:
        cam = detect_camera_profile(clip)
    else:
        cam = "Rec.709 (Sin conversion Log)"

    # 2. Look principal (Movie Reference o Creative Look) + Finishing + CDL suave complementario
    movie_idx = 0
    creative_idx = 0
    finishing_idx = 13  # 13 Cinematic Soft Rolloff por defecto
    slope = [1.00, 1.00, 1.00]
    offset = [0.00, 0.00, 0.00]
    power = [1.00, 1.00, 1.00]
    sat = 1.00

    if "batman" in p or "gotham" in p or "noir" in p:
        movie_idx = 5; finishing_idx = 11
        slope = [0.98, 0.96, 0.93]; offset = [-0.006, -0.005, -0.002]; power = [1.04, 1.04, 1.03]; sat = 0.96
    elif "dune" in p or "arrakis" in p or "desierto" in p or "arena" in p:
        movie_idx = 2; finishing_idx = 10
        slope = [1.03, 1.00, 0.95]; offset = [0.003, 0.001, -0.004]; power = [1.00, 1.00, 1.01]; sat = 1.00
    elif "blade runner" in p or "cyberpunk" in p:
        movie_idx = 3; finishing_idx = 3
        slope = [1.02, 0.99, 0.96]; offset = [-0.008, 0.002, 0.010]; power = [1.03, 1.03, 1.01]; sat = 1.02
    elif "matrix" in p or "emerald" in p:
        movie_idx = 4; finishing_idx = 11
        slope = [0.97, 1.02, 0.96]; offset = [-0.008, 0.010, -0.006]; power = [1.04, 1.02, 1.04]; sat = 0.96
    elif "joker" in p or "70s" in p or "oliva" in p:
        movie_idx = 6; finishing_idx = 6
        slope = [1.00, 1.01, 0.97]; offset = [-0.003, 0.005, -0.003]; power = [1.02, 1.02, 1.03]; sat = 0.98
    elif "top gun" in p or "maverick" in p or "golden hour" in p or "atardecer" in p:
        movie_idx = 7; finishing_idx = 13
        slope = [1.03, 1.00, 0.96]; offset = [-0.004, -0.002, 0.006]; power = [1.01, 1.01, 1.00]; sat = 1.04
    elif "mad max" in p or "turquesa" in p:
        movie_idx = 8; finishing_idx = 3
        slope = [1.04, 1.00, 0.95]; offset = [-0.008, 0.004, 0.010]; power = [1.05, 1.04, 1.02]; sat = 1.05
    elif "godfather" in p or "padrino" in p:
        movie_idx = 9; finishing_idx = 11
        slope = [1.02, 0.98, 0.92]; offset = [-0.008, -0.008, -0.010]; power = [1.06, 1.05, 1.05]; sat = 0.95
    elif "budapest" in p or "pastel" in p or "wes anderson" in p:
        movie_idx = 10; finishing_idx = 5
        slope = [1.02, 1.00, 1.01]; offset = [0.006, 0.004, 0.006]; power = [0.97, 0.97, 0.97]; sat = 1.02
    elif "fight club" in p or "pelea" in p or "fincher" in p:
        movie_idx = 11; finishing_idx = 11
        slope = [0.98, 1.01, 0.96]; offset = [-0.008, 0.006, -0.002]; power = [1.04, 1.03, 1.04]; sat = 0.94
    elif "la la land" in p or "musical" in p or "romance" in p:
        movie_idx = 12; finishing_idx = 1
        slope = [1.02, 1.00, 1.02]; offset = [0.000, 0.000, 0.004]; power = [1.00, 1.00, 1.00]; sat = 1.06
    elif "interstellar" in p or "cosmos" in p:
        movie_idx = 13; finishing_idx = 9
        slope = [0.99, 1.00, 1.02]; offset = [-0.006, -0.003, 0.008]; power = [1.02, 1.02, 1.02]; sat = 0.98
    elif "amelie" in p or "paris" in p:
        movie_idx = 14; finishing_idx = 2
        slope = [1.03, 1.02, 0.94]; offset = [0.002, 0.006, -0.006]; power = [1.00, 1.00, 1.02]; sat = 1.04
    elif "drive" in p:
        movie_idx = 15; finishing_idx = 8
        slope = [1.02, 0.98, 1.04]; offset = [-0.008, -0.003, 0.010]; power = [1.04, 1.03, 1.03]; sat = 1.04
    elif "euphoria" in p or "glamour" in p or "purpura" in p:
        movie_idx = 16; finishing_idx = 1
        slope = [1.02, 0.99, 1.04]; offset = [-0.004, -0.003, 0.008]; power = [1.02, 1.01, 1.02]; sat = 1.06
    elif "blanco y negro" in p or "black & white" in p or "monocrom" in p or "b&w" in p:
        creative_idx = 16; finishing_idx = 7; sat = 0.0
    elif "kodak" in p or "2383" in p:
        creative_idx = 12; finishing_idx = 4
    elif "fuji" in p or "3513" in p:
        creative_idx = 13; finishing_idx = 6
    elif "portra" in p:
        creative_idx = 14; finishing_idx = 5
    elif "cinestill" in p or "800t" in p:
        creative_idx = 15; finishing_idx = 13
    elif "bosque" in p or "forest" in p or "naturaleza" in p or "verde" in p:
        creative_idx = 5; finishing_idx = 6
    elif "natural" in p or "limpio" in p or "clean" in p or "entrevista" in p or "interview" in p:
        creative_idx = 1 if "limpio" in p or "clean" in p or "natural" in p else 3
        finishing_idx = 13 if "limpio" in p or "clean" in p else 1
    elif "social" in p or "vibrante" in p or "commercial" in p or "youtube" in p:
        creative_idx = 4; finishing_idx = 12
    elif "frio" in p or "cold" in p or "azul" in p or "steel" in p:
        creative_idx = 8; finishing_idx = 9
    elif "oppenheimer" in p or "cine" in p or "film" in p or "pelicula" in p:
        movie_idx = 1; finishing_idx = 13
    else:
        creative_idx = 18; finishing_idx = 13  # Modern Streaming + Soft Rolloff

    # Ajustes finos de exposicion/contraste/saturacion desde prompt
    if "mas oscuro" in p or "bajar exposicion" in p or "oscuro" in p:
        slope = [v * 0.94 for v in slope]
    elif "mas brillante" in p or "subir exposicion" in p or "bright" in p:
        slope = [v * 1.08 for v in slope]

    if "alto contraste" in p or "mas contraste" in p:
        power = [v * 1.06 for v in power]
    elif "suave" in p or "soft" in p:
        power = [v * 0.95 for v in power]

    if "desaturado" in p or "muted" in p:
        sat *= 0.85
    elif ("vibrante" in p or "muy saturado" in p) and sat > 0.0:
        sat *= 1.10

    return {
        "camera": cam,
        "camera_lut": camera_lut_rel(cam),
        "movie_idx": movie_idx,
        "creative_idx": creative_idx,
        "finishing_idx": finishing_idx,
        "slope_str": f"{slope[0]:.3f} {slope[1]:.3f} {slope[2]:.3f}",
        "offset_str": f"{offset[0]:.3f} {offset[1]:.3f} {offset[2]:.3f}",
        "power_str": f"{power[0]:.3f} {power[1]:.3f} {power[2]:.3f}",
        "sat_str": f"{sat:.2f}",
    }


def _safe_set_lut(graph, node_idx, rel_or_abs):
    if not graph or not rel_or_abs:
        return False
    lut = find_lut_file(rel_or_abs) if not rel_or_abs.endswith(".dctl") else find_dctl_path()
    try:
        return bool(graph.SetLUT(node_idx, lut))
    except Exception:
        return False


def _safe_set_label(graph, node_idx, label):
    if graph and hasattr(graph, "SetNodeLabel"):
        try:
            graph.SetNodeLabel(node_idx, label)
        except Exception:
            pass


def _safe_set_cdl(clip_or_graph, parsed_info, node_idx=1):
    try:
        cdl_map = {
            "NodeIndex": str(node_idx),
            "Slope": parsed_info["slope_str"],
            "Offset": parsed_info["offset_str"],
            "Power": parsed_info["power_str"],
            "Saturation": parsed_info["sat_str"],
        }
        return bool(clip_or_graph.SetCDL(cdl_map))
    except Exception:
        return False


def _get_or_create_group(timeline, group_name):
    try:
        groups = timeline.GetColorGroupsList() or []
        for g in groups:
            if hasattr(g, "GetName") and g.GetName() == group_name:
                return g
        if hasattr(timeline, "AddColorGroup"):
            return timeline.AddColorGroup(group_name)
    except Exception:
        pass
    return None


def iter_all_timeline_clips(timeline):
    clips = []
    try:
        track_count = int(timeline.GetTrackCount("video") or 1)
    except Exception:
        track_count = 1
    for t in range(1, track_count + 1):
        try:
            items = timeline.GetItemListInTrack("video", t) or []
            clips.extend(items)
        except Exception:
            pass
    return clips


def apply_professional_workflow(project, timeline, clip, parsed_info, workflow_mode="group_multilayer", group_cache=None):
    """
    Manipula y crea capas reales en DaVinci Resolve:
      - Backup local del grado antes de editar (AddVersion)
      - 'group_multilayer': Pre-Clip (Camera Log->709 .cube) + Clip Primaries (CDL) + Post-Clip (Look + Finishing .cube)
      - 'clip_layers': Node Stack Layers (GetNodeGraph(1..4)) o Multi-Nodo serial
      - 'dctl_master': CDL Base + Chroma_Pro.dctl
    """
    clip_name = clip.GetName() or "Clip"
    cam_lut = parsed_info.get("camera_lut", "")
    mov_idx = int(parsed_info.get("movie_idx", 0))
    cre_idx = int(parsed_info.get("creative_idx", 0))
    fin_idx = int(parsed_info.get("finishing_idx", 0))

    look_label, look_lut = ("None", "")
    if mov_idx > 0 and mov_idx < len(MOVIE_REFERENCES):
        look_label, look_lut = MOVIE_REFERENCES[mov_idx]
    elif cre_idx > 0 and cre_idx < len(CREATIVE_LOOKS):
        look_label, look_lut = CREATIVE_LOOKS[cre_idx]

    fin_label, fin_lut = FINISHING_PROFILES[fin_idx] if (0 < fin_idx < len(FINISHING_PROFILES)) else ("None", "")

    # Version local de respaldo para no destruir grados previos
    try:
        if hasattr(clip, "AddVersion"):
            clip.AddVersion("Before Chroma Pro", 0)
    except Exception:
        pass

    actions = []

    if workflow_mode == "group_multilayer":
        # Activar arquitectura de capas en el proyecto
        try:
            project.SetSetting("nodeStackLayers", "4")
        except Exception:
            pass

        short_tag = "".join(ch if ch.isalnum() else "_" for ch in look_label)[:28].strip("_") or "Grade"
        grp_name = f"ChromaPro_{short_tag}"
        grp = group_cache.get(grp_name) if group_cache is not None else None
        if grp is None:
            grp = _get_or_create_group(timeline, grp_name)
            if grp is not None and group_cache is not None:
                group_cache[grp_name] = grp

        assigned = False
        if grp is not None and hasattr(clip, "AddToColorGroup"):
            try:
                assigned = bool(clip.AddToColorGroup(grp))
            except Exception:
                assigned = False

        # Clip layer: CDL Primaries (+ Camera LUT en Layer 2 si existe Node Stack)
        if _safe_set_cdl(clip, parsed_info, 1):
            actions.append("Clip N1:CDL")
        _safe_set_label(clip.GetNodeGraph(1) if hasattr(clip, "GetNodeGraph") else clip, 1, "01 EXP & CDL PRIMARIOS")

        if assigned and grp is not None:
            pre = grp.GetPreClipNodeGraph() if hasattr(grp, "GetPreClipNodeGraph") else None
            post = grp.GetPostClipNodeGraph() if hasattr(grp, "GetPostClipNodeGraph") else None
            if pre and cam_lut:
                if _safe_set_lut(pre, 1, cam_lut):
                    _safe_set_label(pre, 1, f"PRE: {parsed_info['camera'][:24]}")
                    actions.append("PreClip:Log->709")
            elif pre:
                _safe_set_label(pre, 1, "PRE: Rec.709 Base")

            # Post-Clip Node Graph: Look + Finishing en capas o nodos
            post_graph_2 = grp.GetPostClipNodeGraph(2) if hasattr(grp, "GetPostClipNodeGraph") else None
            if post and look_lut:
                if _safe_set_lut(post, 1, look_lut):
                    _safe_set_label(post, 1, f"POST: {look_label[:26]}")
                    actions.append("PostClip:Look")
            if fin_lut:
                if post_graph_2 and _safe_set_lut(post_graph_2, 1, fin_lut):
                    _safe_set_label(post_graph_2, 1, f"POST L2: {fin_label[:24]}")
                    actions.append("PostL2:Finishing")
                elif post and not look_lut and _safe_set_lut(post, 1, fin_lut):
                    actions.append("PostClip:Finishing")
        else:
            workflow_mode = "clip_layers"

    if workflow_mode == "clip_layers":
        try:
            project.SetSetting("nodeStackLayers", "4")
        except Exception:
            pass

        g1 = clip.GetNodeGraph(1) if hasattr(clip, "GetNodeGraph") else None
        g2 = clip.GetNodeGraph(2) if hasattr(clip, "GetNodeGraph") else None
        g3 = clip.GetNodeGraph(3) if hasattr(clip, "GetNodeGraph") else None
        g4 = clip.GetNodeGraph(4) if hasattr(clip, "GetNodeGraph") else None

        num_nodes = 1
        try:
            num_nodes = int((g1.GetNumNodes() if g1 else clip.GetNumNodes()) or 1)
        except Exception:
            num_nodes = 1

        if _safe_set_cdl(clip, parsed_info, 1):
            actions.append("N1:CDL")
        _safe_set_label(g1 or clip, 1, "01 EXP & CDL")

        # Distribuir en Node Stack Layers (Resolve 19/20/21) cuando existen
        if g2 is not None and g3 is not None:
            if cam_lut and _safe_set_lut(g2, 1, cam_lut):
                _safe_set_label(g2, 1, "L2 LOG -> REC.709")
                actions.append("L2:Log->709")
            if look_lut and _safe_set_lut(g3, 1, look_lut):
                _safe_set_label(g3, 1, f"L3 LOOK: {look_label[:22]}")
                actions.append("L3:Look")
            if g4 is not None and fin_lut and _safe_set_lut(g4, 1, fin_lut):
                _safe_set_label(g4, 1, f"L4 FINISH: {fin_label[:20]}")
                actions.append("L4:Finish")
        elif num_nodes >= 3:
            target = g1 or clip
            if cam_lut and _safe_set_lut(target, 2, cam_lut):
                _safe_set_label(target, 2, "02 LOG -> REC.709")
                actions.append("N2:Log->709")
            if look_lut and _safe_set_lut(target, 3, look_lut):
                _safe_set_label(target, 3, f"03 {look_label[:24]}")
                actions.append("N3:Look")
            if num_nodes >= 4 and fin_lut and _safe_set_lut(target, 4, fin_lut):
                _safe_set_label(target, 4, f"04 {fin_label[:24]}")
                actions.append("N4:Finish")
        else:
            # Clip con 1 solo nodo sin stack multicapa: priorizar conversion Log si es Log, si no Look .cube
            target = g1 or clip
            if cam_lut and _safe_set_lut(target, 1, cam_lut):
                actions.append("N1:Log->709")
            elif look_lut and _safe_set_lut(target, 1, look_lut):
                actions.append("N1:Look")

    elif workflow_mode == "dctl_master":
        _safe_set_cdl(clip, parsed_info, 1)
        target = clip.GetNodeGraph(1) if hasattr(clip, "GetNodeGraph") else clip
        if _safe_set_lut(target, 1, "Chroma_Pro.dctl"):
            actions.append("N1:Chroma_Pro.dctl+CDL")

    print(f"[ChromaPro] {clip_name}: {', '.join(actions) or 'CDL aplicado'}")
    return True


def run_gui(resolve):
    """Interfaz interactiva nativa dentro de DaVinci Resolve (Fusion UIManager)."""
    project_manager = resolve.GetProjectManager()
    project = project_manager.GetCurrentProject() if project_manager else None
    if not project:
        print("[!] No hay un proyecto abierto en DaVinci Resolve.")
        return

    try:
        project.RefreshLUTList()
    except Exception:
        pass

    timeline = project.GetCurrentTimeline()
    if not timeline:
        print("[!] No hay linea de tiempo activa.")
        return

    fusion = globals().get("fusion") or (resolve.Fusion() if hasattr(resolve, "Fusion") else None)
    if not fusion:
        clips = iter_all_timeline_clips(timeline)
        for c in clips:
            apply_professional_workflow(project, timeline, c, parse_colorist_prompt("Kodak 2383 cinema", c))
        return

    ui = fusion.UIManager
    dispatcher = globals().get("bmd", sys.modules.get("fusionscript", None)).UIDispatcher(ui)

    win = dispatcher.AddWindow({
        "WindowTitle": "Chroma Pro Studio — Capas, LUTs y Grado Cinematografico",
        "ID": "ChromaProWin",
        "Geometry": [280, 140, 600, 680],
        "Margin": 16,
        "Spacing": 8,
    }, [
        ui.VGroup([
            ui.Label({
                "Text": "<b>CHROMA PRO STUDIO</b> — Flujo Profesional Multicapa",
                "Weight": 0,
                "Font": ui.Font({"PixelSize": 18, "Bold": True}),
                "Alignment": {"AlignHCenter": True}
            }),
            ui.Label({
                "Text": "Crea Color Groups (Pre/Post Clip), Node Stack Layers, CDL y aplica tus .cube reales a todo el video.",
                "Alignment": {"AlignHCenter": True}
            }),
            ui.VGap(4),

            ui.Label({"Text": "<b>1. Indicaciones del Colorista (Prompt Natural):</b>"}),
            ui.LineEdit({
                "ID": "EditPrompt",
                "Text": "Look Kodak 2383 cinematografico para Apple Log con piel natural y rolloff suave",
                "Weight": 0
            }),
            ui.HGroup([
                ui.Button({"ID": "BtnP1", "Text": "Kodak 2383", "Weight": 1}),
                ui.Button({"ID": "BtnP2", "Text": "Oppenheimer", "Weight": 1}),
                ui.Button({"ID": "BtnP3", "Text": "Blade Runner", "Weight": 1}),
                ui.Button({"ID": "BtnP4", "Text": "The Batman", "Weight": 1}),
                ui.Button({"ID": "BtnP5", "Text": "Fuji 3513", "Weight": 1}),
            ]),
            ui.VGap(4),

            ui.Label({"Text": "<b>2. Alcance en Linea de Tiempo:</b>"}),
            ui.ComboBox({"ID": "ComboTarget", "Weight": 0}),

            ui.Label({"Text": "<b>3. Camara / Espacio Log -> Rec.709 (Capa Pre-Clip / L2):</b>"}),
            ui.ComboBox({"ID": "ComboCamera", "Weight": 0}),

            ui.Label({"Text": "<b>4. Referencia de Pelicula (16 Hollywood Master Prints):</b>"}),
            ui.ComboBox({"ID": "ComboMovie", "Weight": 0}),

            ui.Label({"Text": "<b>5. LUT Creativa (Alternativa a Pelicula):</b>"}),
            ui.ComboBox({"ID": "ComboCreative", "Weight": 0}),

            ui.Label({"Text": "<b>6. Perfil de Acabado (Finishing Layer):</b>"}),
            ui.ComboBox({"ID": "ComboFinishing", "Weight": 0}),

            ui.Label({"Text": "<b>7. Arquitectura de Capas / Nodos en Resolve:</b>"}),
            ui.ComboBox({"ID": "ComboMode", "Weight": 0}),
            ui.VGap(8),

            ui.Button({
                "ID": "BtnApply",
                "Text": "APLICAR CAPAS Y ESTILO AL VIDEO COMPLETO",
                "Weight": 0,
                "Font": ui.Font({"PixelSize": 14, "Bold": True}),
                "BackgroundColor": [0.14, 0.45, 0.85, 1.0]
            }),
            ui.VGap(4),
            ui.Label({
                "ID": "LblStatus",
                "Text": "Listo. Selecciona capas o escribe un prompt y presiona Aplicar.",
                "Alignment": {"AlignHCenter": True}
            })
        ])
    ])

    items = win.GetItems()
    items["ComboTarget"].AddItem("Toda la Linea de Tiempo (Todas las pistas de video)")
    items["ComboTarget"].AddItem("Solo Clip Actual (bajo el cabezal)")
    for label, _ in CAMERA_PROFILES:
        items["ComboCamera"].AddItem(label)
    for label, _ in MOVIE_REFERENCES:
        items["ComboMovie"].AddItem(label)
    for label, _ in CREATIVE_LOOKS:
        items["ComboCreative"].AddItem(label)
    for label, _ in FINISHING_PROFILES:
        items["ComboFinishing"].AddItem(label)

    items["ComboMode"].AddItem("Multicapa Timeline ColorGroup (Pre-Clip Log + CDL + Post-Clip Look)")
    items["ComboMode"].AddItem("Node Stack Layers en Clip (Capas 1..4 / Multi-Nodo + .cube)")
    items["ComboMode"].AddItem("DCTL GPU Maestro (Chroma_Pro.dctl + CDL Primario)")

    items["ComboMovie"].CurrentIndex = 0
    items["ComboCreative"].CurrentIndex = 12  # Kodak 2383
    items["ComboFinishing"].CurrentIndex = 13 # Soft Rolloff

    def _preset(text, mov_i=0, cre_i=0, fin_i=13):
        items["EditPrompt"].Text = text
        items["ComboMovie"].CurrentIndex = mov_i
        items["ComboCreative"].CurrentIndex = cre_i
        items["ComboFinishing"].CurrentIndex = fin_i

    win.On.BtnP1.Clicked = lambda ev: _preset("Look Kodak 2383 autentico con sombras ricas y piel cremosa", 0, 12, 4)
    win.On.BtnP2.Clicked = lambda ev: _preset("Look Oppenheimer 70mm Vision3 con piel equilibrada y rolloff cine", 1, 0, 13)
    win.On.BtnP3.Clicked = lambda ev: _preset("Look Blade Runner 2049 neon teal and orange con negros profundos", 3, 0, 3)
    win.On.BtnP4.Clicked = lambda ev: _preset("Look The Batman dark amber noir con contraste profundo", 5, 0, 11)
    win.On.BtnP5.Clicked = lambda ev: _preset("Look Fuji 3513 con verdes esmeralda y piel rosada limpia", 0, 13, 6)

    def on_apply(ev):
        try:
            project.RefreshLUTList()
        except Exception:
            pass

        prompt_text = items["EditPrompt"].Text
        target_idx = items["ComboTarget"].CurrentIndex
        cam_idx = items["ComboCamera"].CurrentIndex
        mov_idx = items["ComboMovie"].CurrentIndex
        cre_idx = items["ComboCreative"].CurrentIndex
        fin_idx = items["ComboFinishing"].CurrentIndex
        mode_map = ["group_multilayer", "clip_layers", "dctl_master"]
        mode = mode_map[min(len(mode_map) - 1, max(0, items["ComboMode"].CurrentIndex))]

        items["LblStatus"].Text = "Creando capas, Color Groups y aplicando LUTs reales..."

        if target_idx == 1:
            cur = timeline.GetCurrentVideoItem()
            clips_to_process = [cur] if cur else iter_all_timeline_clips(timeline)[:1]
        else:
            clips_to_process = iter_all_timeline_clips(timeline)

        if not clips_to_process:
            items["LblStatus"].Text = "No se encontraron clips en la linea de tiempo."
            return

        count = 0
        grp_cache = {}
        last_cam = ""
        for clip in clips_to_process:
            parsed = parse_colorist_prompt(prompt_text, clip=clip)
            if cam_idx > 0 and cam_idx < len(CAMERA_PROFILES):
                parsed["camera"] = CAMERA_PROFILES[cam_idx][0]
                parsed["camera_lut"] = CAMERA_PROFILES[cam_idx][1]
            if mov_idx > 0 and mov_idx < len(MOVIE_REFERENCES):
                parsed["movie_idx"] = mov_idx
                parsed["creative_idx"] = 0
            elif cre_idx > 0 and cre_idx < len(CREATIVE_LOOKS):
                parsed["creative_idx"] = cre_idx
                parsed["movie_idx"] = 0
            if fin_idx >= 0 and fin_idx < len(FINISHING_PROFILES):
                parsed["finishing_idx"] = fin_idx

            if apply_professional_workflow(project, timeline, clip, parsed, mode, grp_cache):
                count += 1
                last_cam = parsed["camera"]

        items["LblStatus"].Text = f"Listo: {count} clip(s) gradados ({mode}) | Camara: {last_cam}"

    win.On.BtnApply.Clicked = on_apply
    win.On.ChromaProWin.Close = lambda ev: dispatcher.ExitLoop()
    win.Show()
    dispatcher.RunLoop()
    win.Hide()


def main():
    print("=========================================================================")
    print("      CHROMA PRO STUDIO — FLUJO DE COLOR PROFESIONAL MULTICAPA")
    print("=========================================================================")
    resolve = get_resolve()
    if not resolve:
        print("[i] DaVinci Resolve no esta ejecutandose o ejecute desde Workspace -> Scripts -> Color.")
        return
    run_gui(resolve)


if __name__ == "__main__":
    main()
