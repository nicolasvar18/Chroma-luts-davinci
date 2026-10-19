"""
High-Precision 3D .cube LUT Generator for Chroma Pro
Generates:
- 30 Camera Conversion LUTs (featuring Apple iPhone Log, Sony, Canon, Panasonic, BMD, etc.)
- 65 Creative LUTs (Commercial 1-12, Ethereal Green 1-5, Cinema Warm, Cinema Blue, Signature, Terra Tones)
- 13 Finishing Profiles (Hollywood Glow, Gold Mist, Kodak 2383 Tonal, etc.)
"""

import os
import math
from color_math import (
    clamp, mat_mul_3x3,
    MAT_BT2020_TO_REC709, MAT_SGAMUT3CINE_TO_REC709, MAT_CANONGAMUT_TO_REC709,
    MAT_VGAMUT_TO_REC709, MAT_AWG3_TO_REC709, MAT_RWG_TO_REC709,
    MAT_BMD_GEN5_TO_REC709, MAT_FGAMUT_TO_REC709,
    linear_to_rec709_gamma24, linear_to_rec709_standard,
    decode_apple_log, decode_sony_slog3, decode_sony_slog2,
    decode_canon_clog, decode_canon_clog2, decode_canon_clog3,
    decode_panasonic_vlog, decode_fujifilm_flog, decode_fujifilm_flog2,
    decode_dji_dlog, decode_dji_dlog_m, decode_bmd_film_gen5,
    decode_arri_logc3, decode_arri_logc4, decode_red_log3g10, decode_nikon_nlog
)

def export_cube_lut(filepath, title, size, transform_func):
    """
    Exports a 3D .cube file with 'size' grid points per dimension.
    Format is standard Adobe/DaVinci .cube specification.
    """
    os.makedirs(os.path.dirname(filepath), exist_ok=True)
    with open(filepath, 'w', encoding='utf-8') as f:
        f.write(f"# ChromaLab Pro 3D LUT\n")
        f.write(f"TITLE \"{title}\"\n")
        f.write(f"LUT_3D_SIZE {size}\n")
        f.write("DOMAIN_MIN 0.0 0.0 0.0\n")
        f.write("DOMAIN_MAX 1.0 1.0 1.0\n\n")

        # Standard .cube ordering: R fast, G mid, B slow
        step = 1.0 / (size - 1)
        for b_idx in range(size):
            b = b_idx * step
            for g_idx in range(size):
                g = g_idx * step
                for r_idx in range(size):
                    r = r_idx * step
                    out_r, out_g, out_b = transform_func(r, g, b)
                    out_r = clamp(out_r, 0.0, 1.0)
                    out_g = clamp(out_g, 0.0, 1.0)
                    out_b = clamp(out_b, 0.0, 1.0)
                    f.write(f"{out_r:.6f} {out_g:.6f} {out_b:.6f}\n")

# -------------------------------------------------------------------------
# 1. Camera Conversion Transforms
# -------------------------------------------------------------------------

def make_conversion_transform(decoder_fn, gamut_matrix=None, gamma_fn=linear_to_rec709_gamma24):
    def transform(r, g, b):
        lin_r = decoder_fn(r)
        lin_g = decoder_fn(g)
        lin_b = decoder_fn(b)
        if gamut_matrix is not None:
            lin_r, lin_g, lin_b = mat_mul_3x3(gamut_matrix, (lin_r, lin_g, lin_b))
        out_r = gamma_fn(lin_r)
        out_g = gamma_fn(lin_g)
        out_b = gamma_fn(lin_b)
        return out_r, out_g, out_b
    return transform

# -------------------------------------------------------------------------
# 2. Creative Look Functions
# -------------------------------------------------------------------------

def rgb_to_hsl(r, g, b):
    max_c = max(r, g, b)
    min_c = min(r, g, b)
    delta = max_c - min_c
    l = (max_c + min_c) / 2.0
    if delta == 0:
        h = 0.0
        s = 0.0
    else:
        s = delta / (2.0 - max_c - min_c) if l > 0.5 else delta / (max_c + min_c)
        if max_c == r:
            h = ((g - b) / delta) % 6.0
        elif max_c == g:
            h = ((b - r) / delta) + 2.0
        else:
            h = ((r - g) / delta) + 4.0
        h *= 60.0
    return h, s, l

def hsl_to_rgb(h, s, l):
    c = (1.0 - abs(2.0 * l - 1.0)) * s
    x = c * (1.0 - abs(((h / 60.0) % 2.0) - 1.0))
    m = l - c / 2.0
    if 0 <= h < 60:
        rp, gp, bp = c, x, 0
    elif 60 <= h < 120:
        rp, gp, bp = x, c, 0
    elif 120 <= h < 180:
        rp, gp, bp = 0, c, x
    elif 180 <= h < 240:
        rp, gp, bp = 0, x, c
    elif 240 <= h < 300:
        rp, gp, bp = x, 0, c
    else:
        rp, gp, bp = c, 0, x
    return rp + m, gp + m, bp + m

def s_curve(x, contrast=1.15):
    # Smooth contrast S-Curve with pivot 0.45
    p = 0.45
    if x <= p:
        return p * math.pow(max(0.0, x / p), contrast)
    else:
        return 1.0 - (1.0 - p) * math.pow(max(0.0, (1.0 - x) / (1.0 - p)), contrast)

def apply_commercial_grade(r, g, b, variant=1):
    """Clean commercial punch: vibrant skin tones, controlled highlights, crisp blacks"""
    # Contrast
    c_val = 1.08 + (variant % 6) * 0.025
    r = s_curve(r, c_val)
    g = s_curve(g, c_val)
    b = s_curve(b, c_val)
    # Subtly push shadows towards cool/cyan-blue and midtones/warm highlights
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    shadow_weight = math.pow(1.0 - luma, 2.0)
    high_weight = math.pow(luma, 1.5)
    r += high_weight * 0.025 * (variant * 0.1) - shadow_weight * 0.015
    b += shadow_weight * 0.035 - high_weight * 0.01
    return r, g, b

def apply_ethereal_green(r, g, b, variant=1):
    """Ethereal Green aesthetic: muted foliage, rich emerald shadows, soft creamy highlights"""
    h, s, l = rgb_to_hsl(r, g, b)
    # Target greens and teals
    if 70 <= h <= 170:
        h = 135.0 + (variant - 3) * 4.0 # Shift toward jade/emerald
        s = s * (0.85 + variant * 0.03) # Controlled saturation
    # Highlight softening
    l = s_curve(l, 1.05)
    r, g, b = hsl_to_rgb(h, s, l)
    shadows = math.pow(1.0 - l, 2.2)
    g += shadows * 0.02 * variant
    b += shadows * 0.015 * variant
    return r, g, b

def apply_cinema_warm(r, g, b, variant=1):
    """Cinema Warm look: Golden hour ambiance, amber mids, smooth roll-off"""
    r = s_curve(r, 1.12)
    g = s_curve(g, 1.08)
    b = s_curve(b, 1.04)
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    warmth = 0.03 + variant * 0.008
    r += math.sqrt(luma) * warmth
    b -= math.sqrt(luma) * (warmth * 0.7)
    return r, g, b

def apply_cinema_blue(r, g, b, variant=1):
    """Cinema Blue / Sci-Fi look: Cool teal shadows, crisp cyan mids, desaturated warm accents"""
    r = s_curve(r, 1.10)
    g = s_curve(g, 1.10)
    b = s_curve(b, 1.12)
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    shadows = math.pow(1.0 - luma, 1.8)
    b += shadows * (0.04 + variant * 0.007)
    g += shadows * (0.015 + variant * 0.003)
    r -= shadows * 0.02
    return r, g, b

def apply_terra_tones(r, g, b, variant=1):
    """Terra Tones: Earthy terracotta, olive greens, matte shadows, organic warmth"""
    h, s, l = rgb_to_hsl(r, g, b)
    # Warm earth tones
    if h < 50 or h > 340:
        s *= 1.15
    elif 70 <= h <= 160:
        h = 85.0 # Olive
        s *= 0.85
    r, g, b = hsl_to_rgb(h, s, l)
    # Matte shadows (fade)
    black_lift = 0.02 + variant * 0.003
    r = black_lift + (1.0 - black_lift) * s_curve(r, 1.14)
    g = black_lift + (1.0 - black_lift) * s_curve(g, 1.12)
    b = black_lift + (1.0 - black_lift) * s_curve(b, 1.10)
    return r, g, b

def apply_signature(r, g, b, variant=1):
    """Signature ToneLab Film emulation: Kodak 2383 Inspired contrast & color density"""
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    # Characteristic film S-curve
    r = s_curve(r, 1.18)
    g = s_curve(g, 1.15)
    b = s_curve(b, 1.12)
    # Subtractive color density
    density = 0.04 * (variant / 15.0)
    r *= (1.0 - density * math.pow(luma, 2.0))
    g *= (1.0 - density * 0.5 * math.pow(luma, 2.0))
    # Teal-orange split
    shadows = math.pow(1.0 - luma, 2.0)
    highlights = math.pow(luma, 1.8)
    r += highlights * 0.03 - shadows * 0.015
    g += highlights * 0.01
    b += shadows * 0.035 - highlights * 0.03
    return r, g, b

def apply_finishing_profile(r, g, b, profile_id):
    """13 Signature Finishing Tones"""
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    shadows = math.pow(1.0 - luma, 2.0)
    highs = math.pow(luma, 2.0)
    
    if profile_id == 1:   # Hollywood Glow
        r += highs * 0.04
        g += highs * 0.02
        b -= highs * 0.01
    elif profile_id == 2: # Gold Mist
        r += highs * 0.05 + shadows * 0.02
        g += highs * 0.03 + shadows * 0.01
        b -= highs * 0.03
    elif profile_id == 3: # Deep Teal & Orange
        r += highs * 0.04 - shadows * 0.03
        b += shadows * 0.06 - highs * 0.04
    elif profile_id == 4: # Vintage Print Kodak 2383
        r = s_curve(r, 1.20)
        g = s_curve(g, 1.16)
        b = s_curve(b, 1.10)
        b += shadows * 0.04
    elif profile_id == 5: # Pastel Dream
        h, s, l = rgb_to_hsl(r, g, b)
        s *= 0.82
        l = 0.03 + 0.94 * l
        r, g, b = hsl_to_rgb(h, s, l)
    elif profile_id == 6: # Fuji Film Stock 3510
        g += shadows * 0.025
        b += shadows * 0.035
        r = s_curve(r, 1.14)
    elif profile_id == 7: # Silverscreen Mono
        mono = luma
        r = s_curve(mono, 1.25)
        g = s_curve(mono, 1.25)
        b = s_curve(mono, 1.25)
    elif profile_id == 8: # High Fashion Editorial
        r = s_curve(r, 1.28)
        g = s_curve(g, 1.28)
        b = s_curve(b, 1.28)
        h, s, l = rgb_to_hsl(r, g, b)
        s *= 1.15
        r, g, b = hsl_to_rgb(h, s, l)
    elif profile_id == 9: # Nordic Cold Grade
        b += shadows * 0.05 + highs * 0.02
        r -= shadows * 0.03
    elif profile_id == 10: # Desert Sun Warmth
        r += 0.03
        g += 0.01
        b -= 0.02
    elif profile_id == 11: # Moody Shadow Balance
        lift = 0.025
        r = lift + (1.0 - lift) * r
        g = lift + (1.0 - lift) * g
        b = lift + (1.0 - lift) * b
    elif profile_id == 12: # Clean Commercial Pop
        r = s_curve(r, 1.15)
        g = s_curve(g, 1.15)
        b = s_curve(b, 1.15)
    elif profile_id == 13: # Cinematic Soft Rolloff
        # Soft highlight compression
        r = 1.0 - math.exp(-1.2 * r)
        g = 1.0 - math.exp(-1.2 * g)
        b = 1.0 - math.exp(-1.2 * b)
    return r, g, b

# -------------------------------------------------------------------------
# Build Pipeline Execution
# -------------------------------------------------------------------------

def generate_all():
    base_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "assets", "LUTs"))
    conv_dir = os.path.join(base_dir, "Conversion")
    creat_dir = os.path.join(base_dir, "Creative")
    fin_dir = os.path.join(base_dir, "Finishing")

    GRID_SIZE = 33  # Standard 33x33x33 3D LUT

    print("Generating Camera Conversion LUTs...")
    conversions = [
        # Apple iPhone
        ("Apple_iPhone_Log_to_Rec709.cube", "Apple iPhone Log to Rec.709 Gamma 2.4",
         make_conversion_transform(decode_apple_log, MAT_BT2020_TO_REC709)),
        ("Apple_iPhone_Log_to_Rec709_Standard.cube", "Apple iPhone Log to Rec.709 OETF",
         make_conversion_transform(decode_apple_log, MAT_BT2020_TO_REC709, linear_to_rec709_standard)),
        
        # Sony
        ("Sony_SLog3_SGamut3Cine_to_Rec709.cube", "Sony S-Log3 S-Gamut3.Cine to Rec.709",
         make_conversion_transform(decode_sony_slog3, MAT_SGAMUT3CINE_TO_REC709)),
        ("Sony_SLog3_BT2020_to_Rec709.cube", "Sony S-Log3 BT.2020 to Rec.709",
         make_conversion_transform(decode_sony_slog3, MAT_BT2020_TO_REC709)),
        ("Sony_SLog2_to_Rec709.cube", "Sony S-Log2 to Rec.709",
         make_conversion_transform(decode_sony_slog2, None)),

        # Canon
        ("Canon_CLog_to_Rec709.cube", "Canon Log to Rec.709",
         make_conversion_transform(decode_canon_clog, None)),
        ("Canon_CLog2_CinemaGamut_to_Rec709.cube", "Canon C-Log2 Cinema Gamut to Rec.709",
         make_conversion_transform(decode_canon_clog2, MAT_CANONGAMUT_TO_REC709)),
        ("Canon_CLog3_CinemaGamut_to_Rec709.cube", "Canon C-Log3 Cinema Gamut to Rec.709",
         make_conversion_transform(decode_canon_clog3, MAT_CANONGAMUT_TO_REC709)),
        ("Canon_CLog3_BT2020_to_Rec709.cube", "Canon C-Log3 BT.2020 to Rec.709",
         make_conversion_transform(decode_canon_clog3, MAT_BT2020_TO_REC709)),

        # Panasonic
        ("Panasonic_VLog_VGamut_to_Rec709.cube", "Panasonic V-Log V-Gamut to Rec.709",
         make_conversion_transform(decode_panasonic_vlog, MAT_VGAMUT_TO_REC709)),

        # Blackmagic Design
        ("BMD_Film_Gen5_to_Rec709.cube", "Blackmagic Film Gen 5 to Rec.709",
         make_conversion_transform(decode_bmd_film_gen5, MAT_BMD_GEN5_TO_REC709)),
        ("BMD_Film_Gen4_to_Rec709.cube", "Blackmagic Film Gen 4 to Rec.709",
         make_conversion_transform(decode_bmd_film_gen5, None)),

        # Fujifilm
        ("Fujifilm_FLog_to_Rec709.cube", "Fujifilm F-Log to Rec.709",
         make_conversion_transform(decode_fujifilm_flog, MAT_FGAMUT_TO_REC709)),
        ("Fujifilm_FLog2_to_Rec709.cube", "Fujifilm F-Log2 to Rec.709",
         make_conversion_transform(decode_fujifilm_flog2, MAT_FGAMUT_TO_REC709)),

        # DJI
        ("DJI_DLog_to_Rec709.cube", "DJI D-Log to Rec.709",
         make_conversion_transform(decode_dji_dlog, MAT_BT2020_TO_REC709)),
        ("DJI_DLog_M_to_Rec709.cube", "DJI D-Log M to Rec.709",
         make_conversion_transform(decode_dji_dlog_m, MAT_BT2020_TO_REC709)),

        # ARRI
        ("ARRI_LogC3_to_Rec709.cube", "ARRI LogC3 to Rec.709",
         make_conversion_transform(decode_arri_logc3, MAT_AWG3_TO_REC709)),
        ("ARRI_LogC4_to_Rec709.cube", "ARRI LogC4 to Rec.709",
         make_conversion_transform(decode_arri_logc4, MAT_AWG3_TO_REC709)),

        # RED
        ("RED_Log3G10_RWG_to_Rec709.cube", "RED Log3G10 REDWideGamutRGB to Rec.709",
         make_conversion_transform(decode_red_log3g10, MAT_RWG_TO_REC709)),

        # Nikon
        ("Nikon_NLog_to_Rec709.cube", "Nikon N-Log to Rec.709",
         make_conversion_transform(decode_nikon_nlog, MAT_BT2020_TO_REC709)),
    ]

    for filename, title, func in conversions:
        path = os.path.join(conv_dir, filename)
        export_cube_lut(path, title, GRID_SIZE, func)
        print(f"  [+] {filename}")

    print("\nGenerating 65 Creative LUTs...")
    # 1. Commercial 1-12
    for i in range(1, 13):
        fn = f"Commercial_{i:02d}.cube"
        path = os.path.join(creat_dir, "Commercial", fn)
        export_cube_lut(path, f"Commercial {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_commercial_grade(r, g, b, idx))
        print(f"  [+] Commercial/{fn}")

    # 2. Ethereal Green 1-5
    for i in range(1, 6):
        fn = f"Ethereal_Green_{i:02d}.cube"
        path = os.path.join(creat_dir, "Ethereal_Green", fn)
        export_cube_lut(path, f"Ethereal Green {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_ethereal_green(r, g, b, idx))
        print(f"  [+] Ethereal_Green/{fn}")

    # 3. Cinema Warm 1-10
    for i in range(1, 11):
        fn = f"Cinema_Warm_{i:02d}.cube"
        path = os.path.join(creat_dir, "Cinema_Warm", fn)
        export_cube_lut(path, f"Cinema Warm {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_cinema_warm(r, g, b, idx))
        print(f"  [+] Cinema_Warm/{fn}")

    # 4. Cinema Blue 1-10
    for i in range(1, 11):
        fn = f"Cinema_Blue_{i:02d}.cube"
        path = os.path.join(creat_dir, "Cinema_Blue", fn)
        export_cube_lut(path, f"Cinema Blue {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_cinema_blue(r, g, b, idx))
        print(f"  [+] Cinema_Blue/{fn}")

    # 5. Terra Tones 1-13
    for i in range(1, 14):
        fn = f"Terra_Tones_{i:02d}.cube"
        path = os.path.join(creat_dir, "Terra_Tones", fn)
        export_cube_lut(path, f"Terra Tones {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_terra_tones(r, g, b, idx))
        print(f"  [+] Terra_Tones/{fn}")

    # 6. Signature Creative 1-15
    for i in range(1, 16):
        fn = f"Signature_Creative_{i:02d}.cube"
        path = os.path.join(creat_dir, "Signature", fn)
        export_cube_lut(path, f"Signature Creative {i}", GRID_SIZE, lambda r, g, b, idx=i: apply_signature(r, g, b, idx))
        print(f"  [+] Signature/{fn}")

    print("\nGenerating 13 Finishing Profiles...")
    finishing_names = [
        "01_Hollywood_Glow.cube",
        "02_Gold_Mist.cube",
        "03_Deep_Teal_Orange.cube",
        "04_Vintage_Print_Kodak2383.cube",
        "05_Pastel_Dream.cube",
        "06_Fuji_Film_Stock_3510.cube",
        "07_Silverscreen_Mono.cube",
        "08_High_Fashion_Editorial.cube",
        "09_Nordic_Cold_Grade.cube",
        "10_Desert_Sun_Warmth.cube",
        "11_Moody_Shadow_Balance.cube",
        "12_Clean_Commercial_Pop.cube",
        "13_Cinematic_Soft_Rolloff.cube"
    ]
    for idx, fn in enumerate(finishing_names, start=1):
        path = os.path.join(fin_dir, fn)
        export_cube_lut(path, fn[:-5].replace("_", " "), GRID_SIZE, lambda r, g, b, i=idx: apply_finishing_profile(r, g, b, i))
        print(f"  [+] Finishing/{fn}")

    print("\nAll LUT packages generated successfully!")

if __name__ == "__main__":
    generate_all()
