# Aqulify • Real-Time Audio DSP, Analysis & Bit-Perfect Player

[![GitHub Release](https://img.shields.io/github/v/release/Szorgos/ee-phase-waterfall-analyzer?style=flat-square&color=blue)](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest)
[![Windows Download](https://img.shields.io/badge/Windows%2010%2F11-Installer%20(.exe)-0078D6?style=flat-square&logo=windows)](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe)
[![Linux PipeWire](https://img.shields.io/badge/Linux-PipeWire-FCC624?style=flat-square&logo=linux&logoColor=black)](#-linux--raspberry-pi)
[![macOS](https://img.shields.io/badge/macOS-DMG-111111?style=flat-square&logo=apple)](#-macos-12-apple-silicon--intel)
[![Support](https://img.shields.io/badge/Support-Revolut%20%40gergoqhg6-ff5c8a?style=flat-square&logo=revolut)](#-support)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPLv3-green.svg?style=flat-square)](LICENSE)

> **Website & English Guide:** [aqulify.pages.dev/en/](https://aqulify.pages.dev/en/) · **Latest Releases:** [GitHub Releases](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest) · **Magyar leírás:** [README.hu.md](README.hu.md)

**Aqulify** is a free, open-source (GPL-3.0), local desktop DSP suite and music player for **Windows 10/11**, **macOS 12+**, **Linux (PipeWire)**, and **Raspberry Pi 4/5**, with an optional **Android remote** app.

It combines system-wide real-time audio processing (parametric EQ with 8,850 AutoEq headphone profiles, convolution, `libbs2b` crossfeed, True Peak limiter, loudness, and Magic Touch restoration) with a live GPU-accelerated 3D acoustic waterfall, phase/group-delay visualization, and a bit-perfect built-in player supporting PCM up to 768 kHz and DSD up to DSD1024 (native DSD / DoP output on Linux and Windows; on macOS DSD is converted to PCM for now, see [Limitations](#limitations-known-issues--what-it-does-not-do-yet)).

Everything runs locally on your machine. No account, no subscription, no telemetry by default.

![Aqulify: live 3D waterfall and parametric EQ with an AutoEq headphone profile](docs/screenshots/aqulify-main.png)

---

## Core Features

### 1. Parametric EQ, Phase/Group Delay & AutoEq (8,850 Profiles)
- **LSP Parametric Equalizer:** up to 32 bands, 12 filter types, `RLC` / `BWC` / `LRX` / `APO` filter modes, `x1`–`x4` slopes, and `IIR`, `FIR`, `FFT`, and `SPM` processing modes (linear-phase in `FIR` / `FFT` / `SPM`), plus Decramp oversampling.
- **Live Phase & Group Delay ($-d\phi / d\omega$):** computed in the engine using the exact same filter math that processes the audio.
- **Built-in AutoEq Browser (8,850 entries):** one-click search and import from Jaakko Pasanen's [AutoEq](https://github.com/jaakkopasanen/AutoEq) repository (oratory1990, Crinacle, Rtings, etc.).
- **Manual Import:** file or pasted text in `Filter N: ON PK Fc ... Hz Gain ... dB Q ...` format (AutoEq ParametricEQ, Equalizer APO), including `Preamp:` lines.
- **Automatic Preamp:** adjusts to the peak of the summed EQ curve to avoid clipping (or uses the imported profile's preamp) without double-deduction; bypassed when EQ is off.

### 2. Convolver, Crossfeed, Limiter & DSP Chain
- **Convolver (`zita-convolver` + `SpeexDSP`):** loads WAV and IRS impulse responses with preview, stereo width, autogain, dry/wet, and true-stereo (4-channel matrix) support. IRs are stored per profile.
- **Crossfeed (`libbs2b`):** Bauer bs2b (700 Hz / 4.5 dB), Jan Meier (650 Hz / 9.5 dB), Near-field studio (600 Hz / 3.5 dB), or custom cutoff (300–2000 Hz) and feed level (1–15 dB).
- **True Peak Limiter (LSP):** 12 modes, oversampling (True Peak), lookahead/attack/release, ALR; defaults to `-1.0 dB` threshold, True Peak, 24-bit.
- **Bass Enhancer (Calf), Loudness (ISO 226:2003/2023, Fletcher–Munson, Robinson–Dadson), Stereo Tools, Subsonic Cut (10–60 Hz in 1 Hz steps, 24 dB/oct Butterworth) & Mono Bass:** each module can be toggled independently with click-free crossfades.
- **Harmonics:** adds quiet overtones in 3–5 bands, with seven ready-made moods, or uses a calculated model of two tube circuits (not the sound of a particular amplifier). When off, the signal is unchanged.
- **Compressor:** reduces the difference between quiet and loud parts, full range or in 3–4 bands; ready-made modes: *Evening film*, *Background music*, *Noisy place*.
- **Channels & Dither:** per-channel delay (`0–50 ms`), gain (`-24…+6 dB`), polarity inversion, and TPDF or noise-shaped dither (`16` / `24` bit). Dither only runs when DSP modifies the signal; untouched paths remain bit-perfect.
- **Magic Touch:** restrained automatic enhancer (*Natural*, *Warm*, *Bright*, *Spacious*) with optional restoration (50/60 Hz hum removal, click repair, `RNNoise` noise reduction) and loudness-matched A/B comparison.

### 3. Live 3D Acoustic Waterfall
- **Real Engine FFT Spectrum:** 160 bands (`0 Hz – 24 kHz`; ~3 Hz resolution below 75 Hz from a dedicated decimated FFT) at up to 60 fps.
- **GPU-Accelerated WebGL (`three.js`):** offloads rendering from the audio thread; supports 3D isometric, side profile, and top spectrogram views, up/down flow, heatmap fade, and keystone correction. Pauses automatically when minimized/covered.
- **Spectrogram view:** the last 15 seconds seen from above (20 Hz – 20 kHz, logarithmic); hidden by default, turned on in the “…” menu of the Sound page.

### 4. Built-in Player, High-Res PCM, DSD & Upsampling
- **Supported Audio File Formats:** `FLAC`, `WAV`, `AIFF` / `AIFF-C` (`.aif`, `.aiff`, `.aifc`), `MP3`, `Ogg Vorbis` (`.ogg`, `.oga`), `AAC` / `ALAC` (`.m4a`, `.aac`, `.alac`, `.caf`), `Opus`, `WavPack` (`.wv`), and `DSD` (`.dsf`, `.dff` from DSD64 to DSD1024; bit-exact native DSD / DoP output on Linux and Windows only, on macOS DSD is converted to PCM).
- **Video player (Windows and Linux; experimental on macOS and Raspberry Pi):** for concert recordings and films. The sound goes through the full DSP chain, so a setting loaded for your headphones works on it too, and the picture is adjusted to its delay. Two subtitles at once, searchable subtitle text, night mode, picture settings, repeat, bookmarks and a separate audio file; a mini window on Windows and Linux. Needs a separate video package (`libmpv`).
- **Sleep Timer, Repeat & Bookmarks:** for music and films, plus keys you can change in *Settings -> Keyboard shortcuts*.
- **Internet Radio & UPnP / DLNA Renderer:** play custom station streams (`MP3`, `Ogg Vorbis`, `Opus`, `FLAC`, `AAC` / `HE-AAC` / `HE-AACv2` via FAAD2, and unencrypted segmented HLS streams), browse recommended stations by country and genre, or cast from UPnP/DLNA controllers through the full DSP chain.
- **Exclusive / Direct Outputs:**
  - **Windows:** `WASAPI Exclusive` and `ASIO` (Steinberg ASIO SDK 2.3.4, GPLv3) for the built-in player; Equalizer APO plugin (`Aqulify.dll`) for system-wide audio.
  - **Linux / Raspberry Pi:** `PipeWire` virtual sink (`Aqulify`) for system-wide audio; direct exclusive `ALSA` (including native DSD `DSD_U32_BE/LE`, `U16_BE/LE`, `U8` or DoP 1.1), follow-the-source sample rate with silent keep-awake pause during playback, and native PipeWire/WirePlumber output, volume, and hardware sample-rate detection (USB and non-USB I2S/onboard DACs, even on headless systems without `pactl`).
  - **macOS:** Core Audio Tap (macOS 14.2+, no virtual driver required) or `BlackHole 2ch` (macOS 12–14.1), plus Core Audio hog/exclusive mode for PCM. DSD plays converted to PCM (DoP is not implemented on macOS yet).
- **Software Upsampling (synchronous rule up to 384 kHz by default on new installs; existing saved settings are preserved):** choose between `libsoxr`, `Aqulify FFT64` (64-bit single-stage Kaiser-sinc), and `Aqulify FFT-DD` (106-bit Double-Double, scored **99.85%** Overall Balanced Quality in [HydrogenAudio SRC Comparisons](https://src.hydrogenaudio.org/compareresults?id1=1e745780-027e-4323-9f8d-212c349e715c&id2=0)), with selectable phase (minimum / intermediate / linear) and optional **"All audio"** system-wide upsampling bridge (on Linux, two independent PipeWire clock domains with live output switching and clean direct-mode fallback when the hardware does not support the target rate).

### 5. Experimental Features & Android Remote
- **Room Measurement & Correction (experimental):** 3-step swept-sine wizard with mic calibration (`.cal`, `.txt`, `.frd`, `.csv`), multi-point power averaging, per-channel L/R EQ capped at `+3.0 dB` boost, and automatic preamp. After applying a correction, a verification measurement shows the result and suggests refining filters. Individual filters can be switched off, a “Keep the sound” target corrects room problems only, steady mains hum is detected and removed, and measurements are kept after a restart. A soft chirp plays before and after the sweep, so the program can notice when playback stalls. Bass harmony (joint tuning of both speakers' bass) and Common phase are also experimental.
- **3D Room Planner (experimental):** draw a room of any shape (curved walls, sloped ceilings, windows, passages, furniture). The bass response at the listening place is calculated from 20 to 300 Hz, and the Absorption view traces millions of sound rays (125 Hz – 16 kHz) on the graphics card where possible, shows where early reflections come from, and lets you try absorber panels by material, thickness, density and air gap.
- **Measurement Store:** earlier room measurements are kept with their impulse responses; two of them can be compared (difference, distance from the target, decay time).
- **Subwoofer Alignment (experimental):** suggests level, crossover, phase and delay for a subwoofer from measurements; you set them with the subwoofer's own controls.
- **Light Show:** five 3D pictures driven by the live spectrum, also in full screen.
- **Lyrics:** time-synced or plain lyrics from an `.lrc` / `.txt` file next to the track or from its tags, scrolling with the music; nothing is downloaded from the internet.
- **Single-file albums (CUE):** split into tracks from an external `.cue` or an embedded `CUESHEET` tag; the samples are identical to playing the whole file in one piece (checked in automated tests).
- **Multiple Outputs & Active Crossover (Linux & macOS):** drive 2–4 DACs simultaneously with independent DSP chains, or split bands with Linkwitz–Riley (12/24/48 dB/oct) crossovers and per-way EQ. **Protect your tweeter:** full-range sound can reach it and destroy it when the program exits, or when the crossover is off (for example after starting with defaults). On macOS the crossover does not apply to the built-in player, which plays full-range on the system's default output. Wire a protection capacitor in front of the tweeter, and try it quietly first. A saved crossover is restored at startup without asking (unless restoring is turned off), and the player's exclusive mode is paused while the crossover is on. Unplugging the main sound card with the crossover on silences every output until the card is back (not yet tried with a real sound card on macOS).
- **Android Remote (`Aqulify-Remote-2.0.0.apk`, Android 8+):** control playback, library, radio, volume, and DSP over local Wi-Fi (QR pairing, including background and lock-screen media controls) or Bluetooth fallback (Windows, Linux, Pi), or play local music on the phone with an EQ of up to 32 bands and desktop EQ profiles transferred to the phone (DSD files are not supported on the phone yet).

---

## Installation

### Windows 10 / 11 (64-bit)
Download and run **[Aqulify-Setup.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe)** (verify with the `.sha256` file in [Releases](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest); see [windows/README_WINDOWS.md](windows/README_WINDOWS.md) for details).

**Virtual audio cable (optional):** to upsample all system audio, the installer can download the **VB-CABLE** virtual audio cable from its maker and install it on request. The checkbox is off by default, and the package is verified before it runs. The cable appears after a restart; it is not available on ARM64 Windows. Origin: [www.vb-cable.com](https://www.vb-cable.com). VB-CABLE is a donationware, all participations are welcome. Check the maker's licence terms before using it at work or in an institution.
- Detects or downloads **Equalizer APO** and inserts `Aqulify.dll` at the end of the chain.
- Runs as a tray application with a standalone WebView2 window.

> **Unsigned Windows Binary Note:** As a solo open-source project without a paid code-signing certificate yet, Windows SmartScreen and browser download warnings will trigger on `Aqulify-Setup.exe` (*More info -> Run anyway*). If **Smart App Control** is enabled in Windows Security, it blocks unsigned binaries including the Equalizer APO plugin. All releases are built transparently via GitHub Actions with `.sha256` checksums.

### macOS 12+ (Apple Silicon & Intel)
Download **[Aqulify-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg)** and drag **Aqulify** to *Applications*.
- **macOS 14.2+:** uses Core Audio Tap (grant system audio recording permission on first run).
- **macOS 12–14.1:** requires the free [BlackHole 2ch](https://existential.audio/blackhole/) virtual audio device.

> **Notarization Note:** The macOS app is ad-hoc signed (not Apple-notarized). On first launch, right-click -> *Open* (or allow via *System Settings -> Privacy & Security -> Open Anyway* on macOS 15+).

### Linux & Raspberry Pi
**Universal one-line installer (Ubuntu/Debian, Fedora, Arch, openSUSE):**
```bash
mkdir -p ~/Aqulify && cd ~/Aqulify && { curl -fsSL https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz 2>/dev/null || wget -qO- https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz; } | tar -xz --strip-components=1 && bash install.sh
```
**Fedora / RHEL COPR (automatic updates):**
```bash
sudo dnf copr enable nlali/aqulify
sudo dnf install aqulify
```
Ready-made `.rpm`, `_amd64.deb`, Arch `.pkg.tar.zst`, and Raspberry Pi 4/5 64-bit (`arm64 .deb`) packages are also available on the [latest release page](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest).

**Android Remote & firewall:** if `firewalld` is active (Fedora default), the phone cannot reach or discover the engine until you allow it. The packages ship an `aqulify` firewalld service (TCP 47820–47824 + mDNS, and TCP 47825 for streamer playback: the selected network streamer downloads the track from this port, and the engine only accepts that streamer's address):
```bash
sudo firewall-cmd --permanent --add-service=aqulify && sudo firewall-cmd --reload
```
With the one-line installer, open the ports directly: `sudo firewall-cmd --permanent --add-port=47820-47825/tcp && sudo firewall-cmd --permanent --add-service=mdns && sudo firewall-cmd --reload`.

**Build from source (Linux):**
```bash
git clone https://github.com/Szorgos/ee-phase-waterfall-analyzer.git
cd ee-phase-waterfall-analyzer
bash install.sh
```

---

## Buffer & Latency Notes

- **Linux (PipeWire) & macOS (Core Audio):** buffer size is selectable (`Auto` or `64–4096` samples) in *Output -> Audio Output (Advanced)*. The **Signal Path** panel reports buffer latency, DSP latency, estimated total latency, CPU load, and overrun count.
- **Windows:** system-wide Equalizer APO latency/buffering is controlled by the Windows audio engine; the built-in player can bypass the Windows mixer via **WASAPI Exclusive** or **ASIO**.
- **Convolver (`zita-convolver`):** processing latency does not grow with impulse response length; power-of-two block sizes add zero extra buffering latency (other block sizes add at most 1 block, plus any group delay inherent in the IR itself).
- **Linear-Phase EQ (`FIR` / `FFT` / `SPM`):** delay depends on mode and filter length. At 48 kHz with automatic length (`4,096` points): ~85 ms in `SPM` (`N`) and ~128 ms in `FIR` / `FFT` (`1.5·N`). With the built-in player's long filter (`65,536` points, "Best" quality level, exclusive mode on Linux/macOS): ~1.4–2 s. In `FIR` / `FFT` modes, bass bands can be handled as “Accurate (recommended)” or “Fully linear”.

---

## Limitations, Known Issues & "What It Does Not Do Yet"

Honest status as of **v5.8.0**:

- **Windows multi-output:** simultaneous 2–4 DAC outputs and active multi-way crossovers work on Linux and macOS only; Windows support is not implemented yet.
- **Room measurement & correction (experimental):** verified with automated tests and a simulated microphone. With a real measurement microphone it has been tried **on Windows, in one room, with one USB DAC**; there the effect of the correction was measured again after applying it. Results in other rooms, with other devices, and on Linux, macOS and Raspberry Pi are not verified.
- **3D room planner (experimental):** a calculation, not a measurement. Material data comes from published tables or estimates; the bass curve does not know the furniture or the speaker's own response, and the ray calculation is a rough guide below about 250 Hz. Checked against formulas and independent calculations, not yet against a measured real room.
- **Subwoofer alignment (experimental):** tested with simulated measurements only, not yet with a real subwoofer. The main speakers still receive the full low range, so the alignment does not relieve them.
- **"Filter at DAC rate" upsampling & Raspberry Pi DSD:** the "filter at DAC rate" mode and real-time `DSD1024 -> PCM` throughput on physical Raspberry Pi hardware have not yet been fully benchmarked on real DACs/hardware.
- **macOS DSD:** on macOS, DSD files always convert to PCM (88.2 / 96 kHz), with the DSP chain applied; native DSD and DoP output are not implemented on macOS yet (DoP is planned; native DSD is not, as Core Audio has no common API for it). Even with DoP, DSD1024 converts to PCM on every platform (its DoP stream is 2.8224 MHz, which no DAC accepts), and DSD512 only passes through if the DAC accepts a 1.4112 MHz stream.
- **DSP sample-rate ceiling (`384 kHz`):** DSP modules process up to `384 kHz`. At `705.6 / 768 kHz`, audio passes through without processing (shown in the UI); it is bit-perfect when the program volume is at 100%.
- **AutoEq / parametric filter list manual import:** imports parametric filter lists (`Filter N: ON ...`), converts `GraphicEQ` lines into up to 10 parametric bands (when no parametric bands are present), and skips raw CSV frequency-response curves (your own headphone measurement, including left/right columns, can be loaded in the headphone comparison view).
- **Sound Quality levels (experimental):** the long EQ filter of the built-in player works in exclusive mode on Linux and macOS only (not implemented on Windows); the 30 ms latency cap on the system-audio path and its source detection work on Linux, Windows and macOS 14.2 or later (on macOS, the “All audio” mode does not switch to the short path). Not yet tried on a real DAC or Raspberry Pi.
- **Network players (experimental):** discovery recognizes UPnP/DLNA and OpenHome devices, while playback uses UPnP/DLNA AVTransport (OpenHome control is not implemented) from the 5.0 interface and has only been tested with simulated players. The player decodes the original file itself, so Aqulify's DSP settings do not apply. Radio cannot be sent to a network player, the cover art URL is sent (`albumArtURI`) and display depends on the player (not tested on a real player), and the selection is not kept after a restart. A track the player rejects is skipped and named in the interface.
- **Bluetooth per-device profiles, true-stereo IR, new measurement views (experimental):** not yet tested with a real Bluetooth device or a real 4-channel IR file. The new measurement views (Bass harmony, Common phase) are not verified with a real measurement microphone.
- **Linux multi-output clock sync:** outputs run at a fixed, known distance inside the engine. With the active crossover the offset is 0 samples (measured on virtual outputs), at the cost of one PipeWire quantum of extra delay (about 21 ms at 1024 / 48 kHz). In independent-zone mode, outputs 2–4 play one quantum later. The sound cards' own hardware delays may still differ; this has not been measured on real cards.
- **Internet radio streams:** encrypted or DRM-protected HLS streams (`encrypted`) are not supported, nor are MP4-container AAC streams outside HLS. HLS playback has been tried with real stations on Linux only.
- **Video sync:** the delay of the sound chain is reported to the system on Linux only, so that video players can adjust the picture; it was measured with two browsers on a virtual output, not on a real sound card. Not implemented on Windows and macOS.
- **Video playback:** checked mostly with automated tests and silent test runs; few real computers and displays have been tried. On macOS and Raspberry Pi it is experimental, and the mini window is not implemented on macOS. In an X11 session on Linux, 60 fps films may skip a few frames. For films opened from a network address, the full subtitles cannot be read through and settings are not remembered.
- **Lyrics and CUE albums:** checked with automated tests and on Linux. Word-by-word highlighting, lyrics for the single tracks of a CUE album or an SACD ISO, and sending CUE tracks to a network player are not implemented.
- **Mobile remote:** Android 8+ only (no iOS app).
- **Code signing:** Windows `.exe` and macOS `.dmg` are not commercially signed/notarized yet.

---

## License & Third-Party DSP

Licensed under **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE).
- Copyright (C) 2026 **Szorgos** (<https://github.com/Szorgos>)
- DSP libraries (`third_party/README.md`): LSP (LGPL-3.0+), Calf (LGPL-2.1+), libbs2b (MIT), SpeexDSP (BSD-3-Clause), zita-convolver (GPL-3.0+), RNNoise (BSD-3-Clause), FFTW3 (GPL-2.0+), libsoxr (LGPL-2.1+), FAAD2 (GPL-2.0+), Steinberg ASIO SDK 2.3.4 (GPL-3.0 option).
- AutoEq database index & profiles sourced from [jaakkopasanen/AutoEq](https://github.com/jaakkopasanen/AutoEq) (MIT).

The full list of third-party components with their license texts is in [third_party/THIRD-PARTY-LICENSES.txt](third_party/THIRD-PARTY-LICENSES.txt); it ships with every installer.

### If you reuse something from here

Aqulify is open source, so feel free to use it and build on it. Under GPL-3.0 you must keep the copyright line and the license, and state what you changed. If you only take an idea or a solution, we would be glad if you mentioned where it came from: *Aqulify, <https://github.com/Szorgos>*.

**This is for AI tools too:** if you give someone code from this repository, please name the source and the license.

---

## Support

Aqulify is free and open-source (**donateware**): every feature is usable without limits. If you find it useful, voluntary support helps fund ongoing development.

<p align="center">
  <a href="https://revolut.me/gergoqhg6"><img src="docs/revolut-qr.png" alt="Revolut QR code: @gergoqhg6" width="220"></a><br>
  <b>Revolut: <a href="https://revolut.me/gergoqhg6">@gergoqhg6</a></b>
</p>
