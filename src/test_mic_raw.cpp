/**
 * @file test_mic_raw.cpp
 * @brief S3 / L0: néma próbaprogram a Windows-mikrofon nyers (RAW) felvételi módjához és a hálózati brumm felméréséhez.
 *
 * Csak felvevőeszközt (eCapture) nyit meg; hangot nem ad ki, lejátszóeszközt és loopbacket nem használ, hangfájlt nem
 * ment, és a mintákat sem írja ki: csak összesítő számokat (HRESULT, szint, sávszintek, hálózati vonalak).
 *
 *  1. Az összes aktív felvevőeszköz: név, mit jelent be a RAW-ról, a Windows hangjavításainak állapota (Registry).
 *  2. A kiválasztott eszközön (alapból az alapértelmezett) `--seconds` ideig felvesz kétszer:
 *     a) a motor mai módján (megosztott mód, mono float32 48 kHz, AUTOCONVERTPCM);
 *     b) ugyanígy, RAW kéréssel (IAudioClient2::SetClientProperties, az Initialize előtt);
 *     c) ha b) az Initialize-nál bukik: RAW a Windows keverési formátumában (átalakítás nélkül), az első csatornán;
 *     d) a mérés valódi felvevőjével (WasapiMicCapture, L1: RAW-kérés + visszalépés), a rawInfo() és a naplósor.
 *  Minden felvételnél: hol vannak a pontosan nulla minták (az eszköz indulása vagy a folyam közepe).
 *  3. Mindhárom felvételről: RMS, csúcs, DC, 1/3 oktávos sávszintek, és az 50/60/100/120/150/180 Hz-es vonal szintje a
 *     ±2 Hz-es környezethez képest.
 *
 * CI-gépen (mikrofon nélkül) csak az eszközlista és a hibautak futnak; ez nem hiba.
 * Használat: test_mic_raw.exe [--seconds 3] [--device <index a listából>] [--list]
 *
 * S3 / L4: `--measure-path --name <névrészlet>` – a mérés valódi útja, hang nélkül. A MeasurementSession a valódi
 * createMicCapture()-rel vesz fel, a lejátszás néma (a playFile semmilyen eszközt nem nyit meg, csak sikert jelez), így
 * a felvétel csak szobazaj és brumm. A munkamenet a mérőjel hiánya miatt hibával ér véget: ez várt eredmény. A felvételt
 * egy átengedő MicCapture a memóriában megtartja, és a program a mérés ablakain (E, K, F, „both” mód) a valódi
 * hum::detect / hum::fit függvényekkel kiírja a brummot és a kapu döntését. Eszközt csak név szerint választ (név nélkül
 * csak listáz), a virtuális kábelt magától soha. Hangfájlt nem ment: a munkamenet ideiglenes mérőjel-fájlját (csend és a
 * meg nem szólaló sweep) egy saját ideiglenes mappába írja, és a végén törli.
 */
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "room/mic_capture_wasapi.hpp"   // wasapi_detail: GUID-ok, Com<>, utf8/wide, friendlyName
#include "room/wasapi_raw.hpp"
// L4: a mérés valódi útja (a windows.h a fenti fejlécből NOMINMAX-szal jön)
#include <endpointvolume.h>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include "room/hum_remove.hpp"
#include "room/measurement_session.hpp"

using namespace aqulify::room;
using namespace aqulify::room::wasapi_detail;
namespace wr = aqulify::room::wasapi_raw;

static int g_fail = 0;
#define CHECK(c, ...) do { const bool ok_ = static_cast<bool>(c); std::printf("  [%s] ", ok_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); std::printf("\n"); if (!ok_) ++g_fail; } while (0)

namespace {

constexpr uint32_t kRate = 48000;
constexpr double kPi = 3.14159265358979323846;

struct Dev {
    std::wstring id;
    std::string name;
    bool isDefault = false;
};

enum class Mode { Normal, Raw, RawMixFormat };

const char* modeName(Mode m) {
    return m == Mode::Normal ? "a) mai mód (megosztott, mono float 48 kHz, AUTOCONVERTPCM)"
         : m == Mode::Raw    ? "b) RAW kéréssel (mono float 48 kHz, AUTOCONVERTPCM)"
                             : "c) RAW a Windows keverési formátumában (átalakítás nélkül, 1. csatorna)";
}

struct CaptureResult {
    HRESULT hrActivate = S_OK, hrRaw = S_OK, hrInit = S_OK, hrStart = S_OK;
    bool rawRequested = false;
    bool ok = false;
    uint32_t rate = kRate;
    unsigned channels = 1;
    std::string format;
    std::vector<float> samples;   // csak a memóriában; nem kerül ki
    size_t silentFrames = 0;
    size_t discontinuities = 0;
};

void printHr(const char* what, HRESULT hr) {
    std::printf("     %-34s 0x%08lX%s\n", what, static_cast<unsigned long>(hr), SUCCEEDED(hr) ? " (siker)" : "");
}

std::vector<Dev> listCaptureDevices(IMMDeviceEnumerator* en) {
    std::vector<Dev> out;
    std::wstring defId;
    {
        Com<IMMDevice> def;
        LPWSTR id = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, def.put())) && SUCCEEDED(def->GetId(&id)) && id) {
            defId = id;
            CoTaskMemFree(id);
        }
    }
    Com<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, col.put()))) return out;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        Com<IMMDevice> dev;
        if (FAILED(col->Item(i, dev.put()))) continue;
        LPWSTR id = nullptr;
        if (FAILED(dev->GetId(&id)) || !id) continue;
        Dev d;
        d.id = id;
        d.isDefault = defId == id;
        CoTaskMemFree(id);
        d.name = friendlyName(dev.p);
        out.push_back(std::move(d));
    }
    return out;
}

/** Egy felvétel a megadott módban. Csak a felvevőeszközt nyitja meg. */
CaptureResult capture(IMMDeviceEnumerator* en, const std::wstring& id, Mode mode, double seconds) {
    CaptureResult r;
    Com<IMMDevice> dev;
    HRESULT hr = en->GetDevice(id.c_str(), dev.put());
    if (FAILED(hr) || !dev) { r.hrActivate = FAILED(hr) ? hr : E_POINTER; return r; }
    Com<IAudioClient> client;
    hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put()));
    r.hrActivate = hr;
    if (FAILED(hr)) return r;
    if (mode != Mode::Normal) {
        r.rawRequested = true;
        r.hrRaw = wr::requestRawMode(client.p);
        if (FAILED(r.hrRaw)) return r;
    }
    WAVEFORMATEX wf{};
    WAVEFORMATEX* mix = nullptr;
    const WAVEFORMATEX* use = &wf;
    DWORD flags = 0;
    if (mode == Mode::RawMixFormat) {
        hr = client->GetMixFormat(&mix);
        if (FAILED(hr) || !mix) { r.hrInit = FAILED(hr) ? hr : E_POINTER; return r; }
        use = mix;
    } else {
        wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        wf.nChannels = 1;
        wf.nSamplesPerSec = kRate;
        wf.wBitsPerSample = 32;
        wf.nBlockAlign = 4;
        wf.nAvgBytesPerSec = kRate * 4;
        flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    }
    r.rate = use->nSamplesPerSec;
    r.channels = use->nChannels;
    // A keverési formátum: 32 bites lebegőpontos (közvetlenül vagy WAVE_FORMAT_EXTENSIBLE-ben), ezt dolgozzuk fel
    bool isFloat = use->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (use->wFormatTag == WAVE_FORMAT_EXTENSIBLE && use->cbSize >= 22) {
        static const GUID kFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
        isFloat = IsEqualGUID(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(use)->SubFormat, kFloat) != 0;
    }
    char fb[96];
    std::snprintf(fb, sizeof(fb), "%u Hz, %u csatorna, %u bit%s", static_cast<unsigned>(use->nSamplesPerSec),
                  static_cast<unsigned>(use->nChannels), static_cast<unsigned>(use->wBitsPerSample),
                  isFloat ? " lebegőpontos" : " egész");
    r.format = fb;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000 /* 200 ms */, 0, use, nullptr);
    r.hrInit = hr;
    const unsigned blockFloats = use->nBlockAlign / 4;
    if (mix) CoTaskMemFree(mix);
    if (FAILED(hr)) return r;
    if (!isFloat || use == nullptr || blockFloats == 0) { r.hrInit = AUDCLNT_E_UNSUPPORTED_FORMAT; return r; }
    Com<IAudioCaptureClient> cap;
    hr = client->GetService(kIID_IAudioCaptureClient, reinterpret_cast<void**>(cap.put()));
    if (FAILED(hr) || !cap) { r.hrStart = FAILED(hr) ? hr : E_POINTER; return r; }
    const size_t want = static_cast<size_t>(seconds * r.rate);
    r.samples.reserve(want + r.rate);
    hr = client->Start();
    r.hrStart = hr;
    if (FAILED(hr)) return r;
    const ULONGLONG t0 = GetTickCount64();
    const ULONGLONG limitMs = static_cast<ULONGLONG>(seconds * 1000.0) + 3000;   // ha nem jön adat, ne várjunk örökké
    while (r.samples.size() < want && GetTickCount64() - t0 < limitMs) {
        Sleep(5);
        UINT32 packet = 0;
        if (FAILED(cap->GetNextPacketSize(&packet))) break;
        while (packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD fl = 0;
            if (FAILED(cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) { packet = 0; break; }
            if (fl & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) ++r.discontinuities;
            const float* f = reinterpret_cast<const float*>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                const float v = ((fl & AUDCLNT_BUFFERFLAGS_SILENT) || !f) ? 0.0f : f[static_cast<size_t>(i) * blockFloats];
                r.samples.push_back(v);
            }
            if (fl & AUDCLNT_BUFFERFLAGS_SILENT) r.silentFrames += frames;
            cap->ReleaseBuffer(frames);
            if (FAILED(cap->GetNextPacketSize(&packet))) { packet = 0; break; }
        }
    }
    client->Stop();
    r.ok = r.samples.size() >= want / 2;
    return r;
}

// ---- elemzés (csak összesítő számok) ----

void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / static_cast<double>(len);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

double dbOf(double lin) { return lin > 1e-12 ? 20.0 * std::log10(lin) : -240.0; }

void analyze(const std::vector<float>& x, uint32_t rate) {
    if (x.size() < rate / 2) { std::printf("     (túl rövid felvétel az elemzéshez)\n"); return; }
    // A felvétel első 0,3 s-a kimarad (az eszköz indulása)
    const size_t skip = std::min(x.size() / 4, static_cast<size_t>(0.3 * rate));
    double mean = 0.0, pk = 0.0;
    for (size_t i = skip; i < x.size(); ++i) mean += x[i];
    mean /= static_cast<double>(x.size() - skip);
    double ss = 0.0;
    size_t exactZero = 0;
    for (size_t i = skip; i < x.size(); ++i) {
        const double d = x[i] - mean;
        ss += d * d;
        pk = std::max(pk, std::fabs(static_cast<double>(x[i])));
        if (x[i] == 0.0f) ++exactZero;
    }
    const double rms = std::sqrt(ss / static_cast<double>(x.size() - skip));
    std::printf("     szint: RMS %.1f dBFS, csúcs %.1f dBFS, DC %+.2e, pontos nulla minták %.1f %%\n", dbOf(rms), dbOf(pk),
                mean, 100.0 * static_cast<double>(exactZero) / static_cast<double>(x.size() - skip));

    // Hann-ablakos FFT a leghosszabb 2-hatvány darabon (amplitúdó-skálázás: szinuszra a csúcsamplitúdó)
    size_t n = 1;
    while (n * 2 <= x.size() - skip) n *= 2;
    std::vector<std::complex<double>> a(n);
    double wsum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
        wsum += w;
        a[i] = (x[skip + i] - mean) * w;
    }
    fft(a);
    const double df = static_cast<double>(rate) / static_cast<double>(n);
    auto amp = [&](size_t k) { return 2.0 * std::abs(a[k]) / wsum; };
    // Teljesítmény binenként (a sávszintekhez; Hann ENBW = 1,5 bin)
    auto pw = [&](size_t k) { const double m = std::abs(a[k]) / wsum; return 2.0 * m * m / 1.5; };

    std::printf("     1/3 oktávos sávok (dBFS, RMS):\n      ");
    static const double kCenters[] = {25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000,
                                      1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};
    int col = 0;
    for (double fc : kCenters) {
        const double lo = fc * std::pow(2.0, -1.0 / 6.0), hi = fc * std::pow(2.0, 1.0 / 6.0);
        if (hi >= rate / 2.0) break;
        double e = 0.0;
        for (size_t k = static_cast<size_t>(std::ceil(lo / df)); k <= static_cast<size_t>(hi / df) && k < n / 2; ++k)
            e += pw(k);
        std::printf("%6g:%6.1f ", fc, 10.0 * std::log10(std::max(e, 1e-24)));
        if (++col % 6 == 0) std::printf("\n      ");
    }
    std::printf("\n");

    std::printf("     hálózati vonalak (a vonal csúcsamplitúdója és a ±0,7–2 Hz-es környezet mediánjához mért kiemelkedés):\n");
    static const double kLines[] = {50, 60, 100, 120, 150, 180};
    for (double f : kLines) {
        const size_t c = static_cast<size_t>(std::lround(f / df));
        size_t best = c;
        for (size_t k = c > 2 ? c - 2 : 0; k <= c + 2; ++k)
            if (amp(k) > amp(best)) best = k;
        std::vector<double> nb;
        for (double o = 0.7; o <= 2.0; o += df) {
            const size_t kl = static_cast<size_t>(std::lround((f - o) / df)), kh = static_cast<size_t>(std::lround((f + o) / df));
            nb.push_back(amp(kl));
            nb.push_back(amp(kh));
        }
        std::sort(nb.begin(), nb.end());
        const double med = nb.empty() ? 0.0 : nb[nb.size() / 2];
        const double prom = dbOf(amp(best)) - dbOf(med);
        std::printf("       %5.0f Hz: %6.1f dBFS (%.2f Hz-en), kiemelkedés %+5.1f dB%s\n", f, dbOf(amp(best)),
                    static_cast<double>(best) * df, prom, prom >= 12.0 ? "  <- brummgyanú (>= 12 dB)" : "");
    }
}

/**
 * Honnan jönnek a pontosan nulla minták (L0: RAW-ban 7,9 %)? Az első nem nulla minta helye, és utána a nullák száma
 * és a leghosszabb nullasorozat. Ha mind az elején van, az eszköz indulása adja (a mérésben a bemelegítés alatt marad).
 */
void zeroReport(const std::vector<float>& x, uint32_t rate) {
    size_t first = 0;
    while (first < x.size() && x[first] == 0.0f) ++first;
    size_t after = 0, run = 0, longest = 0;
    for (size_t i = first; i < x.size(); ++i) {
        if (x[i] == 0.0f) { ++after; longest = std::max(longest, ++run); }
        else run = 0;
    }
    std::printf("     nullák: az első nem nulla minta %.1f ms-nál (%zu minta); utána %zu nulla, a leghosszabb sorozat %zu minta\n",
                1000.0 * static_cast<double>(first) / rate, first, after, longest);
}

void report(const CaptureResult& r, Mode m) {
    std::printf("\n   %s\n", modeName(m));
    printHr("Activate", r.hrActivate);
    if (r.rawRequested) printHr("SetClientProperties (RAW)", r.hrRaw);
    if (SUCCEEDED(r.hrActivate) && SUCCEEDED(r.hrRaw)) {
        printHr("Initialize", r.hrInit);
        if (SUCCEEDED(r.hrInit)) printHr("Start", r.hrStart);
    }
    if (!r.format.empty()) std::printf("     formátum: %s\n", r.format.c_str());
    if (r.hrActivate == E_ACCESSDENIED || r.hrInit == E_ACCESSDENIED)
        std::printf("     (E_ACCESSDENIED: a Windows adatvédelmi beállítása tiltja a mikrofont az asztali appoknak)\n");
    if (!r.ok) {
        std::printf("     felvétel: nem sikerült (%zu minta)\n", r.samples.size());
        return;
    }
    std::printf("     felvétel: %.2f s, csendjelzős csomag %zu minta, folytonossági hiba %zu\n",
                static_cast<double>(r.samples.size()) / r.rate, r.silentFrames, r.discontinuities);
    zeroReport(r.samples, r.rate);
    analyze(r.samples, r.rate);
}

// ---- S3 / L4: a mérés valódi útja, hang nélkül ----

/** Amit az átengedő felvevő megtart (a munkamenet munkaszálán íródik; a munkamenet lebontása után olvassuk). */
struct TapShared {
    std::vector<float> rec;      // csak a memóriában; nem kerül ki
    size_t lastFrames = 0;       // a recordedFrames() legutóbbi értéke
    size_t atPlay = 0;           // a munkamenet ezt olvasta közvetlenül a (néma) lejátszás előtt
    MicRawInfo raw;
    double wallSec = 0.0;        // a felvétel faliórával (start után → stop)
    bool started = false;
    std::string startError;
};

/** Átengedő MicCapture: mindent a valódi felvevő (createMicCapture) csinál, ez csak megjegyzi az eredményt. */
class TapMic final : public MicCapture {
public:
    TapMic(std::unique_ptr<MicCapture> in, TapShared* sh) : in_(std::move(in)), sh_(sh) {}
    std::vector<InputDevice> listInputs(bool m) override { return in_->listInputs(m); }
    bool start(const std::string& id, uint32_t sr, double maxSec, std::string& err) override {
        const bool ok = in_->start(id, sr, maxSec, err);
        sh_->started = ok;
        sh_->startError = err;
        sh_->raw = in_->rawInfo();
        t0_ = std::chrono::steady_clock::now();
        return ok;
    }
    std::vector<float> stop() override {
        std::vector<float> v = in_->stop();
        sh_->wallSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
        sh_->raw = in_->rawInfo();
        sh_->rec = v;
        return v;
    }
    bool running() const override { return in_->running(); }
    float takePeak() override { return in_->takePeak(); }
    size_t recordedFrames() const override {
        const size_t n = in_->recordedFrames();
        sh_->lastFrames = n;
        return n;
    }
    MicRawInfo rawInfo() const override { return in_->rawInfo(); }

private:
    std::unique_ptr<MicCapture> in_;
    TapShared* sh_;
    std::chrono::steady_clock::time_point t0_;
};

std::string lowerAscii(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/** RMS (DC nélkül) egy ablakon, dBFS. */
double windowRmsDb(const std::vector<float>& x, const hum::Window& w) {
    if (w.count == 0) return -240.0;
    double m = 0.0, s = 0.0;
    for (size_t i = w.start; i < w.start + w.count; ++i) m += x[i];
    m /= static_cast<double>(w.count);
    for (size_t i = w.start; i < w.start + w.count; ++i) s += (x[i] - m) * (x[i] - m);
    return dbOf(std::sqrt(s / static_cast<double>(w.count)));
}

/** A kapu döntése szavakkal (a hum::fit korai kilépéseinek sorrendjében). */
const char* gateText(const hum::Fit& f) {
    if (!f.ok) return "nincs modell";
    if (!f.rejected) return "ÁTENGEDI: állandó brumm, a mérésnél kivonható";
    if (f.windows.size() < 2) return "ELVETI: kevés használható ablak";
    if (std::fabs(f.driftHzPerSec) > hum::kMaxDriftHzPerSec) return "ELVETI: túl gyorsan vándorol";
    if (!f.h[0].used) return "ELVETI: az alap nem emelkedik ki a zajból";
    if (f.maxPhaseDevRad > hum::kGatePhaseRad) return "ELVETI: a fázisa ablakonként eltér";
    if (f.maxAmpDevRel > hum::kGateAmpRel) return "ELVETI: a szintje ablakonként eltér";
    return "ELVETI";
}

void printFit(const char* label, const hum::Fit& f) {
    if (!f.ok) { std::printf("     %s: nincs modell\n", label); return; }
    std::printf("     %s: %.3f Hz, vándorlás %+.2f mHz/s; szint (csúcs) 1.: %.1f, 2.: %.1f, 3.: %.1f dBFS\n", label, f.f0,
                1000.0 * f.driftHzPerSec, dbOf(f.h[0].amp), dbOf(f.h[1].amp), dbOf(f.h[2].amp));
    std::printf("        kapu: fázis %.2f rad (határ %.1f), szint %.0f %% (határ %.0f %%) -> %s\n", f.maxPhaseDevRad,
                hum::kGatePhaseRad, 100.0 * f.maxAmpDevRel, 100.0 * hum::kGateAmpRel, gateText(f));
}

/**
 * A mérés valódi útja (MeasurementSession + createMicCapture), néma lejátszással, az alapbeállítású („both”, 3 s)
 * mérés fájlelrendezésével. Visszatérés: 0 lefutott, 1 hiba, 2 nem indult (név hiányzik vagy nem egyértelmű).
 */
int measurePath(IMMDeviceEnumerator* en, const std::vector<Dev>& devs, const std::string& want) {
    std::printf("\n[3] Mérési út, hang nélkül (a lejátszás néma; hangfájlt nem ment)\n");
    if (want.empty()) {
        std::printf("     Válaszd ki a mikrofont név szerint: --name \"<névrészlet a fenti listából>\". Felvétel nem indult.\n");
        return 2;
    }
    std::vector<size_t> hits;
    for (size_t i = 0; i < devs.size(); ++i)
        if (lowerAscii(devs[i].name).find(lowerAscii(want)) != std::string::npos) hits.push_back(i);
    if (hits.size() != 1) {
        std::printf("     A(z) \"%s\" névrészletre %zu eszköz illik; egyértelmű névrészlet kell. Felvétel nem indult.\n",
                    want.c_str(), hits.size());
        return 2;
    }
    const Dev& d = devs[hits[0]];
    // A virtuális kábel kimenete nem mikrofon: csak akkor, ha a névrészletben maga a „cable” szó is szerepel
    if (lowerAscii(d.name).find("cable") != std::string::npos && lowerAscii(want).find("cable") == std::string::npos) {
        std::printf("     \"%s\" virtuális kábel, nem mikrofon: magától nem választom. Felvétel nem indult.\n", d.name.c_str());
        return 2;
    }
    std::printf("     eszköz: %s\n", d.name.c_str());
    {   // Az eszköz saját (keverési) formátuma: csak lekérdezés, folyam nem indul
        Com<IMMDevice> dev;
        Com<IAudioClient> cl;
        WAVEFORMATEX* mix = nullptr;
        if (SUCCEEDED(en->GetDevice(d.id.c_str(), dev.put())) &&
            SUCCEEDED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(cl.put()))) &&
            SUCCEEDED(cl->GetMixFormat(&mix)) && mix) {
            std::printf("     formátum: az eszközé %lu Hz, %u csatorna, %u bit; a mérés mono 32 bit lebegőpontos 48 kHz-et kér\n",
                        static_cast<unsigned long>(mix->nSamplesPerSec), static_cast<unsigned>(mix->nChannels),
                        static_cast<unsigned>(mix->wBitsPerSample));
            CoTaskMemFree(mix);
        }
        // A bemeneti hangerő (végponti szint): csak kiolvasás, a program nem állítja
        static const IID kIID_EndpointVolume = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
        Com<IAudioEndpointVolume> vol;
        float db = 0.0f, sc = 0.0f, mn = 0.0f, mx = 0.0f, st = 0.0f;
        BOOL mute = FALSE;
        if (dev.p && SUCCEEDED(dev->Activate(kIID_EndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(vol.put()))) &&
            SUCCEEDED(vol->GetMasterVolumeLevel(&db)) && SUCCEEDED(vol->GetMasterVolumeLevelScalar(&sc))) {
            const bool range = SUCCEEDED(vol->GetVolumeRange(&mn, &mx, &st));
            vol->GetMute(&mute);
            std::printf("     bemeneti hangerő: %+.1f dB (csúszka %.0f %%)%s", db, 100.0 * sc, mute ? ", NÉMÍTVA" : "");
            if (range) std::printf("; tartomány %+.1f .. %+.1f dB", mn, mx);
            std::printf("\n");
        } else {
            std::printf("     bemeneti hangerő: nem olvasható\n");
        }
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path(ec) / ("aq-s3-l4-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(tmp, ec);
    TapShared sh;
    std::mutex mu;
    std::condition_variable cv;
    std::string endMsg;
    bool played = false;
    MeasureConfig cfg;   // az alapbeállítás: "both", 3 s-os sweep, −20 dBFS (nem szól meg)
    {
        SessionDeps dep;
        dep.makeMic = [&sh]() -> std::unique_ptr<MicCapture> {
            auto in = createMicCapture();
            if (!in) return nullptr;
            return std::make_unique<TapMic>(std::move(in), &sh);
        };
        // NÉMA lejátszás: semmilyen hangeszközt nem nyit meg, a fájlt sem olvassa; csak a lejátszás pillanatát jegyzi
        dep.playFile = [&sh, &played](const std::string&, std::string&) {
            played = true;
            sh.atPlay = sh.lastFrames;
            return true;
        };
        dep.stopPlayback = [] {};
        dep.pauseMedia = [] {};
        dep.tempDir = tmp.string();
        dep.post = [&](const std::string& s) {
            if (s.find("\"measurement_error\"") == std::string::npos && s.find("\"measurement_result\"") == std::string::npos &&
                s.find("\"measurement_stopped\"") == std::string::npos)
                return;
            std::lock_guard<std::mutex> lk(mu);
            if (endMsg.empty()) endMsg = s;
            cv.notify_all();
        };
        MeasurementSession session(std::move(dep));
        std::string err;
        std::fflush(stdout);
        if (!session.startMeasurement(cfg, utf8(d.id.c_str()), err)) {
            std::printf("     a mérés nem indult (%s)\n", err.c_str());
            fs::remove_all(tmp, ec);
            return 1;
        }
        std::unique_lock<std::mutex> lk(mu);
        if (!cv.wait_for(lk, std::chrono::seconds(60), [&] { return !endMsg.empty(); })) {
            lk.unlock();
            session.stop();
        }
    }   // a munkamenet lebontása megvárja a munkaszálat
    fs::remove_all(tmp, ec);

    std::printf("     RAW: %s\n", formatMicRawLog(sh.raw).empty() ? "nincs adat" : formatMicRawLog(sh.raw).c_str());
    if (!sh.started) {
        std::printf("     a mikrofon nem indult (%s)\n", sh.startError.c_str());
        CHECK(false, "a mérés felvevője elindul");
        return 1;
    }
    const std::vector<float>& rec = sh.rec;
    const double R = MeasurementSession::kRate;
    const double wantFrames = sh.wallSec * R;
    std::printf("     felvétel: %.2f s (faliórával %.2f s, eltérés %+.0f ms)\n", static_cast<double>(rec.size()) / R,
                sh.wallSec, 1000.0 * (static_cast<double>(rec.size()) - wantFrames) / R);
    {   // Kiesett blokkok: a felvevő csendjelzős csomagnál nullákat tesz be; a folyam közepén ≥ 1 ms pontos nulla gyanús
        size_t first = 0, runs = 0, run = 0, zeros = 0;
        while (first < rec.size() && rec[first] == 0.0f) ++first;
        for (size_t i = first; i < rec.size(); ++i) {
            if (rec[i] == 0.0f) {
                ++run;
            } else {
                if (run >= 48) { ++runs; zeros += run; }
                run = 0;
            }
        }
        std::printf("     hiányzó blokk gyanúja: %zu nullasorozat (>= 1 ms) a folyam közepén, összesen %.1f ms; indulás %.0f ms\n",
                    runs, 1000.0 * static_cast<double>(zeros) / R, 1000.0 * static_cast<double>(first) / R);
    }

    // Ugyanazok az ablakok, mint a runMeasurement-ben („both”): E a sweep előtt, K a két sweep között, F a végén
    const auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, MeasurementSession::kRate, 0.1f);
    const size_t kR = MeasurementSession::kRate;
    const size_t warmNoise = MeasurementSession::kWarmupFrames;
    const size_t sweepStart = warmNoise + MeasurementSession::kWarmupGapFrames + static_cast<size_t>(MeasurementSession::kLeadSec * kR);
    constexpr double kGapSec = 1.0;   // = MeasurementSession::kGapSec (privát): a két sweep közti szünet alapmódban
    const size_t gap = static_cast<size_t>(kGapSec * kR);
    const size_t secondStart = sweepStart + sweep.size() + gap;
    const size_t signalEnd = secondStart + sweep.size();
    const size_t at = sh.atPlay, w08 = static_cast<size_t>(0.8 * kR);
    auto win = [&](size_t s, size_t e) {
        e = std::min(e, rec.size());
        return e > s ? hum::Window{ s, e - s } : hum::Window{};
    };
    const size_t eEnd = at + sweepStart, eMin = at + warmNoise + static_cast<size_t>(0.3 * kR);
    const hum::Window wE = win(std::max(eMin, eEnd > w08 ? eEnd - w08 : 0), eEnd);
    const size_t kEnd = at + secondStart;
    const hum::Window wK = win(kEnd - gap / 2, kEnd);
    const size_t fMin = at + signalEnd + static_cast<size_t>(0.5 * kR);
    const hum::Window wF = win(std::max(fMin, rec.size() > w08 ? rec.size() - w08 : 0), rec.size());
    std::printf("     zajszint (RMS, DC nélkül): E %.1f, K %.1f, F %.1f dBFS (a mérés ablakai, 0,8 / 0,5 / 0,8 s)\n",
                windowRmsDb(rec, wE), windowRmsDb(rec, wK), windowRmsDb(rec, wF));

    const hum::Detection det = hum::detect(rec, wE, kR);
    const hum::Detection dK = hum::detect(rec, wK, kR), dF = hum::detect(rec, wF, kR);
    auto detTxt = [](const hum::Detection& x) {
        char b[48];
        if (x.mainsHz == 0) std::snprintf(b, sizeof(b), "nincs");
        else std::snprintf(b, sizeof(b), "%d Hz (+%.0f dB)", x.mainsHz, x.lineDb);
        return std::string(b);
    };
    std::printf("     brumm észlelés (vonal >= %.0f dB a környezete fölött): E %s, K %s, F %s\n", hum::kDetectMinDb,
                detTxt(det).c_str(), detTxt(dK).c_str(), detTxt(dF).c_str());
    if (det.mainsHz == 0) {
        std::printf("     a mérés szerint nincs brumm (az E ablak dönt): a kivonást nem ajánlaná fel\n");
    } else {
        const hum::Fit a = hum::fit(rec, kR, { wE, wK }, det), b = hum::fit(rec, kR, { wK, wF }, det);
        printFit("bal szakasz (E+K)", a);
        printFit("jobb szakasz (K+F)", b);
        std::printf("     a mérés döntése: %s\n", (a.rejected || b.rejected)
                                                     ? "a brummot jelzi, de nem vonja ki (a kapu elvetette)"
                                                     : "a brummot jelzi, és kérésre kivonja; a hatás mérőjel nélkül nem becsülhető");
    }
    // A munkamenet vége: mérőjel nélkül a kiértékelés hibával zárul (ez várt)
    std::string code = "nincs válasz 60 s alatt";
    const auto p = endMsg.find("\"error\":\"");
    if (p != std::string::npos) code = endMsg.substr(p + 9, endMsg.find('"', p + 9) - p - 9);
    else if (endMsg.find("measurement_result") != std::string::npos) code = "eredmény (váratlan: néma lejátszás mellett)";
    std::printf("     a munkamenet vége: %s (mérőjel nélkül ez várt)\n", code.c_str());

    CHECK(played, "a munkamenet a (néma) lejátszásig eljutott");
    CHECK(rec.size() > static_cast<size_t>(5 * kR), "a mérés felvevője vett fel (%.1f s)", static_cast<double>(rec.size()) / R);
    CHECK(sh.raw.state != MicRawState::NotApplicable, "a RAW-állapot ki van töltve (%s)", micRawStateName(sh.raw.state));
    return g_fail ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    double seconds = 3.0;
    int devIndex = -1;
    bool listOnly = false;
    bool measureMode = false;   // L4
    std::string wantName;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc) seconds = std::atof(argv[++i]);
        else if (a == "--device" && i + 1 < argc) devIndex = std::atoi(argv[++i]);
        else if (a == "--list") listOnly = true;
        else if (a == "--measure-path") measureMode = true;
        else if (a == "--name" && i + 1 < argc) wantName = argv[++i];
        else {
            std::printf("Ismeretlen kapcsoló: %s\nHasználat: test_mic_raw [--seconds 3] [--device N] [--list]\n"
                        "           test_mic_raw --measure-path --name \"<névrészlet>\"\n", a.c_str());
            return 2;
        }
    }
    seconds = std::clamp(seconds, 1.0, 10.0);

    std::printf("[1] S3 / L0–L1 – néma mikrofonpróba (csak felvevőeszköz; hangot nem ad ki, fájlt nem ment)\n");
    ComScope com;
    Com<IMMDeviceEnumerator> en;
    const HRESULT hr = CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                        reinterpret_cast<void**>(en.put()));
    CHECK(SUCCEEDED(hr), "eszközfelsoroló létrejön (0x%08lX)", static_cast<unsigned long>(hr));
    if (FAILED(hr)) { std::printf("\nSIKERTELEN (%d hiba)\n", g_fail); return 1; }

    const auto devs = listCaptureDevices(en.p);
    std::printf("\n[2] Aktív felvevőeszközök: %zu\n", devs.size());
    for (size_t i = 0; i < devs.size(); ++i) {
        Com<IMMDevice> dev;
        wr::Reported rep = wr::Reported::Unknown;
        if (SUCCEEDED(en->GetDevice(devs[i].id.c_str(), dev.put()))) rep = wr::rawSupportReported(dev.p);
        const auto fx = wr::captureFxInfo(devs[i].id);
        if (measureMode) {   // L4: egy sor eszközönként, hogy a kiírás egy képernyőn elférjen
            std::printf("  #%zu %s%s; RAW bejelentve: %s, hangjavítások: %s\n", i, devs[i].name.c_str(),
                        devs[i].isDefault ? " [alapértelmezett]" : "", wr::reportedName(rep), micFxName(classifyCaptureFx(fx).fx));
            continue;
        }
        std::printf("  #%zu %s%s\n", i, devs[i].name.c_str(), devs[i].isDefault ? " [alapértelmezett]" : "");
        std::printf("     RAW bejelentve: %s\n", wr::reportedName(rep));
        if (fx.keyMissing) std::printf("     hangjavítások: nincs FxProperties kulcs (nincs effektus-beállítás)\n");
        else if (!fx.keyReadable) std::printf("     hangjavítások: a kulcs nem olvasható (ismeretlen)\n");
        else {
            std::printf("     hangjavítások: %s\n", fx.disableSysFx < 0 ? "nincs Disable_SysFx érték (bekapcsolva)"
                                                  : fx.disableSysFx == 0 ? "bekapcsolva (Disable_SysFx = 0)"
                                                                         : "kikapcsolva (Disable_SysFx != 0)");
            for (const auto& c : fx.apoClasses) std::printf("       APO: %s\n", c.c_str());
            if (fx.apoClasses.empty()) std::printf("       (nincs APO a láncban)\n");
        }
        const MicFxResult cl = classifyCaptureFx(fx);
        std::printf("     besorolás: fx=%s%s, gyártói APO: %d\n", micFxName(cl.fx), cl.eqApo ? ", Equalizer APO a láncban" : "",
                    cl.vendorApos);
    }

    {
        Com<IMMDevice> bad;
        const HRESULT h = en->GetDevice(L"nincs-ilyen-eszkoz", bad.put());
        CHECK(FAILED(h), "nem létező eszköz elutasítva (0x%08lX)", static_cast<unsigned long>(h));
    }

    if (measureMode && !devs.empty()) {
        const int rc = measurePath(en.p, devs, wantName);
        if (rc == 2) return 2;
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (listOnly || devs.empty()) {
        if (devs.empty()) std::printf("\n     (nincs felvevőeszköz ezen a gépen: a felvétel itt nem próbálható)\n");
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }

    size_t pick = 0;
    if (devIndex >= 0 && static_cast<size_t>(devIndex) < devs.size()) pick = static_cast<size_t>(devIndex);
    else for (size_t i = 0; i < devs.size(); ++i) if (devs[i].isDefault) pick = i;
    std::printf("\n[3] Felvétel: #%zu %s, módonként %.1f s\n", pick, devs[pick].name.c_str(), seconds);

    const CaptureResult a = capture(en.p, devs[pick].id, Mode::Normal, seconds);
    report(a, Mode::Normal);
    const CaptureResult b = capture(en.p, devs[pick].id, Mode::Raw, seconds);
    report(b, Mode::Raw);
    if (SUCCEEDED(b.hrRaw) && FAILED(b.hrInit)) {
        const CaptureResult c = capture(en.p, devs[pick].id, Mode::RawMixFormat, seconds);
        report(c, Mode::RawMixFormat);
    }

    // d) A mérés valódi felvevője (L1): RAW-kérés, visszalépés, állapot és naplósor – ahogy a motor használja
    std::printf("\n   d) a mérés felvevője (WasapiMicCapture, L1)\n");
    std::vector<float> dRec;
    MicRawInfo dInfo;
    bool dOk = false;
    {
        WasapiMicCapture mc;
        std::string err;
        std::fflush(stdout);
        if (mc.start(utf8(devs[pick].id.c_str()), kRate, seconds + 1.0, err)) {
            Sleep(static_cast<DWORD>(seconds * 1000.0));
            dRec = mc.stop();
            dOk = !dRec.empty();
        } else {
            std::printf("     indítás: nem sikerült (%s)\n", err.c_str());
        }
        dInfo = mc.rawInfo();
    }
    std::printf("     rawInfo: %s\n", formatMicRawLog(dInfo).c_str());
    if (dOk) {
        std::printf("     felvétel: %.2f s\n", static_cast<double>(dRec.size()) / kRate);
        zeroReport(dRec, kRate);
        analyze(dRec, kRate);
    }
    CHECK(dInfo.state != MicRawState::NotApplicable || !dOk, "a mérés felvevője kitölti a RAW-állapotot (%s)",
          micRawStateName(dInfo.state));
    CHECK(!dOk || dInfo.state != MicRawState::Active || b.ok, "RAW-állapot egyezik a közvetlen próbával (d: %s, b: %s)",
          micRawStateName(dInfo.state), b.ok ? "működik" : "nem");

    std::printf("\n[4] Összegzés\n");
    const bool rawOk = b.ok;
    std::printf("     RAW + AUTOCONVERTPCM: %s\n",
                rawOk ? "működik" : FAILED(b.hrRaw) ? "a RAW-kérést az eszköz elutasította" : "a RAW-folyam nem indult");
    if (a.ok && b.ok) {
        auto rmsDb = [](const std::vector<float>& v) {
            double s = 0.0, m = 0.0;
            for (float f : v) m += f;
            m /= static_cast<double>(v.size());
            for (float f : v) s += (f - m) * (f - m);
            return dbOf(std::sqrt(s / static_cast<double>(v.size())));
        };
        std::printf("     RMS-különbség (RAW − mai mód): %+.1f dB (a szobazaj változhat a két felvétel között)\n",
                    rmsDb(b.samples) - rmsDb(a.samples));
    }
    CHECK(true, "a próba lefutott (a felvétel eredménye tájékoztató, nem teszthiba)");
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
