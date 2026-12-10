#!/usr/bin/env python3
"""
Aqulify Import/Export és Sávcsökkentő modul.
Támogatja:
- Equalizer APO (.txt): Preamp, Filter, Channel (L/R/all), Delay (ms/samples),
  Convolution (.wav), GraphicEQ, Include (sandboxing, ciklusvédelem), Copy
- CamillaDSP (.yml, .yaml): Biquad, Delay, Gain, Conv, pipeline leképezés
- Mérések, kalibrációk, célgörbék (.csv, .txt, .frd, .cal)
- Sávcsökkentő (Band reducer): sűrű mérésekből optimális parametrikus sávok
- Export: Equalizer APO (.txt) és IR (.wav)
"""
import os
import re
import math
import wave
import struct

APO_TYPES = {
    "PK": 1, "PEAK": 1, "PEAKING": 1,
    "HP": 2, "HIGHPASS": 2, "HPQ": 2,
    "HS": 3, "HSC": 3, "HIGHSHELF": 3,
    "LP": 4, "LOWPASS": 4, "LPQ": 4,
    "LS": 5, "LSC": 5, "LOWSHELF": 5,
    "NO": 6, "NOTCH": 6,
    "AP": 8, "ALLPASS": 8,
    "BP": 9, "BANDPASS": 9
}

# A motor sávmódjai (ee_dsp_lsp.cpp, EFM_*): 2 = BWC_BT (Butterworth-kaszkád), 6 = APO_DR (egyetlen biquad)
MODE_BWC_BT = 2
MODE_APO_DR = 6


def pass_slope_spec(db_val):
    """Felül- és aluláteresztő meredeksége (dB/okt) → (mód, slope), vagy None, ha a motor nem tudja pontosan.

    APO_DR módban a slope hatástalan (12 dB/okt); BWC_BT módban slope 0..3 = 12, 24, 36, 48 dB/okt.
    """
    if db_val == 12:
        return (MODE_APO_DR, 0)
    if db_val in (24, 36, 48):
        return (MODE_BWC_BT, int(db_val // 12) - 1)
    return None

def shelf_spec(type_str, db_val, gain, explicit_q):
    """Polc meredekséggel → ("ok", q, slope) vagy ("skip", ok). Ugyanaz, mint az import_parser.js shelfSpec-je.

    LS/HS 12dB: másodfokú polc (Q 0,707); LS/HS 6dB: elsőfokú, a motor nem tudja → kimarad; más LS/HS érték
    kimarad; LSC/HSC x dB: a cookbook-féle S = x / 12 meredekségből pontos Q (1/Q² = (A + 1/A)(1/S − 1) + 2).
    """
    centered = type_str in ("LSC", "HSC")
    if not centered:
        if db_val == 12:
            return ("ok", explicit_q if explicit_q is not None else 0.7071, 1)
        if db_val == 6:
            return ("skip", "Elsőfokú (6 dB/okt) polc nem támogatott: a motor csak másodfokú (12 dB/okt) polcot tud")
        return ("skip", f"Nem támogatott polcmeredekség: {db_val:g} dB/okt (LS/HS-nél csak 6 vagy 12)")
    if explicit_q is not None:
        return ("ok", explicit_q, 0)
    if abs(gain) < 1e-9:
        return ("ok", 0.7071, 0)
    s = db_val / 12.0
    a = 10.0 ** (gain / 40.0)
    inv = (a + 1.0 / a) * (1.0 / s - 1.0) + 2.0 if s > 0 else -1.0
    if not inv > 0:
        return ("skip", f"Nem támogatott polcmeredekség: {db_val:g} dB/okt ennél az erősítésnél")
    return ("ok", 1.0 / math.sqrt(inv), 0)


def apo_band_lines(b):
    """Egy sáv APO-sorai ("Filter n:" nélkül) és hogy pontos-e – ugyanaz, mint az import_parser.js apoBandLines-a.

    BWC (BT) módú HP/LP q = 0-val: N = 2·(slope+1)-ed rendű Butterworth = N/2 HPQ/LPQ-sor,
    Q_k = 1 / (2·cos((2k+1)·π / 2N)).
    """
    names = {1: "PK", 2: "HP", 3: "HSC", 4: "LP", 5: "LSC", 6: "NO"}
    passf = b.type in (2, 4)
    mode = getattr(b, "mode", MODE_APO_DR)
    if passf and mode == MODE_BWC_BT and abs(b.q) < 1e-6:
        order = 2 * (max(0, min(3, int(b.slope))) + 1)
        tn = "HPQ" if b.type == 2 else "LPQ"
        lines = []
        for k in range(order // 2):
            qk = 1.0 / (2.0 * math.cos((2 * k + 1) * math.pi / (2 * order)))
            lines.append(f"ON {tn} Fc {b.freq:.1f} Hz Q {qk:.6f}")
        return lines, True
    tn = names.get(b.type, "PK")
    return [f"ON {tn} Fc {b.freq:.1f} Hz Gain {b.gain:.2f} dB Q {b.q:.3f}"], not (passf and mode != MODE_APO_DR)


BW_CASCADE_TOL = 6e-4
RUN_LINE_RE = re.compile(r"^Filter\s*\d*\s*:\s*ON\s+(HPQ|LPQ)\s+Fc\s", re.I)


def butterworth_cascade_slope(qs):
    """A Q-k (sorrendtől függetlenül) egy 2·n-ed rendű Butterworth n szakaszai-e (n = 2..4)? slope = n − 1, különben −1.
    Ugyanaz, mint az import_parser.js butterworthCascadeSlope-ja."""
    n = len(qs)
    if n < 2 or n > 4:
        return -1
    order = 2 * n
    want = sorted(1.0 / (2.0 * math.cos((2 * k + 1) * math.pi / (2 * order))) for k in range(n))
    got = sorted(float(q) for q in qs)
    for w, g in zip(want, got):
        if not abs(g - w) <= BW_CASCADE_TOL:
            return -1
    return n - 1


class EqBand:
    def __init__(self, type_id=1, freq=1000.0, gain=0.0, q=1.0, slope=0, mode=6, width=4.0):
        self.type = int(type_id)
        self.freq = float(freq)
        self.gain = float(gain)
        self.q = float(q)
        self.slope = int(slope)
        self.mode = int(mode)
        self.width = float(width)

    def to_dict(self):
        return {
            "type": self.type, "freq": round(self.freq, 2), "gain": round(self.gain, 2),
            "q": round(self.q, 3), "slope": self.slope, "mode": self.mode, "width": round(self.width, 3)
        }

    def eval_gain_db(self, f):
        """Biquad átvitel abszolút erősítése dB-ben analóg/bilineáris közelítéssel."""
        if self.type == 0:
            return 0.0
        f = max(1.0, float(f))
        f0 = max(1.0, self.freq)
        q = max(0.05, self.q)
        g = self.gain
        w = f / f0
        
        if self.type == 1: # Peaking
            # Egyszerű analóg prototípus dB formula
            # H(s) = (s^2 + s*(A/Q) + 1) / (s^2 + s/(A*Q) + 1) ahol A = 10^(g/40)
            A = 10.0 ** (g / 40.0)
            num_re = 1.0 - w * w
            num_im = w * (A / q)
            den_re = 1.0 - w * w
            den_im = w / (A * q)
            mag2 = (num_re * num_re + num_im * num_im) / max(1e-12, (den_re * den_re + den_im * den_im))
            return 10.0 * math.log10(max(1e-12, mag2))
        elif self.type in (2, 4): # Highpass / Lowpass
            # A motor szerint: APO_DR (6) módban egyetlen másodfokú szakasz Q-val (a slope hatástalan); BWC módban
            # (2, 3) q = 0 mellett 2 × (slope + 1)-ed rendű Butterworth. Más módot az import nem állít be.
            x = w if self.type == 2 else 1.0 / w
            if self.mode in (2, 3) and self.q < 1e-6:
                n2 = x ** (4 * (max(0, min(3, self.slope)) + 1))
                mag2 = n2 / (1.0 + n2)
            else:
                mag2 = (x ** 4) / (1.0 + (1.0 / (q * q) - 2.0) * (x ** 2) + (x ** 4))
            return 10.0 * math.log10(max(1e-12, mag2))
        elif self.type == 3: # Highshelf
            A = 10.0 ** (g / 40.0)
            # Highshelf analóg átvitel
            num = A * A * (w ** 2) + 1.0
            den = (w ** 2) + A * A
            # skálázva
            return g * (w ** 2) / (1.0 + w ** 2)
        elif self.type == 5: # Lowshelf
            return g / (1.0 + w ** 2)
        elif self.type == 6: # Notch
            num = abs(1.0 - w * w)
            den = math.hypot(1.0 - w * w, w / q)
            return 20.0 * math.log10(max(1e-4, num / max(1e-12, den)))
        return 0.0

class ParsedConfig:
    def __init__(self):
        self.preamp = 0.0
        self.has_preamp = False
        self.eq_split = False
        self.bands_l = []
        self.bands_r = []
        self.delay_l_ms = 0.0
        self.delay_r_ms = 0.0
        self.conv_l = ""
        self.conv_r = ""
        self.conv_4ch = False
        self.skipped = [] # list of (line, reason)
        self.errors = []
        self.points = [] # list of (freq, db, phase) for CSV/GraphicEQ

def resolve_safe_path(base_dir, rel_path):
    r"""Path traversal védelem: csak a base_dir alatt lévő fájlok engedélyezettek.

    A konfigurációk jellemzően Windowson készülnek, ezért a Windows-os írásmód (meghajtóbetű, hálózati út, "\"
    elválasztó) Linuxon és macOS-en is útvonal, nem egy fájlnév része.
    """
    # Abszolút, meghajtó-relatív ("C:x"), gyökér-relatív ("\x") és hálózati ("\\gép\megosztás") út
    if rel_path.startswith(("/", "\\")) or re.match(r"^[A-Za-z]:", rel_path):
        return None
    norm_base = os.path.abspath(base_dir)
    target = os.path.abspath(os.path.join(norm_base, *rel_path.split("\\")))
    # Ellenőrzés: target a base_dir alatt van-e
    common = os.path.commonpath([norm_base, target])
    if common != norm_base:
        return None
    return target

def reduce_bands(freq_response_points, max_bands=10, min_f=20.0, max_f=20000.0, max_boost=None, min_cut=None):
    """
    Sávcsökkentő (Band reducer):
    Sűrű frekvenciaválasz pontokból (freq, db) legfeljebb max_bands darab
    parametrikus peaking és shelf szűrőt illeszt.
    Visszatér: (bands, peak_error_db, rms_error_db)
    """
    if not freq_response_points:
        return [], 0.0, 0.0
    
    # Pontok szűrése az audió sávra
    pts = [(f, db) for f, db in freq_response_points if min_f <= f <= max_f]
    if not pts:
        pts = freq_response_points[:]
    pts.sort(key=lambda x: x[0])
    
    # Reziduális hiba kezdetben a cél
    residual = [p[1] for p in pts]
    freqs = [p[0] for p in pts]
    bands = []
    
    for _ in range(max_bands):
        # Keressük a legnagyobb abszolút hibát
        max_idx = 0
        max_val = 0.0
        for i, r in enumerate(residual):
            if abs(r) > abs(max_val):
                max_val = r
                max_idx = i
                
        if abs(max_val) < 0.25: # Elértük a kellő pontosságot
            break
            
        peak_f = freqs[max_idx]
        peak_gain = max_val
        
        # Becsüljük a Q értéket a félérték-szélességből
        half_val = peak_gain * 0.5
        left_f = min_f
        right_f = max_f
        
        # Keressük balra
        for i in range(max_idx - 1, -1, -1):
            if (peak_gain > 0 and residual[i] <= half_val) or (peak_gain < 0 and residual[i] >= half_val):
                left_f = freqs[i]
                break
        # Keressük jobbra
        for i in range(max_idx + 1, len(freqs)):
            if (peak_gain > 0 and residual[i] <= half_val) or (peak_gain < 0 and residual[i] >= half_val):
                right_f = freqs[i]
                break
                
        bw_oct = math.log2(max(1.05, right_f / max(1.0, left_f)))
        if bw_oct < 0.1:
            bw_oct = 0.1
        elif bw_oct > 4.0:
            bw_oct = 4.0
        q = math.sqrt(2.0 ** bw_oct) / max(0.01, (2.0 ** bw_oct - 1.0))
        q = max(0.5, min(10.0, q))
        
        # Finomhangolás kis lépésekben a lokális RMS csökkentésére
        best_g = peak_gain
        best_q = q
        best_rms = float("inf")
        
        max_allowed_g = max(p[1] for p in pts)
        min_allowed_g = min(p[1] for p in pts)
        candidates = [peak_gain * 0.85, peak_gain * 0.95, peak_gain]
        if peak_gain > 0:
            candidates.append(min(peak_gain * 1.05, max_allowed_g))
        else:
            candidates.append(max(peak_gain * 1.05, min_allowed_g))
        for g_try in candidates:
            for q_try in [q * 0.7, q, q * 1.4]:
                band_candidate = EqBand(type_id=1, freq=peak_f, gain=g_try, q=q_try)
                err_sq = 0.0
                for i, f in enumerate(freqs):
                    diff = residual[i] - band_candidate.eval_gain_db(f)
                    err_sq += diff * diff
                if err_sq < best_rms:
                    best_rms = err_sq
                    best_g = g_try
                    best_q = q_try
                    
        if max_boost is not None:
            best_g = min(best_g, max_boost)
        if min_cut is not None:
            best_g = max(best_g, min_cut)
        new_band = EqBand(type_id=1, freq=peak_f, gain=best_g, q=best_q)
        bands.append(new_band)
        
        # Reziduum frissítése
        for i, f in enumerate(freqs):
            residual[i] -= new_band.eval_gain_db(f)
            
    # Hiba kiszámítása
    errs = [abs(r) for r in residual]
    peak_err = max(errs) if errs else 0.0
    rms_err = math.sqrt(sum(r * r for r in residual) / max(1, len(residual)))
    return bands, peak_err, rms_err

def parse_apo_file(file_path, base_dir=None, visited_files=None):
    """
    Equalizer APO konfiguráció rekurzív parszolása Include, Channel, Delay, GraphicEQ kezeléssel.
    """
    if base_dir is None:
        base_dir = os.path.dirname(os.path.abspath(file_path))
    if visited_files is None:
        visited_files = set()
        
    cfg = ParsedConfig()
    norm_path = os.path.abspath(file_path)
    if norm_path in visited_files:
        cfg.skipped.append((f"Include: {os.path.basename(file_path)}", f"Körkörös Include hivatkozás: {os.path.basename(file_path)}"))
        return cfg
    visited_files.add(norm_path)
    
    if not os.path.exists(file_path):
        cfg.errors.append(f"A fájl nem található: {os.path.basename(file_path)}")
        cfg.skipped.append((f"Fájl nem található", f"A fájl nem található: {os.path.basename(file_path)}"))
        return cfg
        
    with open(file_path, "r", encoding="utf-8", errors="replace") as f:
        lines = f.readlines()
        
    current_channel = "all" # "all", "L", "R"

    def add_band(band, ch):
        if ch == "L":
            cfg.bands_l.append(band)
            cfg.eq_split = True
        elif ch == "R":
            cfg.bands_r.append(band)
            cfg.eq_split = True
        else:
            cfg.bands_l.append(band)
            if cfg.eq_split:
                cfg.bands_r.append(band)

    # HPQ/LPQ-sorozat egyesítése, mint az import_parser.js-ben: a közvetlenül egymás után jövő, azonos típusú,
    # csatornájú és frekvenciájú HPQ/LPQ-sorokból egy BWC-sáv lesz, ha a Q-k pontosan egy Butterworth-szűrő szakaszai.
    run = None

    def flush_run():
        nonlocal run
        if run is None:
            return
        sl = butterworth_cascade_slope([b.q for b in run["bands"]])
        if sl >= 0:
            add_band(EqBand(type_id=run["type"], freq=run["freq"], gain=0.0, q=0.0, slope=sl, mode=MODE_BWC_BT), run["ch"])
        else:
            for b in run["bands"]:
                add_band(b, run["ch"])
        run = None

    for raw_line in lines:
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        if not RUN_LINE_RE.match(line):
            flush_run()

        # Preamp: -6.2 dB
        m = re.match(r"^Preamp:\s*([+-]?\d+(?:\.\d+)?)\s*dB", line, re.I)
        if m:
            cfg.preamp = float(m.group(1))
            cfg.has_preamp = True
            continue
            
        # Channel: L | R | L R | all
        m = re.match(r"^Channel:\s*(.*)$", line, re.I)
        if m:
            ch_str = m.group(1).strip().upper()
            toks = ch_str.split()
            if "ALL" in toks or ("L" in toks and "R" in toks) or ("1" in toks and "2" in toks):
                current_channel = "all"
            elif "L" in toks or "1" in toks:
                current_channel = "L"
            elif "R" in toks or "2" in toks:
                current_channel = "R"
            else:
                current_channel = "all"
            continue
            
        # Delay: 0.35 ms | 17 samples
        m = re.match(r"^Delay:\s*([+-]?\d+(?:\.\d+)?)\s*(ms|samples?)", line, re.I)
        if m:
            val = float(m.group(1))
            unit = m.group(2).lower()
            delay_ms = val if "ms" in unit else (val / 48000.0 * 1000.0)
            if current_channel == "L":
                cfg.delay_l_ms = delay_ms
                cfg.eq_split = True
            elif current_channel == "R":
                cfg.delay_r_ms = delay_ms
                cfg.eq_split = True
            else:
                cfg.delay_l_ms = delay_ms
                cfg.delay_r_ms = delay_ms
            continue
            
        # Convolution: ir.wav
        m = re.match(r"^Convolution:\s*[\"']?([^\"'\r\n]+)[\"']?", line, re.I)
        if m:
            ir_rel = m.group(1).strip()
            ir_abs = resolve_safe_path(base_dir, ir_rel)
            if not ir_abs or not os.path.exists(ir_abs):
                cfg.skipped.append((line, f"A fájl nem található: {ir_rel}"))
            else:
                if current_channel == "L":
                    cfg.conv_l = ir_abs
                    cfg.eq_split = True
                elif current_channel == "R":
                    cfg.conv_r = ir_abs
                    cfg.eq_split = True
                else:
                    cfg.conv_l = ir_abs
                    cfg.conv_r = ir_abs
            continue
            
        # Include: fajl.txt
        m = re.match(r"^Include:\s*[\"']?([^\"'\r\n]+)[\"']?", line, re.I)
        if m:
            inc_rel = m.group(1).strip()
            inc_safe = resolve_safe_path(base_dir, inc_rel)
            if not inc_safe:
                cfg.skipped.append((line, f"Tiltott Include elérési út (kilép a könyvtárból): {inc_rel}"))
                continue
            # Rekurzív olvasás
            sub_cfg = parse_apo_file(inc_safe, base_dir, visited_files)
            cfg.skipped.extend(sub_cfg.skipped)
            cfg.errors.extend(sub_cfg.errors)
            if sub_cfg.has_preamp and not cfg.has_preamp:
                cfg.preamp = sub_cfg.preamp
                cfg.has_preamp = True
            if sub_cfg.eq_split:
                cfg.eq_split = True
            cfg.bands_l.extend(sub_cfg.bands_l)
            cfg.bands_r.extend(sub_cfg.bands_r)
            continue
            
        # Copy: L=R R=L vagy Copy: L=0.5*L+0.5*R
        m = re.match(r"^Copy:\s*(.*)$", line, re.I)
        if m:
            copy_expr = m.group(1).replace(" ", "").upper()
            if copy_expr == "L=RR=L" or copy_expr == "R=LL=R":
                # NINCS MEGVALÓSÍTVA: csatornacsere az importban; a sor megnevezve kimarad (mint az import_parser.js-ben).
                cfg.skipped.append((line, "A csatornacsere nem került át (a bal és a jobb nincs felcserélve)"))
            else:
                cfg.skipped.append((line, f"Csatornakeverés nem támogatott (csak felcserélés): {line}"))
            continue
            
        # GraphicEQ: 20 -0.0; 25 -0.2; ...
        m = re.match(r"^GraphicEQ:\s*(.*)$", line, re.I)
        if m:
            pairs = m.group(1).split(";")
            pts = []
            for p in pairs:
                p = p.strip()
                if not p:
                    continue
                parts = p.split()
                if len(parts) >= 2:
                    try:
                        pts.append((float(parts[0]), float(parts[1])))
                    except ValueError:
                        pass
            cfg.points = pts
            reduced_bands, _, _ = reduce_bands(pts, max_bands=10)
            if current_channel == "L":
                cfg.bands_l.extend(reduced_bands)
                cfg.eq_split = True
            elif current_channel == "R":
                cfg.bands_r.extend(reduced_bands)
                cfg.eq_split = True
            else:
                cfg.bands_l.extend(reduced_bands)
                if cfg.eq_split:
                    cfg.bands_r.extend(reduced_bands)
            continue
            
        # Nem támogatott vagy egyéb direktívák
        m = re.match(r"^(Device|Stage|Eval|If|ElseIf|Else|EndIf)\s*:", line, re.I)
        if m:
            cfg.skipped.append((line, f"Direktíva figyelmen kívül hagyva: {m.group(1)}"))
            continue
            
        # Filter sorok
        # Példák:
        # Filter 1: ON PK Fc 65 Hz Gain 5.8 dB Q 1.41
        # Filter 5: OFF PK Fc 3000 Hz Gain 4.0 dB Q 2.00
        # Filter 2: ON LS 6dB Fc 120 Hz Gain 2.0 dB
        # Filter 1: ON HP Fc 25 Hz
        # Filter 2: ON LPQ Fc 18000 Hz Q 0.71
        # Filter 3: ON LS 12dB Fc 80 Hz Gain 3.0 dB
        # Filter 5: ON HP 24 dB Fc 30 Hz
        m = re.match(r"^Filter\s*\d*\s*:\s*(ON|OFF)\s+([A-Za-z]+)(?:\s+(\d+(?:\.\d+)?)\s*dB)?\s+Fc\s+(\d+(?:\.\d+)?)\s*Hz(?:\s+Gain\s+([+-]?\d+(?:\.\d+)?)\s*dB)?(?:\s+(?:Q\s+(\d+(?:\.\d+)?)|BW\s+Oct\s+(\d+(?:\.\d+)?)))?", line, re.I)
        if m:
            is_on = m.group(1).upper() == "ON"
            if not is_on:
                cfg.skipped.append((line, "Kikapcsolt (OFF) szűrő figyelmen kívül hagyva"))
                continue
            ft = m.group(2).upper()
            slope_str = m.group(3)
            freq = float(m.group(4))
            gain = float(m.group(5)) if m.group(5) is not None else 0.0
            q_val = float(m.group(6)) if m.group(6) is not None else None
            bw_val = float(m.group(7)) if m.group(7) is not None else None
            
            # Szűrőtípus azonosítása
            type_id = APO_TYPES.get(ft)
            if type_id is None:
                cfg.skipped.append((line, f"Ismeretlen szűrőtípus: {ft}"))
                continue
                
            # Q számítás ha BW van
            if q_val is None and bw_val is not None:
                b = 2.0 ** bw_val
                q_val = math.sqrt(b) / (b - 1.0)
            if q_val is None:
                q_val = 0.7071 # Butterworth alapértelmezés
                
            # Meredekség (pl. "HP 24 dB"); ugyanaz a szabály, mint az import_parser.js-ben (passSlopeSpec)
            slope = 0
            mode = MODE_APO_DR
            if slope_str:
                sl_db = float(slope_str)
                if type_id in (2, 4):
                    spec = pass_slope_spec(sl_db)
                    if spec is None:
                        cfg.skipped.append((line, f"Nem támogatott meredekség: {sl_db:g} dB/okt "
                                                  "(felül- és aluláteresztőnél csak 12, 24, 36 vagy 48)"))
                        continue
                    mode, slope = spec
                    if mode == MODE_BWC_BT:
                        # Butterworth: a motor BWC-szűrőjében a q a jóság-eltérés, 0 = pontos Butterworth
                        has_q = m.group(6) is not None or m.group(7) is not None
                        if has_q and abs(q_val - 0.7071) > 0.01:
                            cfg.skipped.append((line, f"A {sl_db:g} dB/okt-os szűrő egyedi Q-val nem támogatott "
                                                      "(csak Butterworth, Q 0,707)"))
                            continue
                        q_val = 0.0
                elif type_id in (3, 5):
                    # Polcszűrők: ugyanaz a szabály, mint az import_parser.js shelfSpec-jében
                    has_q = m.group(6) is not None or m.group(7) is not None
                    spec = shelf_spec(ft, sl_db, gain, q_val if has_q else None)
                    if spec[0] == "skip":
                        cfg.skipped.append((line, spec[1]))
                        continue
                    _, q_val, slope = spec

            band = EqBand(type_id=type_id, freq=freq, gain=gain, q=q_val, slope=slope, mode=mode)
            if ft in ("HPQ", "LPQ") and not slope_str and m.group(6) is not None:
                # HPQ/LPQ-sorozat: gyűjtés, a lezáráskor egyesíthető (import_parser.js, parseApoText)
                if run is not None and (run["type"] != type_id or run["freq"] != freq or run["ch"] != current_channel):
                    flush_run()
                if run is None:
                    run = {"type": type_id, "freq": freq, "ch": current_channel, "bands": []}
                run["bands"].append(band)
                continue
            flush_run()
            add_band(band, current_channel)
            continue

        # Ismeretlen sor
        cfg.skipped.append((line, "Értelmezhetetlen sor figyelmen kívül hagyva"))
    flush_run()

    # Ha volt szétválasztott csatorna és mindkettőnek van sávja:
    if cfg.bands_r and not cfg.bands_l:
        cfg.eq_split = True
    elif cfg.bands_l and not cfg.bands_r and cfg.eq_split:
        pass
    return cfg

def parse_csv_points(file_path):
    """
    Mérések, kalibrációk, célgörbék olvasása (.csv, .txt, .frd, .cal).
    Kihagyja az idézőjeles és komment sorokat (* vagy #).
    """
    pts = []
    with open(file_path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            l = line.strip()
            if not l or l.startswith("#") or l.startswith("*") or l.startswith('"'):
                continue
            # Vessző, pontosvessző vagy tabulátor/szóköz tagolás
            clean = re.sub(r"[,;\t]+", " ", l)
            parts = clean.split()
            if len(parts) >= 2:
                try:
                    freq = float(parts[0])
                    db = float(parts[1])
                    ph = float(parts[2]) if len(parts) >= 3 else 0.0
                    pts.append((freq, db, ph))
                except ValueError:
                    continue
    return pts

def parse_camilladsp_yaml(file_path):
    """
    CamillaDSP konfigurációs fájl (.yml / .yaml) kézi parszolása külső függőség nélkül.
    Kinyeri a szűrőket, delayt, gaineket és a pipeline csatorna-leképezést.
    """
    cfg = ParsedConfig()
    with open(file_path, "r", encoding="utf-8", errors="replace") as f:
        content = f.read()
        
    # Szűrő definíciók kinyerése
    # Egyszerű állapotgép a YAML struktúra beolvasásához
    filters = {}
    lines = content.splitlines()
    in_filters = False
    in_pipeline = False
    cur_filter_name = None
    cur_filter_data = {}
    pipeline_steps = []
    cur_step = {}
    
    for line in lines:
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
            
        indent = len(line) - len(line.lstrip())
        
        if line.startswith("filters:"):
            in_filters = True
            in_pipeline = False
            continue
        elif line.startswith("pipeline:"):
            in_filters = False
            in_pipeline = True
            if cur_filter_name:
                filters[cur_filter_name] = cur_filter_data
                cur_filter_name = None
            continue
        elif not line.startswith(" ") and not line.startswith("\t"):
            in_filters = False
            in_pipeline = False
            if cur_filter_name:
                filters[cur_filter_name] = cur_filter_data
                cur_filter_name = None
            continue
            
        if in_filters:
            if indent == 2 and line.strip().endswith(":"):
                if cur_filter_name:
                    filters[cur_filter_name] = cur_filter_data
                cur_filter_name = line.strip()[:-1]
                cur_filter_data = {}
            elif indent >= 4 and cur_filter_name:
                # parameters: {type: Peaking, freq: 44, gain: -7.0, q: 5.0} vagy típus sorok
                if ":" in stripped:
                    k, v = stripped.split(":", 1)
                    k = k.strip()
                    v = v.strip()
                    if k == "parameters" and v.startswith("{") and v.endswith("}"):
                        inner = v[1:-1]
                        for item in inner.split(","):
                            if ":" in item:
                                ik, iv = item.split(":", 1)
                                iks = ik.strip()
                                ivs = iv.strip()
                                if iks == "type":
                                    cur_filter_data["sub_type"] = ivs
                                else:
                                    cur_filter_data[iks] = ivs
                    else:
                        cur_filter_data[k] = v
                        
        if in_pipeline:
            # - type: Filter
            #   channels: [0]
            #   names: [vol, hp, bass_l, delay_l, shelf]
            if stripped.startswith("- "):
                if cur_step:
                    pipeline_steps.append(cur_step)
                cur_step = {}
                stripped = stripped[2:]
            if ":" in stripped:
                pk, pv = stripped.split(":", 1)
                pk = pk.strip()
                pv = pv.strip()
                if pv.startswith("[") and pv.endswith("]"):
                    items = [x.strip() for x in pv[1:-1].split(",") if x.strip()]
                    cur_step[pk] = items
                else:
                    cur_step[pk] = pv
                    
    if cur_filter_name:
        filters[cur_filter_name] = cur_filter_data
    if cur_step:
        pipeline_steps.append(cur_step)
        
    # Pipeline feldolgozása csatornánként (0 = Bal, 1 = Jobb)
    # Csak azok a szűrők kerülnek be, amelyek a pipeline-ban szerepelnek!
    chan_filters = {0: [], 1: []}
    used_filter_names = set()
    
    for step in pipeline_steps:
        if step.get("type") == "Filter":
            channels = [int(c) for c in step.get("channels", [])]
            names = step.get("names", [])
            for ch in channels:
                if ch in chan_filters:
                    for n in names:
                        chan_filters[ch].append(n)
                        used_filter_names.add(n)
                        
    # Nem használt vagy ismeretlen szűrők jelzése
    for fname, fdata in filters.items():
        ftype = fdata.get("type")
        if fname not in used_filter_names:
            if ftype in ("DiffEq",):
                cfg.skipped.append((f"filter: {fname}", f"Nem támogatott szűrőtípus: {ftype}"))
            continue
            
    # Szűrők leképezése
    for ch_idx, flt_list in chan_filters.items():
        is_r = (ch_idx == 1)
        for fname in flt_list:
            if fname not in filters:
                continue
            fdata = filters[fname]
            ftype = fdata.get("type")
            
            if ftype == "Gain":
                gain_val = float(fdata.get("gain", 0.0))
                cfg.preamp = gain_val
                cfg.has_preamp = True
            elif ftype == "Delay":
                d_val = float(fdata.get("delay", 0.0))
                d_unit = fdata.get("unit", "ms").lower()
                d_ms = d_val if d_unit == "ms" else (d_val / 48000.0 * 1000.0)
                if is_r:
                    cfg.delay_r_ms = d_ms
                    cfg.eq_split = True
                else:
                    cfg.delay_l_ms = d_ms
            elif ftype == "Biquad":
                sub_type = fdata.get("sub_type", fdata.get("type", ""))
                freq = float(fdata.get("freq", 1000.0))
                gain = float(fdata.get("gain", 0.0))
                q = float(fdata.get("q", 0.7071))
                
                type_id = 1
                if sub_type in ("Peaking", "Peak"): type_id = 1
                elif sub_type in ("Highpass", "HP"): type_id = 2
                elif sub_type in ("Highshelf", "HS"): type_id = 3
                elif sub_type in ("Lowpass", "LP"): type_id = 4
                elif sub_type in ("Lowshelf", "LS"): type_id = 5
                
                band = EqBand(type_id=type_id, freq=freq, gain=gain, q=q)
                if is_r:
                    cfg.bands_r.append(band)
                else:
                    cfg.bands_l.append(band)
            elif ftype == "Conv":
                # Konvolúció
                filename = fdata.get("filename", "")
                if is_r:
                    cfg.conv_r = filename
                    cfg.eq_split = True
                else:
                    cfg.conv_l = filename
            else:
                cfg.skipped.append((f"filter: {fname}", f"Nem támogatott szűrőtípus: {ftype}"))
                
    if cfg.bands_r or cfg.delay_r_ms > 0:
        cfg.eq_split = True
        
    return cfg

def export_apo_config(cfg):
    """
    Konfiguráció exportálása Equalizer APO .txt formátumba.
    Csatornánkénti elválasztással ha splitelt, delay és preamp értékekkel.
    """
    lines = ["# Aqulify Equalizer APO Export"]
    if cfg.has_preamp or cfg.preamp != 0.0:
        lines.append(f"Preamp: {cfg.preamp:.1f} dB")
        
    if cfg.eq_split:
        # Bal csatorna
        lines.append("Channel: L")
        if cfg.delay_l_ms > 0.0:
            lines.append(f"Delay: {cfg.delay_l_ms:.2f} ms")
        if cfg.conv_l:
            lines.append(f"Convolution: {os.path.basename(cfg.conv_l)}")
        n = 1
        for b in cfg.bands_l:
            for ln in apo_band_lines(b)[0]:
                lines.append(f"Filter {n}: {ln}")
                n += 1
            
        # Jobb csatorna
        lines.append("Channel: R")
        if cfg.delay_r_ms > 0.0:
            lines.append(f"Delay: {cfg.delay_r_ms:.2f} ms")
        if cfg.conv_r:
            lines.append(f"Convolution: {os.path.basename(cfg.conv_r)}")
        n = 1
        for b in cfg.bands_r:
            for ln in apo_band_lines(b)[0]:
                lines.append(f"Filter {n}: {ln}")
                n += 1
    else:
        if cfg.delay_l_ms > 0.0:
            lines.append(f"Delay: {cfg.delay_l_ms:.2f} ms")
        if cfg.conv_l:
            lines.append(f"Convolution: {os.path.basename(cfg.conv_l)}")
        n = 1
        for b in cfg.bands_l:
            for ln in apo_band_lines(b)[0]:
                lines.append(f"Filter {n}: {ln}")
                n += 1
            
    return "\n".join(lines) + "\n"

def export_ir_wav(file_path, channels_data, sample_rate=48000):
    """
    WAV fájl exportálása 32-bites IEEE lebegőpontos formátumban.
    channels_data: lista tömbökből [ch0, ch1, ...] (2 csatorna sztereó, vagy 4 csatorna true stereo)
    """
    num_channels = len(channels_data)
    num_frames = len(channels_data[0])
    
    with open(file_path, "wb") as f:
        # RIFF header
        byte_rate = sample_rate * num_channels * 4
        block_align = num_channels * 4
        data_size = num_frames * block_align
        
        f.write(b"RIFF")
        f.write(struct.pack("<I", 36 + data_size))
        f.write(b"WAVE")
        
        # fmt chunk
        f.write(b"fmt ")
        f.write(struct.pack("<I", 16)) # Subchunk1Size
        f.write(struct.pack("<H", 3))  # AudioFormat = 3 (IEEE Float)
        f.write(struct.pack("<H", num_channels))
        f.write(struct.pack("<I", sample_rate))
        f.write(struct.pack("<I", byte_rate))
        f.write(struct.pack("<H", block_align))
        f.write(struct.pack("<H", 32)) # BitsPerSample
        
        # data chunk
        f.write(b"data")
        f.write(struct.pack("<I", data_size))
        for i in range(num_frames):
            for ch in range(num_channels):
                val = float(channels_data[ch][i])
                f.write(struct.pack("<f", val))
