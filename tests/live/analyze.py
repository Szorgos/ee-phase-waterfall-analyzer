"""Hangfájl szintje adott frekvenciákon (dBFS, a fájl közepének 1 s-ján)."""
import sys, wave, struct, math
def levels(path, freqs):
    w = wave.open(path); sr = w.getframerate(); ch = w.getnchannels(); sw = w.getsampwidth()
    raw = w.readframes(w.getnframes()); w.close()
    if sw == 4: vals = struct.unpack("<%di" % (len(raw)//4), raw); scale = 2**31
    else: vals = struct.unpack("<%dh" % (len(raw)//2), raw); scale = 2**15
    left = [vals[i] / scale for i in range(0, len(vals), ch)]
    n = len(left); a = max(0, n//2 - sr//2); seg = left[a:a+sr]
    out = {}
    for f in freqs:
        re = im = 0.0
        for i, x in enumerate(seg):
            wv = 0.5 - 0.5*math.cos(2*math.pi*i/(len(seg)-1))
            re += wv*x*math.cos(2*math.pi*f*i/sr); im -= wv*x*math.sin(2*math.pi*f*i/sr)
        amp = 2*math.hypot(re, im)/(len(seg)*0.5)
        out[f] = 20*math.log10(max(amp, 1e-9))
    return out, len(left)/sr
def envelope(path):
    """A felvétel időbeli lefolyása egy sorban, hibakereséshez (a levels() csak a középső másodpercet méri): a hang
    kezdete és vége, a csúcsszint, a hangon belüli leghalkabb 10 ms (kihagyás vagy szintlépcső), a csúcs 0,7-szerese
    alatti 10 ms-os blokkok száma, a leghosszabb csendes futás, és a másodpercenkénti csúcsszint (bal csatorna)."""
    w = wave.open(path); sr = w.getframerate(); ch = w.getnchannels(); sw = w.getsampwidth()
    raw = w.readframes(w.getnframes()); w.close()
    if sw == 4: vals = struct.unpack("<%di" % (len(raw)//4), raw); scale = 2**31
    else: vals = struct.unpack("<%dh" % (len(raw)//2), raw); scale = 2**15
    left = [abs(v) for v in vals[0::ch]]
    db = lambda v: 20*math.log10(max(v, 1) / scale)
    blk = max(1, sr // 100)
    peaks = [max(left[i:i+blk]) for i in range(0, len(left) - blk + 1, blk)]
    top = max(peaks) if peaks else 0
    persec = " ".join("%.1f" % db(max(left[i:i+sr])) for i in range(0, len(left), sr))
    head = "hossz %.2f s, csúcs %.1f dBFS" % (len(left)/sr, db(top))
    if top < scale * 1e-3: return head + " (nincs jel); másodpercenként: " + persec
    on = [i for i, p in enumerate(peaks) if p > top * 0.05]
    i0, i1 = on[0], on[-1]
    inner = peaks[i0+3:i1-2] or [top]
    quiet = top * 0.001; run = best = 0
    for v in left[(i0+3)*blk:(i1-2)*blk]:
        run = run + 1 if v <= quiet else 0
        if run > best: best = run
    return (head + ", hang %.2f–%.2f s, leghalkabb 10 ms a hangon belül %.1f dB, 0,7× alatti blokk %d/%d, "
            "leghosszabb csend %.1f ms; másodpercenként: %s"
            % (i0*blk/sr, (i1+1)*blk/sr, 20*math.log10(max(min(inner), 1) / top), sum(1 for p in inner if p < top*0.7),
               len(inner), best*1000.0/sr, persec))
if __name__ == "__main__":
    lv, dur = levels(sys.argv[1], [float(x) for x in sys.argv[2:]])
    print(dur, " ".join(f"{k:g}:{v:.1f}" for k, v in lv.items()))
