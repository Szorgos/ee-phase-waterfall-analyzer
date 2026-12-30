#!/usr/bin/env python3
"""
A third_party/THIRD-PARTY-LICENSES.txt összeállítása: ez a fájl megy ki minden telepítővel.

    python3 tools/licenses_build.py          # újraírja
    python3 tools/licenses_build.py --check  # hibát ad, ha elavult, vagy egy licencfájl kimaradt a listából

A szövegek a tárolóban lévő licencfájlokból jönnek; az egyforma szöveg egyszer szerepel. Az npm-csomagok listáját a
felület fordítása tartja naprakészen (gui5/licenseBundle.ts).
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "third_party" / "THIRD-PARTY-LICENSES.txt"

LSP = ["lsp-common-lib", "lsp-dsp-lib", "lsp-dsp-units", "lsp-lltl-lib", "lsp-plugins-loud-comp", "lsp-runtime-lib"]

# (név, licenc, megjegyzés, fájlok)
COMPONENTS = [
    ("Aqulify", "GPL-3.0", "Copyright (C) 2026 Szorgos, https://github.com/Szorgos", ["LICENSE"]),
    ("LSP Plugins könyvtárak és átvett kód", "LGPL-3.0-or-later", "Copyright (C) Linux Studio Plugins Project, Vladimir Sadovnikov",
     [f"third_party/lsp/{n}/{f}" for n in LSP for f in ("COPYING", "COPYING.LESSER")]),
    ("Calf Studio Gear (átvett kód)", "LGPL-2.1-or-later", "", ["third_party/calf/COPYING"]),
    ("libbs2b", "MIT", "", ["third_party/libbs2b/COPYING"]),
    ("libebur128", "MIT", "", ["third_party/libebur128/COPYING"]),
    ("SpeexDSP", "BSD-3-Clause", "", ["third_party/speexdsp/COPYING"]),
    ("zita-convolver", "GPL-3.0-or-later", "Copyright (C) Fons Adriaensen", ["third_party/zita-convolver/COPYING"]),
    ("RNNoise", "BSD-3-Clause", "", ["third_party/rnnoise/COPYING"]),
    ("libsoxr", "LGPL-2.1-or-later", "", ["third_party/soxr/LICENCE", "third_party/soxr/COPYING.LGPL"]),
    ("FAAD2", "GPL-2.0-or-later", "Copyright (C) 2003-2005 M. Bakker, Nero AG, http://www.nero.com", ["third_party/faad2/COPYING"]),
    ("DST-dekóder (FFmpeg-ből)", "LGPL-2.1-or-later", "Copyright (c) 2014 Peter Ross", ["third_party/dst/COPYING.LGPL"]),
    ("FFTW (a Windows programokba beépítve)", "GPL-2.0-or-later", "", ["third_party/fftw-COPYRIGHT"]),
    ("Steinberg ASIO SDK (Windows)", "GPL-3.0", "", ["third_party/asiosdk/LICENSE.txt", "third_party/asiosdk/common/LICENSE.txt"]),
    ("dr_wav, dr_mp3", "public domain / MIT-0", "", ["third_party/decoders/dr_libs-LICENSE"]),
    ("stb_vorbis", "MIT / public domain", "", ["third_party/decoders/stb-LICENSE"]),
    ("libFLAC (a dekóder)", "BSD-3-Clause", "", ["third_party/decoders/flac/COPYING.Xiph"]),
    ("Apple ALAC", "Apache-2.0", "", ["third_party/decoders/alac/alac-LICENSE"]),
    ("libopus, libogg, opusfile", "BSD-3-Clause", "", ["third_party/decoders/opus/opus-LICENSE", "third_party/decoders/opus/opus/COPYING"]),
    ("WavPack", "BSD-3-Clause", "", ["third_party/decoders/wavpack/wavpack-LICENSE"]),
    ("Monkey's Audio (a dekóder magja)", "BSD-3-Clause", "", ["third_party/decoders/mac/License.txt"]),
    ("libxaac (AAC-ELD és xHE-AAC, csak a dekóder)", "Apache-2.0", "", ["third_party/decoders/xaac/NOTICE", "third_party/decoders/xaac/LICENSE"]),
    ("qrcode-generator", "MIT", "", ["third_party/qrcode-generator/LICENSE"]),
    ("three.js", "MIT", "", ["windows/third_party/three/LICENSE"]),
    ("webview/webview (Windows, Linux)", "MIT", "", ["windows/third_party/webview/LICENSE"]),
    ("Microsoft WebView2 SDK (Windows)", "BSD-3-Clause", "", ["windows/third_party/webview2/LICENSE"]),
    ("AMD FidelityFX Super Resolution 1 (saját átírás)", "MIT", "", ["third_party/fsr1-LICENSE"]),
    ("AutoEq (profillista)", "MIT", "https://github.com/jaakkopasanen/AutoEq", ["third_party/autoeq-LICENSE"]),
    ("pyroomacoustics (a Szobarajz anyagtáblájának egy része)", "MIT", "https://github.com/LCAV/pyroomacoustics", ["third_party/pyroomacoustics/LICENSE"]),
    ("Inter betűtípus", "OFL-1.1", "", ["third_party/fonts/Inter-OFL.txt"]),
    ("IBM Plex Mono betűtípus", "OFL-1.1", "", ["third_party/fonts/IBMPlexMono-OFL.txt"]),
    ("Barlow Condensed betűtípus", "OFL-1.1", "", ["third_party/fonts/BarlowCondensed-OFL.txt"]),
    ("A felületbe csomagolt npm-csomagok", "MIT, ISC", "", ["third_party/gui5-npm-LICENSES.txt"]),
]

# Ezek mellett nincs a kész programba kerülő kód, amit a fenti bejegyzések ne fednének
NOT_SHIPPED = {"data/claim_audio/LICENSE.txt", "third_party/calf/COPYING.ASSETS", "third_party/calf/COPYING.GPL"}


def read(path):
    raw = (ROOT / path).read_bytes()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = raw.decode("latin-1")
    return "\n".join(line.rstrip() for line in text.replace("\r\n", "\n").split("\n")).strip("\n")


def build():
    rule = "=" * 100
    out = ["Az Aqulify-ban használt külső összetevők és licenceik.",
           "Third-party components used by Aqulify and their licenses.",
           "Generált fájl / generated file: python3 tools/licenses_build.py", ""]
    out += [f"  {name} – {lic}" for name, lic, _, _ in COMPONENTS]
    seen = {}
    for name, lic, note, files in COMPONENTS:
        out += ["", rule, f"{name} – {lic}"] + ([note] if note else []) + [rule]
        written = set()
        for path in files:
            text = read(path)
            if text in written:
                continue
            written.add(text)
            if text in seen and len(text) > 2000:
                out += ["", f"[{path}: ugyanaz a szöveg, mint fentebb itt / same text as above under: {seen[text]}]"]
                continue
            seen.setdefault(text, name)
            out += ["", f"--- {path}", "", text]
    return "\n".join(out) + "\n"


def unlisted():
    listed = {f for c in COMPONENTS for f in c[3]} | NOT_SHIPPED
    found = set()
    for base in ("third_party", "windows/third_party"):
        for p in (ROOT / base).rglob("*"):
            if p.is_file() and p.name.upper().startswith(("LICENSE", "LICENCE", "COPYING")) or p.is_file() and p.name.upper().endswith("-LICENSE"):
                found.add(p.relative_to(ROOT).as_posix())
    return sorted(found - listed)


def main():
    missing = unlisted()
    if missing:
        print("HIBA: licencfájl, amely nincs a listában:", ", ".join(missing))
        return 1
    text = build()
    if "--check" in sys.argv:
        current = OUTPUT.read_text(encoding="utf-8").replace("\r\n", "\n") if OUTPUT.exists() else ""
        if current != text:
            print("HIBA: third_party/THIRD-PARTY-LICENSES.txt elavult. Futtasd: python3 tools/licenses_build.py")
            return 1
        print("rendben: third_party/THIRD-PARTY-LICENSES.txt")
        return 0
    OUTPUT.write_bytes(text.encode("utf-8"))
    print(f"írva: third_party/THIRD-PARTY-LICENSES.txt ({len(text)} karakter, {len(COMPONENTS)} összetevő)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
