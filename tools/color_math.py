"""
Color Science Mathematical Models for Camera Log Conversions & Creative Color Grading
Supports: Apple Log (iPhone 15/16 Pro), Sony S-Log, Canon C-Log, Panasonic V-Log,
          BMD Film, Fujifilm F-Log, DJI D-Log, ARRI LogC, RED Log3G10, Nikon N-Log.
"""

import math

def clamp(val, min_v=0.0, max_v=1.0):
    return max(min_v, min(max_v, val))

# -------------------------------------------------------------------------
# Matrix Utilities (3x3 * 3x1)
# -------------------------------------------------------------------------
def mat_mul_3x3(m, rgb):
    r = m[0][0]*rgb[0] + m[0][1]*rgb[1] + m[0][2]*rgb[2]
    g = m[1][0]*rgb[0] + m[1][1]*rgb[1] + m[1][2]*rgb[2]
    b = m[2][0]*rgb[0] + m[2][1]*rgb[1] + m[2][2]*rgb[2]
    return (r, g, b)

# -------------------------------------------------------------------------
# Standard Gamut Matrices (to Rec.709 Linear)
# -------------------------------------------------------------------------
# ITU-R BT.2020 to Rec.709 (used by Apple Log, DJI, Sony S-Gamut3 options)
MAT_BT2020_TO_REC709 = [
    [ 1.6604910, -0.5876411, -0.0728499],
    [-0.1245505,  1.1328999, -0.0083494],
    [-0.0181508, -0.1005789,  1.1187297]
]

# Sony S-Gamut3.Cine to Rec.709
MAT_SGAMUT3CINE_TO_REC709 = [
    [ 1.599434, -0.521503, -0.077931],
    [-0.201484,  1.305260, -0.103776],
    [-0.016616, -0.154098,  1.170714]
]

# Canon Cinema Gamut to Rec.709
MAT_CANONGAMUT_TO_REC709 = [
    [ 1.7058, -0.6242, -0.0816],
    [-0.1197,  1.1578, -0.0381],
    [-0.0234, -0.1244,  1.1478]
]

# Panasonic V-Gamut to Rec.709
MAT_VGAMUT_TO_REC709 = [
    [ 1.806576, -0.695697, -0.110879],
    [-0.170090,  1.305954, -0.135864],
    [-0.025206, -0.154465,  1.179671]
]

# ARRI Wide Gamut 3 to Rec.709
MAT_AWG3_TO_REC709 = [
    [ 1.6175, -0.5373, -0.0802],
    [-0.0706,  1.1346, -0.0640],
    [-0.0211, -0.1570,  1.1781]
]

# REDWideGamutRGB to Rec.709
MAT_RWG_TO_REC709 = [
    [ 1.6705, -0.5401, -0.1304],
    [-0.0988,  1.1895, -0.0907],
    [-0.0157, -0.1114,  1.1271]
]

# BMD Wide Gamut Gen 5 to Rec.709
MAT_BMD_GEN5_TO_REC709 = [
    [ 1.7124, -0.6053, -0.1071],
    [-0.1448,  1.2361, -0.0913],
    [-0.0199, -0.1189,  1.1388]
]

# Fuji F-Gamut to Rec.709
MAT_FGAMUT_TO_REC709 = [
    [ 1.6508, -0.5694, -0.0814],
    [-0.1352,  1.1812, -0.0460],
    [-0.0215, -0.1211,  1.1426]
]

# -------------------------------------------------------------------------
# OETF (Linear to Rec.709 Gamma 2.4 / Gamma 2.2 / BT.1886)
# -------------------------------------------------------------------------
def linear_to_rec709_gamma24(linear_val):
    """Rec.709 Gamma 2.4 with smooth shadow toe rolloff"""
    if linear_val <= 0.0:
        return 0.0
    # Soft knee / highlight rolloff
    v = linear_val / (1.0 + linear_val * 0.18)
    return math.pow(v, 1.0 / 2.4)

def linear_to_rec709_standard(linear_val):
    """Standard ITU-R BT.709 OETF"""
    if linear_val < 0.018:
        return linear_val * 4.5
    return 1.099 * math.pow(linear_val, 0.45) - 0.099

# -------------------------------------------------------------------------
# Camera Log Decoding Functions (Log to Scene Linear)
# -------------------------------------------------------------------------

def decode_apple_log(P):
    """
    Official Apple Log Profile White Paper transfer function.
    Decodes normalized encoded value P (0..1) to scene reflectance R.
    """
    R0 = -0.05641088
    Rt = 0.01
    c = 47.28711236
    beta = 0.00964052
    gamma = 0.08550479
    delta = 0.69336945
    Pt = c * ((Rt - R0) ** 2)  # ~0.20855

    if P >= Pt:
        return math.pow(2.0, (P - delta) / gamma) - beta
    elif P >= 0.0:
        return math.sqrt(max(0.0, P / c)) + R0
    else:
        return R0

def decode_sony_slog3(slog):
    """Sony S-Log3 to Linear"""
    if slog >= 171.2102946929 / 1023.0:
        return math.pow(10.0, (slog * 1023.0 - 420.0) / 261.5) * (0.18 + 0.01) - 0.01
    else:
        return (slog * 1023.0 - 95.0) * 0.18 / 87.25 / 1.12

def decode_sony_slog2(slog):
    """Sony S-Log2 to Linear"""
    if slog <= 0.030001222851889303:
        return max(0.0, (slog - 0.030001222851889303) / 3.53881278538813)
    return (math.pow(10.0, ((slog - 0.030001222851889303) / 0.4326962489835707)) - 1.0) / 219.0 * 155.0 / 100.0

def decode_canon_clog(clog):
    """Canon Log to Linear"""
    if clog > 0.0730597:
        return (math.pow(10.0, (clog - 0.0730597) / 0.529136) - 1.0) * 0.18 / 8.0
    return (clog - 0.0730597) * 0.18 / (8.0 * 0.529136 * math.log(10.0))

def decode_canon_clog2(clog):
    """Canon Log 2 to Linear"""
    if clog >= 0.06286:
        return (math.pow(10.0, (clog - 0.06286) / 0.24136) - 1.0) * 0.18 / 87.0
    return (clog - 0.06286) * 0.18 / (87.0 * 0.24136 * math.log(10.0))

def decode_canon_clog3(clog):
    """Canon Log 3 to Linear"""
    if clog >= 0.0730597:
        return (math.pow(10.0, (clog - 0.0730597) / 0.38048) - 1.0) * 0.18 / 31.0
    return (clog - 0.0730597) * 0.18 / (31.0 * 0.38048 * math.log(10.0))

def decode_panasonic_vlog(vlog):
    """Panasonic V-Log to Linear"""
    cut1 = 0.01
    b = 0.0075
    c = 0.241514
    d = 0.598206
    if vlog < 0.181:
        return (vlog - 0.125) / 5.6
    return math.pow(10.0, (vlog - d) / c) - b

def decode_fujifilm_flog(flog):
    """Fujifilm F-Log to Linear"""
    a = 0.555556
    b = 0.009468
    c = 0.344676
    d = 0.790453
    e = 8.735631
    f = 0.092864
    if flog >= 0.100537775223865:
        return math.pow(10.0, (flog - d) / c) / a - b
    return (flog - f) / e

def decode_fujifilm_flog2(flog):
    """Fujifilm F-Log2 to Linear"""
    a = 5.555556
    b = 0.064829
    c = 0.245281
    d = 0.384316
    e = 8.799461
    f = 0.092864
    if flog >= 0.100686685370811:
        return math.pow(10.0, (flog - d) / c) / a - b
    return (flog - f) / e

def decode_dji_dlog(dlog):
    """DJI D-Log to Linear"""
    if dlog <= 0.14:
        return (dlog - 0.0929) / 6.025
    return (math.pow(10.0, (dlog - 0.398764) / 0.2263) - 1.0) / 15.0

def decode_dji_dlog_m(dlog):
    """DJI D-Log M to Linear"""
    if dlog <= 0.15:
        return max(0.0, (dlog - 0.08) / 5.5)
    return math.pow(10.0, (dlog - 0.42) / 0.26) * 0.18

def decode_bmd_film_gen5(bmd):
    """Blackmagic Film Gen 5 to Linear"""
    a = 0.07329248
    b = 0.098
    c = 1.0 / 0.087
    if bmd <= 0.0844:
        return max(0.0, (bmd - 0.05) / 4.5)
    return math.pow(2.0, (bmd - 0.5) / 0.09) * 0.18

def decode_arri_logc3(logc):
    """ARRI LogC3 (EI 800) to Linear"""
    cut = 0.010591
    a = (2.0 ** 14 - 1.0) / 0.95
    b = (180.0 - 16.0) / 0.95
    c = 0.24719
    d = 0.385537
    e = 8.0
    f = 0.092809
    if logc > e * cut + f:
        return (math.pow(10.0, (logc - d) / c) - 0.010591) / 0.989409
    return (logc - f) / e

def decode_arri_logc4(logc):
    """ARRI LogC4 to Linear"""
    a = (math.pow(2.0, 18.0) - 16.0) / 117.45
    b = (1023.0 - 95.0) / 1023.0
    c = 95.0 / 1023.0
    s = (logc - c) / b
    if s >= 0.0:
        return (math.pow(2.0, s * 14.0 - 6.0) - 0.015625)
    return s * 0.015625

def decode_red_log3g10(red):
    """RED Log3G10 to Linear"""
    a = 0.224282
    b = 155.975327
    c = 0.01
    g = 0.01
    if red < 0.0:
        return (red / 0.01) * c
    return (math.pow(10.0, red / a) - 1.0) / b - c

def decode_nikon_nlog(nlog):
    """Nikon N-Log to Linear"""
    if nlog < 0.328:
        return (nlog / 0.65) * 0.018
    return math.pow(10.0, (nlog - 0.616) / 0.15) * 0.18
