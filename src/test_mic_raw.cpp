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

}  // namespace

int main(int argc, char** argv) {
    double seconds = 3.0;
    int devIndex = -1;
    bool listOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc) seconds = std::atof(argv[++i]);
        else if (a == "--device" && i + 1 < argc) devIndex = std::atoi(argv[++i]);
        else if (a == "--list") listOnly = true;
        else { std::printf("Ismeretlen kapcsoló: %s\nHasználat: test_mic_raw [--seconds 3] [--device N] [--list]\n", a.c_str()); return 2; }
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
