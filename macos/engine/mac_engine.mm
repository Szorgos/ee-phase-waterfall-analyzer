/**
 * @file mac_engine.mm
 * @brief Aqulify motor macOS-re: Core Audio Tap vagy BlackHole forrás, privát aggregált eszköz, AetherChain.
 *
 * Minden vezérlő művelet (indítás, leállítás, újraépítés, eszközváltás) a motor saját soros dispatch
 * sorában fut; a Core Audio értesítései is ide érkeznek. A valós idejű IOProc nem foglal memóriát és nem zárol.
 */
#import <AppKit/NSRunningApplication.h>
#import <Foundation/Foundation.h>
#import <CoreAudio/CoreAudio.h>
#if __has_include(<CoreAudio/AudioHardwareTapping.h>)
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#define AQ_HAVE_TAP_SDK 1
#else
#define AQ_HAVE_TAP_SDK 0
#endif

#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <ctime>
#include <cmath>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

#include "crossover_guard.hpp"
#include "live_quality.hpp"
#include "mac_engine.hpp"
#include "multi_output.hpp"
#include "queue_watch.hpp"
#include "tcc_access.hpp"
#include "upsample_engine.hpp"

namespace ee_analyzer::mac {

namespace {

constexpr UInt32 kMaxFrames = 16384;   // ennél nagyobb IO puffer esetén darabokban dolgozunk
const AudioObjectPropertySelector kSystemSelectors[] = { kAudioHardwarePropertyDefaultOutputDevice, kAudioHardwarePropertyDevices };

// ---------------------------------------------------------------- Core Audio segédek

std::string toStd(CFStringRef s) {
    if (!s) return {};
    char buf[512];
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) return buf;
    return {};
}

AudioObjectPropertyAddress addr(AudioObjectPropertySelector sel, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return AudioObjectPropertyAddress{ sel, scope, kAudioObjectPropertyElementMain };
}

std::vector<AudioObjectID> allDevices() {
    const auto a = addr(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr) return {};
    std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, ids.data()) != noErr) return {};
    ids.resize(size / sizeof(AudioObjectID));
    return ids;
}

std::string stringProp(AudioObjectID obj, AudioObjectPropertySelector sel) {
    const auto a = addr(sel);
    CFStringRef s = nullptr;
    UInt32 size = sizeof(s);
    if (AudioObjectGetPropertyData(obj, &a, 0, nullptr, &size, &s) != noErr || !s) return {};
    std::string out = toStd(s);
    CFRelease(s);
    return out;
}

std::string deviceUid(AudioObjectID dev) { return stringProp(dev, kAudioDevicePropertyDeviceUID); }
std::string deviceName(AudioObjectID dev) { return stringProp(dev, kAudioObjectPropertyName); }

UInt32 channelCount(AudioObjectID dev, AudioObjectPropertyScope scope) {
    const auto a = addr(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size == 0) return 0;
    std::vector<uint8_t> buf(size);
    auto* list = reinterpret_cast<AudioBufferList*>(buf.data());
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, list) != noErr) return 0;
    UInt32 n = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) n += list->mBuffers[i].mNumberChannels;
    return n;
}

template <typename T>
bool getProp(AudioObjectID obj, AudioObjectPropertySelector sel, T& out, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    const auto a = addr(sel, scope);
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(obj, &a, 0, nullptr, &size, &out) == noErr;
}

/** A Core Audio eszköz által támogatott szabványos mintavételi frekvenciák lekérdezése. */
std::vector<uint32_t> availableSampleRates(AudioObjectID dev) {
    static constexpr uint32_t kStdRates[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000, 705600, 768000 };
    std::vector<uint32_t> out;
    const auto a = addr(kAudioDevicePropertyAvailableNominalSampleRates);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size < sizeof(AudioValueRange)) return out;
    std::vector<AudioValueRange> ranges(size / sizeof(AudioValueRange));
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, ranges.data()) != noErr) return out;
    ranges.resize(size / sizeof(AudioValueRange));
    for (uint32_t r : kStdRates) {
        for (const auto& rg : ranges) {
            if (static_cast<double>(r) >= rg.mMinimum - 1.0 && static_cast<double>(r) <= rg.mMaximum + 1.0) {
                out.push_back(r);
                break;
            }
        }
    }
    return out;
}

/** Az alvás idejét nem számoló óra (a motor sorának beragadásához). */
int64_t awakeNs() { return static_cast<int64_t>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }

bool setNominalSampleRate(AudioObjectID dev, uint32_t rate) {
    Float64 target = static_cast<Float64>(rate);
    const auto a = addr(kAudioDevicePropertyNominalSampleRate);
    return AudioObjectSetPropertyData(dev, &a, 0, nullptr, sizeof(target), &target) == noErr;
}

AudioObjectID defaultOutputDevice() {
    AudioObjectID dev = kAudioObjectUnknown;
    getProp(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, dev);
    return dev;
}

bool setDefaultOutputDevice(AudioObjectID dev) {
    const auto a = addr(kAudioHardwarePropertyDefaultOutputDevice);
    return AudioObjectSetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, sizeof(dev), &dev) == noErr;
}

bool isBlackHole(AudioObjectID dev) {
    return deviceUid(dev).find("BlackHole") != std::string::npos || deviceName(dev).find("BlackHole") != std::string::npos;
}

bool isUsableOutput(AudioObjectID dev) {
    UInt32 transport = 0, hidden = 0;
    getProp(dev, kAudioDevicePropertyTransportType, transport);
    getProp(dev, kAudioDevicePropertyIsHidden, hidden);
    return transport != kAudioDeviceTransportTypeAggregate && hidden == 0 &&
           channelCount(dev, kAudioObjectPropertyScopeOutput) > 0 && !isBlackHole(dev);
}

/** A kimeneti eszköz fajtája a csatlakozás szerint (a Linux motor sinkKind kulcsaival egyezően). */
std::string deviceKind(AudioObjectID dev) {
    UInt32 transport = 0;
    getProp(dev, kAudioDevicePropertyTransportType, transport);
    switch (transport) {
    case kAudioDeviceTransportTypeUSB: return "usb";
    case kAudioDeviceTransportTypeHDMI:
    case kAudioDeviceTransportTypeDisplayPort: return "hdmi";
    case kAudioDeviceTransportTypeBluetooth:
    case kAudioDeviceTransportTypeBluetoothLE: return "bluetooth";
    default: return ""; // beépített (hangszóró vagy fejhallgató-kimenet: a név mondja meg), Thunderbolt, PCI…
    }
}

AudioObjectID findBlackHole() {
    // A 2 csatornás BlackHole az elsődleges (a rendszer kimenete erre áll); más változat is jó
    AudioObjectID any = kAudioObjectUnknown;
    for (AudioObjectID d : allDevices()) {
        if (!isBlackHole(d) || channelCount(d, kAudioObjectPropertyScopeInput) < 2) continue;
        if (deviceName(d).find("2ch") != std::string::npos) return d;
        if (any == kAudioObjectUnknown) any = d;
    }
    return any;
}

AudioObjectID deviceForUid(const std::string& uid) {
    if (uid.empty()) return kAudioObjectUnknown;
    for (AudioObjectID d : allDevices())
        if (deviceUid(d) == uid) return d;
    return kAudioObjectUnknown;
}

/** A kimeneti eszköz sztereó csatornái (0-tól számozva; Audio MIDI Setup → Hangszórók beállítása). */
void preferredStereo(AudioObjectID dev, UInt32& left, UInt32& right) {
    UInt32 ch[2] = { 1, 2 };
    const auto a = addr(kAudioDevicePropertyPreferredChannelsForStereo, kAudioObjectPropertyScopeOutput);
    UInt32 size = sizeof(ch);
    AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, ch);
    left = ch[0] > 0 ? ch[0] - 1 : 0;
    right = ch[1] > 0 ? ch[1] - 1 : 1;
}

bool tapApiAvailable() {
#if AQ_HAVE_TAP_SDK
    if (@available(macOS 14.2, *)) return true;
#endif
    return false;
}

} // namespace

// ======================================================================== Impl

struct Engine::Impl {
    Engine* owner = nullptr;
    dispatch_queue_t queue = nullptr;

    AudioObjectID tapId = kAudioObjectUnknown;
    AudioObjectID aggId = kAudioObjectUnknown;
    AudioDeviceIOProcID procId = nullptr;
    AudioObjectID outputDev = kAudioObjectUnknown;
    AudioObjectID sourceDev = kAudioObjectUnknown;   // BlackHole módban
    // A motor sora írja; kilépéskor, beragadt sornál a stop() segédszála is olvassa
    std::atomic<AudioObjectID> restoreDefault{ kAudioObjectUnknown };
    std::atomic<bool> weSetDefault{ false };
    aq::wd::QueueWatch watch{ "mac-engine", &awakeNs };   // a motor sora hol tart (őrszem)

    // vezérlés (csak a sorban)
    std::string selectedUid;
    bool tapDenied = false;
    bool waitingForPermission = false;
    bool started = false;

    // a felületnek (bármely szálról)
    mutable std::mutex infoMutex;
    std::string activeUid, activeName, sourceName, selectedUidCopy;
    std::string liveUpsReason = "off";

    // Saját motoros (libsoxr / Aqulify FFT64) rendszerhang-felmintavételezés
    livebridge::LiveUpsampleBridge liveBridge;
    audioopt::AudioOptions liveSavedOpts;                      // a beállított hangopciók (csak a sorban)
    audioopt::AudioOptions liveOpts;                           // a híd hatásos hangopciói (csak a sorban; liveq::liveUpsampleOptions)
    int32_t liveQualityTier = liveq::kTierNone;                // csak a sorban
    std::atomic<int32_t> liveQualityTierSet{liveq::kTierNone}; // az utoljára kért (az ismételt kérés kiszűréséhez)
    std::atomic<bool> liveUpsActive{false};
    AudioObjectID capAggId = kAudioObjectUnknown;              // Tap-only aggregált eszköz vagy BlackHole
    bool capIsAggregate = false;
    AudioDeviceIOProcID capProcId = nullptr;
    std::atomic<int64_t> capLastNs{0};                          // az utolsó rögzítő visszahívás ideje (a két IOProc között)
    std::vector<float> capInterleaved, playInterleaved;        // előre allokált RT pufferek (kMaxFrames * 2)

    // valós idejű állapot (csak az IOProc)
    UInt32 inputSkip = 0, outLeft = 0, outRight = 1;
    uint32_t appliedSeq = 0;
    std::vector<float> L, R;

    // Több kimenet: a DSP (az 1. kimenet a fő lánc), a beállítás átadása, és a 2–4. kimenet eszközei az aggregált
    // eszközben (kimeneti csatornájuk az aggregált eszköz kimenetei között; ~0u: nincs az eszközben)
    multiout::MultiOutputEngine multi;
    multiout::SeqBox<multiout::MultiConfig> multiCfg;
    uint32_t appliedMultiSeq = 0;
    bool multiOn = false;                                      // csak az IOProc
    bool crossoverOn = false;                                  // csak az IOProc
    xguard::ChannelLayoutGuard layoutGuard;                    // az IOProc; a rebuild() álló IO mellett nullázza
    std::array<std::string, 3> zoneUids{};                     // a sorban
    // Hangszóróvédelem élő keresztváltónál (crossover_guard.hpp; a sorban): a fő kimenet az eszközéhez kötött, és amíg a
    // motor nem szól (hiányzó eszköz, újraépítés), egy külön tap némítja a gép hangját, hogy ne szóljon teljes sávban
    bool crossoverLocked = false;
    std::string lockedUid;                                     // kijelölés nélkül az első indulásnál rögzített fő eszköz
    AudioObjectID holdTap = kAudioObjectUnknown;
    std::array<std::atomic<UInt32>, 3> zoneLeft{}, zoneRight{};  // az IOProc olvassa
    std::array<std::atomic<bool>, 3> zoneActive{};
    std::vector<float> inL, inR;
    std::array<std::vector<float>, 3> zL, zR;

    AudioObjectPropertyListenerBlock systemListener = nil;
    std::string lastSignature;
    AudioObjectPropertyListenerBlock rateListener = nil;
    // Forrásráta-követés (BlackHole-forrásnál): ha a lejátszó (pl. a TIDAL kizárólagos módja) a BlackHole rátáját a szám
    // rátájára állítja, a híd az új rátával épül újra. capRateSeen: a BlackHole rátája a legutóbbi felépítés végén.
    AudioObjectPropertyListenerBlock capRateListener = nil;
    AudioObjectID capRateObj = kAudioObjectUnknown;
    uint32_t capRateSeen = 0;
    // Túlterhelés-figyelő (1m): a Core Audio túlterhelés-jelzése az aggregált eszközön (T3), és az IOProc szála a
    // CPU-idő méréséhez (ha a Core Audio új szálon hívja, a mérő új alapot vesz; csak az IOProc írja és olvassa)
    AudioObjectPropertyListenerBlock overloadListener = nil;
    pthread_t rtCpuThread{};
    bool rtCpuThreadSet = false;
    UInt32 defaultFrames = 0;   // az aggregált eszköz saját IO-puffere létrehozáskor (az „automatikus” érték)

    // Indítás-felügyelet (hibajelentés #116): hívja-e a Core Audio az IOProc-ot (tapnél az indulás után is). Csak a sorban.
    aq::iostart::Guard ioGuard;
    bool silenceLogged = false;       // a csendről szóló naplósor felépítésenként egyszer
    uint64_t buildGen = 0;            // minden rebuild() növeli: a késleltetett ellenőrzés a régi felépítésnél nem lép
    int tapOwnExcluded = -1;          // a legutóbbi tapnél a saját folyamat kizárása sikerült-e (1/0, -1: nem volt tap)
    // A késleltetett blokkok (dispatch_after) ezzel látják, hogy az Impl még él (a ~Engine a sorban hamisra állítja)
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    mutable std::mutex diagMutex;
    aq::iostart::OutputDiag diag;     // pillanatkép az állapotfájlnak (diagMutex)

    void setInfo(const std::string& uid, const std::string& name, const std::string& src) {
        std::lock_guard<std::mutex> lk(infoMutex);
        activeUid = uid;
        activeName = name;
        sourceName = src;
        selectedUidCopy = selectedUid;
    }

    // ------------------------------------------------------------ IOProc

    static OSStatus capIoProc(AudioObjectID, const AudioTimeStamp*, const AudioBufferList* in, const AudioTimeStamp*,
                              AudioBufferList*, const AudioTimeStamp*, void* ctx) {
        static_cast<Impl*>(ctx)->processCapture(in);
        return noErr;
    }

    /** Szétválasztott felmintavételezés: a forrás (Tap / BlackHole) sztereó mintáinak átadása a hídnak (0 allokáció). */
    void processCapture(const AudioBufferList* in) {
        if (!in || in->mNumberBuffers == 0 || !liveUpsActive.load(std::memory_order_acquire)) return;
        const UInt32 ch0 = std::max<UInt32>(1, in->mBuffers[0].mNumberChannels);
        const UInt32 frames = in->mBuffers[0].mDataByteSize / (sizeof(float) * ch0);
        if (frames == 0) return;
        capLastNs.store(aq::wd::nowNs(), std::memory_order_relaxed);

        for (UInt32 off = 0; off < frames; off += kMaxFrames) {
            const UInt32 n = std::min(kMaxFrames, frames - off);
            float* dst = capInterleaved.data();
            bool haveL = false, haveR = false;
            UInt32 base = 0;
            for (UInt32 b = 0; b < in->mNumberBuffers && !(haveL && haveR); ++b) {
                const AudioBuffer& buf = in->mBuffers[b];
                const UInt32 nch = std::max<UInt32>(1, buf.mNumberChannels);
                const float* data = static_cast<const float*>(buf.mData);
                const UInt32 avail = buf.mDataByteSize / (sizeof(float) * nch);
                for (UInt32 c = 0; c < nch; ++c) {
                    const UInt32 g = base + c;
                    if (g == 0) {
                        for (UInt32 i = 0; i < n; ++i)
                            dst[i * 2] = (data && off + i < avail) ? data[(off + i) * nch + c] : 0.0f;
                        haveL = true;
                    } else if (g == 1) {
                        for (UInt32 i = 0; i < n; ++i)
                            dst[i * 2 + 1] = (data && off + i < avail) ? data[(off + i) * nch + c] : 0.0f;
                        haveR = true;
                    }
                }
                base += nch;
            }
            if (!haveL) {
                for (UInt32 i = 0; i < n; ++i) dst[i * 2] = 0.0f;
            }
            if (!haveR) {
                for (UInt32 i = 0; i < n; ++i) dst[i * 2 + 1] = dst[i * 2];
            }
            liveBridge.pushInput(dst, n);
        }
    }

    static OSStatus ioProc(AudioObjectID, const AudioTimeStamp*, const AudioBufferList* in, const AudioTimeStamp*,
                           AudioBufferList* out, const AudioTimeStamp*, void* ctx) {
        static_cast<Impl*>(ctx)->process(in, out);
        return noErr;
    }

    void process(const AudioBufferList* in, AudioBufferList* out) {
        // Őrszem: atomikus időbélyeg és címke (szövegliterál), valamint a hívásszám; foglalás és zár nélkül
        owner->outputHeartbeat_.beat("mac-output: IOProc");
        owner->ioCalls_.fetch_add(1, std::memory_order_relaxed);
        if (!out || out->mNumberBuffers == 0) return;
        struct timespec t0;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        const UInt32 ch0 = std::max<UInt32>(1, out->mBuffers[0].mNumberChannels);
        UInt32 frames = out->mBuffers[0].mDataByteSize / (sizeof(float) * ch0);
        for (UInt32 b = 0; b < out->mNumberBuffers; ++b) std::memset(out->mBuffers[b].mData, 0, out->mBuffers[b].mDataByteSize);
        if (frames == 0) return;

        // új beállítások a felületről (nem blokkoló seqlock)
        const uint32_t seq = owner->params.currentSeq();
        if (seq != appliedSeq) {
            ParamData pd;
            uint32_t readSeq = 0;
            if (owner->params.tryRead(pd, readSeq)) {
                owner->chain.applyParamsRT(pd);
                appliedSeq = readSeq;
            }
        }

        const uint32_t mseq = multiCfg.currentSeq();
        if (mseq != appliedMultiSeq) {
            multiout::MultiConfig mc;
            uint32_t readSeq = 0;
            if (multiCfg.tryRead(mc, readSeq)) {
                multi.applyConfigRT(mc);
                multiOn = mc.enabled;
                crossoverOn = xguard::crossoverLive(mc);
                appliedMultiSeq = readSeq;
            }
        }

        // Hangszóróvédelem: kiesett hangkártyánál a csatornák elcsúsznak; az újraépítésig néma (a puffer már nullázott)
        UInt32 outChannels = 0;
        for (UInt32 b = 0; b < out->mNumberBuffers; ++b) outChannels += out->mBuffers[b].mNumberChannels;
        if (layoutGuard.shrunk(outChannels) && crossoverOn) return;

        const bool liveUps = liveUpsActive.load(std::memory_order_acquire);
        // Csend után a híd teljes tartalékkal induljon újra (különben üres pufferrel futna tovább: recsegés)
        if (liveUps) liveBridge.reprimeIfInputIdle(aq::wd::nowNs() - capLastNs.load(std::memory_order_relaxed));
        const bool bridgeModified = liveUps && (liveBridge.srcRate() != liveBridge.dstRate());
        owner->chain.setInputModified(bridgeModified);
        if (multiOn) multi.setInputModified(bridgeModified);
        for (UInt32 off = 0; off < frames; off += kMaxFrames) {
            const UInt32 n = std::min(kMaxFrames, frames - off);
            if (liveUps) {
                liveBridge.pullOutput(playInterleaved.data(), n);
                float* l = L.data();
                float* r = R.data();
                const float* src = playInterleaved.data();
                for (UInt32 i = 0; i < n; ++i) {
                    l[i] = src[i * 2];
                    r[i] = src[i * 2 + 1];
                }
            } else {
                readSource(in, off, n);
            }
            if (multiOn) {
                std::memcpy(inL.data(), L.data(), n * sizeof(float));
                std::memcpy(inR.data(), R.data(), n * sizeof(float));
                float* oL[multiout::kMaxOutputs] = { L.data(), zL[0].data(), zL[1].data(), zL[2].data() };
                float* oR[multiout::kMaxOutputs] = { R.data(), zR[0].data(), zR[1].data(), zR[2].data() };
                multi.process(inL.data(), inR.data(), oL, oR, n);
            } else {
                owner->chain.process(L.data(), R.data(), n);
            }
            owner->visualizerTap.write(L.data(), R.data(), n);
            writeOutput(out, off, n);
            if (multiOn) {
                const int nOut = multi.config().numOutputs;
                for (int k = 1; k < nOut; ++k)
                    if (zoneActive[k - 1].load(std::memory_order_relaxed))
                        writeChannels(out, off, n, zoneLeft[k - 1].load(std::memory_order_relaxed),
                                      zoneRight[k - 1].load(std::memory_order_relaxed), zL[k - 1].data(), zR[k - 1].data());
            }
        }
        noteLoad(t0, frames);
    }

    /** A feldolgozás terhelése: az eltelt idő a puffer idejéhez képest (valós idejű szál, foglalás nélkül). */
    void noteLoad(const struct timespec& t0, UInt32 frames) {
        struct timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const double dt = static_cast<double>(t1.tv_sec - t0.tv_sec) + 1e-9 * static_cast<double>(t1.tv_nsec - t0.tv_nsec);
        const uint32_t sr = owner->sampleRate_.load(std::memory_order_relaxed);
        if (frames == 0 || sr == 0) return;
        const float load = static_cast<float>(dt * sr / frames);
        const float avg = owner->loadAvg_.load(std::memory_order_relaxed);
        owner->loadAvg_.store(avg + 0.05f * (load - avg), std::memory_order_relaxed);
        if (load > owner->loadPeak_.load(std::memory_order_relaxed)) owner->loadPeak_.store(load, std::memory_order_relaxed);
        if (load > 1.0f) {
            owner->overruns_.fetch_add(1, std::memory_order_relaxed);
            owner->lateAudioPeriods_.add(1);   // T3 (túlterhelés-figyelő, 1m): halmozott, az olvasás nem nulláz
        }
        // Hangszál CPU-idő (1m): egyetlen clock_gettime(CLOCK_THREAD_CPUTIME_ID) a visszahívás végén (J1; foglalás és
        // zár nélkül). Ha a Core Audio új szálon hívja az IOProc-ot (újraépítés), prime() új alapot vesz, a halmozott
        // számlálók megmaradnak.
        const pthread_t cur = pthread_self();
        if (!rtCpuThreadSet || !pthread_equal(cur, rtCpuThread)) {
            rtCpuThread = cur;
            rtCpuThreadSet = true;
            owner->rtCpuMeter_.prime();
        } else {
            owner->rtCpuMeter_.markStepFrames(frames, sr);
        }
    }

    /** Az aggregált eszköz IO-puffere a kért méretre (az eszköz tartományában); 0: marad a rendszer alapértéke. */
    void applyBufferFrames() {
        if (aggId == kAudioObjectUnknown) return;
        UInt32 want = owner->wantFrames_.load();
        if (want == 0) want = defaultFrames ? defaultFrames : 0;
        if (want > 0) {
            AudioValueRange range{ 0, 0 };
            if (getProp(aggId, kAudioDevicePropertyBufferFrameSizeRange, range) && range.mMaximum >= range.mMinimum && range.mMaximum > 0)
                want = static_cast<UInt32>(std::clamp<double>(want, range.mMinimum, range.mMaximum));
            const auto a = addr(kAudioDevicePropertyBufferFrameSize);
            AudioObjectSetPropertyData(aggId, &a, 0, nullptr, sizeof(want), &want);
        }
        UInt32 now = 0;
        if (getProp(aggId, kAudioDevicePropertyBufferFrameSize, now)) owner->ioFrames_ = now;
    }

    /** Sztereó jel az aggregált eszköz két kimeneti csatornájára (a 2–4. kimenet eszközéé). */
    static void writeChannels(AudioBufferList* out, UInt32 off, UInt32 n, UInt32 left, UInt32 right, const float* l, const float* r) {
        UInt32 base = 0;
        for (UInt32 b = 0; b < out->mNumberBuffers; ++b) {
            AudioBuffer& buf = out->mBuffers[b];
            const UInt32 nch = std::max<UInt32>(1, buf.mNumberChannels);
            float* data = static_cast<float*>(buf.mData);
            const UInt32 avail = buf.mDataByteSize / (sizeof(float) * nch);
            for (UInt32 c = 0; c < nch && data; ++c) {
                const UInt32 g = base + c;
                const float* src = g == left ? l : g == right ? r : nullptr;
                if (!src) continue;
                if (left == right) {
                    for (UInt32 i = 0; i < n && off + i < avail; ++i) data[(off + i) * nch + c] = 0.5f * (l[i] + r[i]);
                } else {
                    for (UInt32 i = 0; i < n && off + i < avail; ++i) data[(off + i) * nch + c] = src[i];
                }
            }
            base += nch;
        }
    }

    /** A forrás két csatornája (az aggregált eszköz bemenetei közül a kimeneti eszközé után). */
    void readSource(const AudioBufferList* in, UInt32 off, UInt32 n) {
        float* l = L.data();
        float* r = R.data();
        bool haveL = false, haveR = false;
        if (in) {
            UInt32 base = 0;
            for (UInt32 b = 0; b < in->mNumberBuffers && !(haveL && haveR); ++b) {
                const AudioBuffer& buf = in->mBuffers[b];
                const UInt32 nch = std::max<UInt32>(1, buf.mNumberChannels);
                const float* data = static_cast<const float*>(buf.mData);
                const UInt32 avail = buf.mDataByteSize / (sizeof(float) * nch);
                for (UInt32 c = 0; c < nch; ++c) {
                    const UInt32 g = base + c;
                    float* dst = g == inputSkip ? l : g == inputSkip + 1 ? r : nullptr;
                    if (!dst) continue;
                    for (UInt32 i = 0; i < n; ++i) dst[i] = (data && off + i < avail) ? data[(off + i) * nch + c] : 0.0f;
                    (dst == l ? haveL : haveR) = true;
                }
                base += nch;
            }
        }
        if (!haveL) std::memset(l, 0, n * sizeof(float));
        if (!haveR) std::memcpy(r, l, n * sizeof(float));   // monó forrás: mindkét csatornára
    }

    /** A feldolgozott jel a kimeneti eszköz sztereó csatornáira (a többi csatorna csend marad). */
    void writeOutput(AudioBufferList* out, UInt32 off, UInt32 n) {
        UInt32 base = 0;
        for (UInt32 b = 0; b < out->mNumberBuffers; ++b) {
            AudioBuffer& buf = out->mBuffers[b];
            const UInt32 nch = std::max<UInt32>(1, buf.mNumberChannels);
            float* data = static_cast<float*>(buf.mData);
            const UInt32 avail = buf.mDataByteSize / (sizeof(float) * nch);
            for (UInt32 c = 0; c < nch && data; ++c) {
                const UInt32 g = base + c;
                const float* src = g == outLeft ? L.data() : g == outRight ? R.data() : nullptr;
                if (!src) continue;
                if (outLeft == outRight) {   // monó kimenet
                    for (UInt32 i = 0; i < n && off + i < avail; ++i) data[(off + i) * nch + c] = 0.5f * (L[i] + R[i]);
                } else {
                    for (UInt32 i = 0; i < n && off + i < avail; ++i) data[(off + i) * nch + c] = src[i];
                }
            }
            base += nch;
        }
    }

    // ------------------------------------------------------------ felépítés (a sorban)

    void teardown() {
        watch.step("mac-engine: lebontás, IO leállítása");
        liveUpsActive.store(false, std::memory_order_release);
        if (capAggId != kAudioObjectUnknown && capProcId) {
            AudioDeviceStop(capAggId, capProcId);
            AudioDeviceDestroyIOProcID(capAggId, capProcId);
        }
        capProcId = nullptr;
        if (capIsAggregate && capAggId != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(capAggId);
        capAggId = kAudioObjectUnknown;
        capIsAggregate = false;

        if (aggId != kAudioObjectUnknown && procId) {
            AudioDeviceStop(aggId, procId);
            AudioDeviceDestroyIOProcID(aggId, procId);
        }
        procId = nullptr;
        watch.step("mac-engine: lebontás, figyelők");
        if (aggId != kAudioObjectUnknown && rateListener) {
            const auto a = addr(kAudioDevicePropertyNominalSampleRate);
            AudioObjectRemovePropertyListenerBlock(aggId, &a, queue, rateListener);
        }
        rateListener = nil;
        if (aggId != kAudioObjectUnknown && overloadListener) {
            const auto a = addr(kAudioDeviceProcessorOverload);
            AudioObjectRemovePropertyListenerBlock(aggId, &a, queue, overloadListener);
        }
        overloadListener = nil;
        if (capRateObj != kAudioObjectUnknown && capRateListener) {
            const auto a = addr(kAudioDevicePropertyNominalSampleRate);
            AudioObjectRemovePropertyListenerBlock(capRateObj, &a, queue, capRateListener);
        }
        capRateListener = nil;
        capRateObj = kAudioObjectUnknown;
        capRateSeen = 0;
        watch.step("mac-engine: lebontás, aggregált eszköz");
        if (aggId != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(aggId);
        aggId = kAudioObjectUnknown;
#if AQ_HAVE_TAP_SDK
        watch.step("mac-engine: lebontás, tap");
        if (tapId != kAudioObjectUnknown) {
            if (@available(macOS 14.2, *)) AudioHardwareDestroyProcessTap(tapId);
        }
#endif
        tapId = kAudioObjectUnknown;
        watch.step("mac-engine: lebontás, felmintavételező híd");
        liveBridge.stop();
        owner->processing_ = false;
        owner->ioExpected_ = false;
    }

    /** A kimenet: a választott eszköz, különben a rendszer alapértelmezettje, különben az első valódi kimenet. */
    AudioObjectID chooseOutput() const {
        if (crossoverLocked) return chooseLockedOutput();
        if (AudioObjectID d = deviceForUid(selectedUid); d != kAudioObjectUnknown && isUsableOutput(d)) return d;
        if (restoreDefault != kAudioObjectUnknown && isUsableOutput(restoreDefault) && owner->source_ == Source::BlackHole)
            return restoreDefault;
        if (AudioObjectID d = defaultOutputDevice(); d != kAudioObjectUnknown && isUsableOutput(d)) return d;
        for (AudioObjectID d : allDevices())
            if (isUsableOutput(d)) return d;
        return kAudioObjectUnknown;
    }

    /** A fő kimenet élő keresztváltónál: nincs átlépés másik hangkártyára (crossover_guard.hpp, mainOutput). */
    AudioObjectID chooseLockedOutput() const {
        std::vector<std::string> usable, zones;
        for (AudioObjectID d : allDevices())
            if (isUsableOutput(d)) usable.push_back(deviceUid(d));
        for (const auto& z : zoneUids)
            if (!z.empty()) zones.push_back(z);
        const bool viaBlackHole = owner->source_ == Source::BlackHole && restoreDefault != kAudioObjectUnknown;
        return deviceForUid(xguard::mainOutput(selectedUid.empty() ? lockedUid : selectedUid,
                                               deviceUid(viaBlackHole ? restoreDefault.load() : defaultOutputDevice()), usable, zones));
    }

    /** Eltűnt vagy visszatért-e a 2–4. kimenet valamelyik hangkártyája a felépítés óta. */
    bool zonesChanged() const {
        std::array<bool, 3> now{};
        for (const auto& z : zoneDevices(outputDev)) now[z.first] = true;
        for (int k = 0; k < 3; ++k)
            if (now[k] != zoneActive[k].load()) return true;
        return false;
    }

    /**
     * Némító tap: amíg él, a gép egyik programja sem szól (a saját lejátszó sem). Csak élő keresztváltónál, amíg a motor nem
     * dolgozza fel a hangot. Tap nélküli rendszeren a BlackHole-ra állított rendszerkimenet némít (routeToBlackHole).
     */
    void holdMute() {
#if AQ_HAVE_TAP_SDK
        if (holdTap != kAudioObjectUnknown || !tapApiAvailable() || tapDenied) return;
        if (@available(macOS 14.2, *)) {
            Class tapClass = NSClassFromString(@"CATapDescription");
            if (!tapClass) return;
            watch.step("mac-engine: némító tap létrehozása");
            CATapDescription* desc = [[tapClass alloc] initStereoGlobalTapButExcludeProcesses:@[]];
            desc.name = @"Aqulify némítás";
            desc.privateTap = YES;
            desc.muteBehavior = CATapMuted;   // akkor is néma, ha senki nem olvassa
            const OSStatus st = AudioHardwareCreateProcessTap(desc, &holdTap);
            if (st != noErr) {
                holdTap = kAudioObjectUnknown;
                std::cerr << "[Core Audio] Keresztváltó: a némító tap nem hozható létre (" << st << ").\n";
            }
        }
#endif
    }

    void releaseMute() {
#if AQ_HAVE_TAP_SDK
        if (holdTap != kAudioObjectUnknown) {
            watch.step("mac-engine: némító tap megszüntetése");
            if (@available(macOS 14.2, *)) AudioHardwareDestroyProcessTap(holdTap);
        }
#endif
        holdTap = kAudioObjectUnknown;
    }

    /** BlackHole-mód: a rendszer kimenete a BlackHole; output: a motor kimenete, ha a visszaállítandó eszköz nem ismert. */
    void routeToBlackHole(AudioObjectID blackHole, AudioObjectID output) {
        const AudioObjectID cur = defaultOutputDevice();
        // Az eltűnt, majd új azonosítóval visszatért fő kártya legyen a visszaállítandó eszköz
        if (crossoverLocked && weSetDefault && !isUsableOutput(restoreDefault)) restoreDefault = output;
        if (cur == blackHole) return;
        if (!weSetDefault) restoreDefault = cur != kAudioObjectUnknown && !isBlackHole(cur) ? cur : output;
        weSetDefault = setDefaultOutputDevice(blackHole) || weSetDefault;
    }

    bool createTap(std::string& tapUid) {
#if AQ_HAVE_TAP_SDK
        if (@available(macOS 14.2, *)) {
            AudioObjectID own = kAudioObjectUnknown;
            pid_t pid = getpid();
            const auto pa = addr(kAudioHardwarePropertyTranslatePIDToProcessObject);
            UInt32 psize = sizeof(own);
            AudioObjectGetPropertyData(kAudioObjectSystemObject, &pa, sizeof(pid), &pid, &psize, &own);
            NSArray<NSNumber*>* exclude = own != kAudioObjectUnknown ? @[ @(own) ] : @[];
            tapOwnExcluded = own != kAudioObjectUnknown ? 1 : 0;   // diagnosztika: sikerült-e a saját hangot kizárni
            // Az SDK a CATapDescription osztályt nem jelöli 14.2-esnek: a közvetlen hivatkozás erős kötést adna, és a
            // program macOS 14.2 előtt el sem indulna. Ezért név szerint, futásidőben kérjük el.
            Class tapClass = NSClassFromString(@"CATapDescription");
            if (!tapClass) return false;
            // Minden alkalmazás hangja, a saját kimenetünk nélkül (különben visszacsatolás lenne)
            CATapDescription* desc = [[tapClass alloc] initStereoGlobalTapButExcludeProcesses:exclude];
            desc.name = @"Aqulify";
            desc.privateTap = YES;
            // Az eredeti hang néma, amíg a motor olvassa; élő keresztváltónál akkor is, ha épp nem olvassa
            desc.muteBehavior = crossoverLocked ? CATapMuted : CATapMutedWhenTapped;
            AudioObjectID tap = kAudioObjectUnknown;
            const OSStatus st = AudioHardwareCreateProcessTap(desc, &tap);
            if (st != noErr || tap == kAudioObjectUnknown) {
                std::cerr << "[Core Audio] A rendszerhang-tap nem hozható létre (" << st << ").\n";
                return false;
            }
            tapId = tap;
            tapUid = desc.UUID.UUIDString.UTF8String;
            return true;
        }
#endif
        (void)tapUid;
        return false;
    }

    /** A 2–4. kimenet eszközei, amelyek az aggregált eszközbe kerülnek (létező, használható, nem a fő kimenet). */
    std::vector<std::pair<int, AudioObjectID>> zoneDevices(AudioObjectID output) const {
        std::vector<std::pair<int, AudioObjectID>> v;
        for (int k = 0; k < 3; ++k) {
            const AudioObjectID d = deviceForUid(zoneUids[k]);
            if (d == kAudioObjectUnknown || d == output || !isUsableOutput(d)) continue;
            bool dup = false;
            for (const auto& e : v) dup = dup || e.second == d;
            if (!dup) v.push_back({ k, d });
        }
        return v;
    }

    bool createAggregate(AudioObjectID output, const std::string& tapUid, AudioObjectID blackHole,
                         const std::vector<std::pair<int, AudioObjectID>>& zones) {
        NSString* outUid = [NSString stringWithUTF8String:deviceUid(output).c_str()];
        NSMutableArray* subs = [NSMutableArray arrayWithObject:@{ @kAudioSubDeviceUIDKey: outUid }];
        if (blackHole != kAudioObjectUnknown) {
            NSString* bhUid = [NSString stringWithUTF8String:deviceUid(blackHole).c_str()];
            [subs addObject:@{ @kAudioSubDeviceUIDKey: bhUid, @kAudioSubDeviceDriftCompensationKey: @YES }];
        }
        // A 2–4. kimenet eszközei a végén (a forrás bemeneti csatornáinak sorszáma így nem változik), sodródás-
        // kiegyenlítéssel: a Core Audio a fő eszköz órájához igazítja őket
        for (const auto& z : zones) {
            NSString* zUid = [NSString stringWithUTF8String:deviceUid(z.second).c_str()];
            [subs addObject:@{ @kAudioSubDeviceUIDKey: zUid, @kAudioSubDeviceDriftCompensationKey: @YES }];
        }
        NSMutableDictionary* desc = [@{
            @kAudioAggregateDeviceNameKey: @"Aqulify",
            @kAudioAggregateDeviceUIDKey: [NSString stringWithFormat:@"io.github.szorgos.aqulify.aggregate.%@", NSUUID.UUID.UUIDString],
            @kAudioAggregateDeviceMainSubDeviceKey: outUid,
            @kAudioAggregateDeviceIsPrivateKey: @YES,
            @kAudioAggregateDeviceIsStackedKey: @NO,
            @kAudioAggregateDeviceSubDeviceListKey: subs,
        } mutableCopy];
#if AQ_HAVE_TAP_SDK
        if (!tapUid.empty()) {
            if (@available(macOS 14.2, *)) {
                desc[@kAudioAggregateDeviceTapListKey] =
                    @[ @{ @kAudioSubTapUIDKey: [NSString stringWithUTF8String:tapUid.c_str()], @kAudioSubTapDriftCompensationKey: @YES } ];
                desc[@kAudioAggregateDeviceTapAutoStartKey] = @YES;
            }
        }
#endif
        AudioObjectID agg = kAudioObjectUnknown;
        const OSStatus st = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)desc, &agg);
        if (st != noErr || agg == kAudioObjectUnknown) {
            std::cerr << "[Core Audio] Az aggregált eszköz nem hozható létre (" << st << ").\n";
            return false;
        }
        aggId = agg;
        return true;
    }

    bool createTapOnlyAggregate(const std::string& tapUid) {
#if AQ_HAVE_TAP_SDK
        if (!tapUid.empty()) {
            if (@available(macOS 14.2, *)) {
                NSDictionary* desc = @{
                    @kAudioAggregateDeviceNameKey: @"Aqulify Tap",
                    @kAudioAggregateDeviceUIDKey: [NSString stringWithFormat:@"io.github.szorgos.aqulify.tapagg.%@", NSUUID.UUID.UUIDString],
                    @kAudioAggregateDeviceIsPrivateKey: @YES,
                    @kAudioAggregateDeviceIsStackedKey: @NO,
                    @kAudioAggregateDeviceSubDeviceListKey: @[],
                    @kAudioAggregateDeviceTapListKey: @[ @{ @kAudioSubTapUIDKey: [NSString stringWithUTF8String:tapUid.c_str()], @kAudioSubTapDriftCompensationKey: @NO } ],
                    @kAudioAggregateDeviceTapAutoStartKey: @YES,
                };
                AudioObjectID agg = kAudioObjectUnknown;
                const OSStatus st = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)desc, &agg);
                if (st == noErr && agg != kAudioObjectUnknown) {
                    capAggId = agg;
                    capIsAggregate = true;
                    return true;
                }
                std::cerr << "[Core Audio] A csak-tap aggregált eszköz nem hozható létre (" << st << ").\n";
            }
        }
#else
        (void)tapUid;
#endif
        return false;
    }

    void setLiveReason(const std::string& r) {
        std::lock_guard<std::mutex> lk(infoMutex);
        liveUpsReason = r;
    }

    /** Csak a sorban: a híd hatásos hangopciói a beállításból és a fokozatból; változásnál a motor újraépül. */
    void applyLiveUpsOpts() {
        const audioopt::AudioOptions eff = liveq::liveUpsampleOptions(liveSavedOpts, liveQualityTier, /*capImplemented=*/true);
        if (sameLiveUpsOpts(liveOpts, eff)) return;
        liveOpts = eff;
        if (started) rebuild();
    }

    static bool sameLiveUpsOpts(const audioopt::AudioOptions& a, const audioopt::AudioOptions& b) {
        return a.upsampleSystemAudio == b.upsampleSystemAudio &&
               a.upsampleRule == b.upsampleRule &&
               a.upsampleEngine == b.upsampleEngine &&
               a.upsamplePreset == b.upsamplePreset &&
               a.upsamplePrecision == b.upsamplePrecision &&
               std::abs(a.upsamplePhase - b.upsamplePhase) < 1e-4 &&
               std::abs(a.upsamplePassbandEnd - b.upsamplePassbandEnd) < 1e-4 &&
               std::abs(a.upsampleStopbandBegin - b.upsampleStopbandBegin) < 1e-4 &&
               std::abs(a.upsampleHeadroomDb - b.upsampleHeadroomDb) < 1e-3f &&
               a.upsampleTaps == b.upsampleTaps &&
               a.upsampleCustom == b.upsampleCustom &&
               a.upsampleThreads == b.upsampleThreads &&
               a.upsampleMaxRate == b.upsampleMaxRate;
    }

    /** mic: a megnyitás a mikrofonengedély miatt marad el (Problem::Permission). */
    void fail(Problem p, bool mic = false) {
        // Élő keresztváltónál a kimenet hibája alatt a gép néma marad: feldolgozás nélkül teljes sáv jutna egy hangszóróra
        if (crossoverLocked && (p == Problem::Device || mic)) holdMute();
        else releaseMute();
        teardown();
        ioGuard.disarm();
        owner->micProblem_ = mic;
        owner->problem_ = p;
        owner->source_ = Source::None;
        publishPlayerChain();
        setInfo("", "", "");
        updateDiag();
    }

    void startFailed(const char* what, OSStatus st) {
        std::cerr << "[Core Audio] Az IO nem indult el: " << what << " (" << st << ").\n";
        fail(Problem::Device);
    }

    /**
     * A lejátszó láncának kapcsolója a mostani forrás szerint (a sorban). Csak eldőlt állapotban hívandó (nem felépítés
     * közben), és mielőtt a motor a lejátszó hangját feldolgozni kezdené: kikapcsoláskor megvárja, hogy a lánc elhallgasson.
     */
    void publishPlayerChain() {
        const Source s = owner->source_.load();
        const player::EngineFeed feed = s == Source::ProcessTap ? player::EngineFeed::Tap
                                        : s == Source::BlackHole ? player::EngineFeed::BlackHole
                                                                 : player::EngineFeed::None;
        if (owner->playerChain_.publish(feed, tapOwnExcluded))
            std::cout << "[Lejátszó] A megosztott kimenet saját DSP-lánca: " << (owner->playerChain_.wanted() ? "be" : "ki") << "\n";
    }

    // ------------------------------------------------------------ indítás-felügyelet és diagnosztika (a sorban)

    static const char* tccName(Tcc t) {
        return t == Tcc::Authorized ? "authorized" : t == Tcc::Denied ? "denied" : "unknown";
    }

    /** A kimenet diagnosztikájának pillanatképe (Core Audio-lekérdezések; csak a sorban). */
    void updateDiag() {
        aq::iostart::OutputDiag d;
        d.ioCalls = owner->ioCalls_.load(std::memory_order_relaxed);
        d.ioStart = ioGuard.last();
        d.tcc = tapApiAvailable() ? tccName(tccPreflight()) : "";
        d.tapOwnExcluded = tapOwnExcluded;
        if (outputDev != kAudioObjectUnknown && !deviceUid(outputDev).empty()) {
            pid_t hog = -1;
            if (getProp(outputDev, kAudioDevicePropertyHogMode, hog, kAudioObjectPropertyScopeOutput) ||
                getProp(outputDev, kAudioDevicePropertyHogMode, hog))
                d.hogPid = static_cast<int>(hog);
            UInt32 rs = 0;
            if (getProp(outputDev, kAudioDevicePropertyDeviceIsRunningSomewhere, rs)) d.runningSomewhere = rs ? 1 : 0;
            d.engineOutput = deviceName(outputDev);
        }
        if (aggId != kAudioObjectUnknown) {
            UInt32 r = 0;
            if (getProp(aggId, kAudioDevicePropertyDeviceIsRunning, r)) d.aggRunning = r ? 1 : 0;
        }
        if (owner->source_.load() == Source::ProcessTap) d.otherPlaying = otherProcessPlaying();
        const char* os = NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String;
        d.osVersion = os ? os : "";
        d.defaultOutput = deviceName(defaultOutputDevice());
        std::lock_guard<std::mutex> lk(diagMutex);
        diag = d;
    }

    /** Rövid diagnosztikai szöveg a naplósorhoz (a pillanatképből). */
    std::string diagLine() {
        std::lock_guard<std::mutex> lk(diagMutex);
        return "kimenet: " + (diag.engineOutput.empty() ? std::string("?") : diag.engineOutput) +
               ", ráta: " + std::to_string(owner->sampleRate_.load()) + " Hz, engedély: " +
               (diag.tcc.empty() ? std::string("-") : diag.tcc) + ", saját hang kizárva: " + std::to_string(diag.tapOwnExcluded) +
               ", kizárólagos foglaló (pid): " + std::to_string(diag.hogPid) + ", az eszköz fut valahol: " +
               std::to_string(diag.runningSomewhere) + ", aggregált fut: " + std::to_string(diag.aggRunning) +
               ", más program szól: " + std::to_string(diag.otherPlaying) +
               ", rendszer: " + diag.osVersion;
    }

    /**
     * Ad-e ki hangot most más folyamat (1 / 0; -1: nem kérdezhető le). A saját folyamat csak akkor számít, ha a tapből
     * nem sikerült kizárni.
     */
    int otherProcessPlaying() const {
#if AQ_HAVE_TAP_SDK
        if (@available(macOS 14.2, *)) {
            const auto a = addr(kAudioHardwarePropertyProcessObjectList);
            UInt32 size = 0;
            if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr) return -1;
            std::vector<AudioObjectID> procs(size / sizeof(AudioObjectID) + 8);   // közben új folyamat is jöhet
            size = static_cast<UInt32>(procs.size() * sizeof(AudioObjectID));
            if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, procs.data()) != noErr) return -1;
            procs.resize(size / sizeof(AudioObjectID));
            for (const AudioObjectID p : procs) {
                UInt32 on = 0;
                if (!getProp(p, kAudioProcessPropertyIsRunningOutput, on) || on == 0) continue;   // közben kiléphetett
                pid_t pid = -1;
                getProp(p, kAudioProcessPropertyPID, pid);
                if (pid != getpid() || tapOwnExcluded != 1) return 1;
            }
            return 0;
        }
#endif
        return -1;
    }

    /** Rendben van-e, hogy a Core Audio most nem hívja az IOProc-ot (Core Audio-lekérdezések; csak a sorban). */
    bool silenceNow() const {
        if (owner->source_.load() != Source::ProcessTap) return false;
        aq::iostart::SourceFacts f;
        f.tap = true;
        f.permissionOk = tccPreflight() == Tcc::Authorized || tccHandle() == nullptr;
        pid_t hog = -1;
        if (getProp(outputDev, kAudioDevicePropertyHogMode, hog, kAudioObjectPropertyScopeOutput) ||
            getProp(outputDev, kAudioDevicePropertyHogMode, hog))
            (hog == getpid() ? f.hoggedBySelf : f.hoggedByOther) = hog != -1;
        UInt32 alive = 0;
        f.deviceGone = !getProp(outputDev, kAudioDevicePropertyDeviceIsAlive, alive) || alive == 0;
        f.otherPlaying = otherProcessPlaying();
        return aq::iostart::silenceIsNormal(f);
    }

    /**
     * A következő ellenőrzés ütemezése (a sorban). Tapnél sűrűbben, mert egy későbbi leállást is ez lát (az őrszem 5 s-os
     * küszöbe előtt); máshol egyszer, a türelmi idő után. A hang kezdetére nem kell várnia: azt a Core Audio maga indítja.
     */
    void scheduleIoCheck(uint64_t gen) {
        Impl* impl = this;
        const std::shared_ptr<std::atomic<bool>> token = alive;
        const int64_t delayNs = owner->source_.load() != Source::ProcessTap ? ioGuard.graceNs() + 200'000'000LL
                                : ioGuard.last() == aq::iostart::Verdict::Wait ? 1'000'000'000LL
                                                                               : 2'000'000'000LL;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delayNs), queue, ^{
            if (!token->load()) return;   // az Engine közben megszűnt
            const aq::wd::QueueWatch::Task task(impl->watch, "mac-engine: indítás-felügyelet");
            impl->checkIoStart(gen);
        });
    }

    /**
     * Fut-e az IOProc. Ha nem, és nem is a csend miatt áll (silenceNow): egy újraépítés, utána a feldolgozás leáll őszinte
     * hibakóddal (hiányzó rendszerhang-felvételi engedély, ha a Tap-forrásnál az engedély nem „megadva”; különben
     * eszközhiba). A leállás a tapet is megszünteti, így a többi alkalmazás hangja feldolgozás nélkül, de újra szól.
     */
    void checkIoStart(uint64_t gen) {
        if (gen != buildGen || !started || !ioGuard.armed()) return;
        const aq::iostart::Verdict before = ioGuard.last();
        const uint64_t calls = owner->ioCalls_.load(std::memory_order_relaxed);
        const aq::iostart::Verdict v = ioGuard.check(calls, aq::wd::nowNs(), calls == ioGuard.calls() && silenceNow());
        if (v == aq::iostart::Verdict::Silent) {
            owner->ioExpected_ = false;   // az őrszem ne vegye beragadásnak
        } else if (before == aq::iostart::Verdict::Silent) {
            if (v == aq::iostart::Verdict::Wait) owner->outputHeartbeat_.beat("mac-output: hang szól, az IOProc még nem fut");
            owner->ioExpected_ = true;
        }
        if (v != before) updateDiag();
        if (v == aq::iostart::Verdict::Silent && !silenceLogged) {
            silenceLogged = true;
            std::cout << "[Core Audio] Csend van: a feldolgozás más program hangjára vár.\n";
        }
        if (v != aq::iostart::Verdict::Retry && v != aq::iostart::Verdict::GiveUp) {
            if (ioGuard.armed()) scheduleIoCheck(gen);
            return;
        }
        const double graceS = static_cast<double>(ioGuard.graceNs()) / 1e9;
        if (v == aq::iostart::Verdict::Retry) {
            std::cerr << "[Core Audio] Az IOProc " << graceS << " s óta nem fut (" << diagLine()
                      << "); újraépítés.\n";
            rebuild(/*fromGuard=*/true);
            return;
        }
        // Engedélyhiány csak akkor, ha a TCC tényleg lekérdezhető, és nem „megadva” (ha a keretrendszer nem tölthető
        // be, az „Unknown” nem jelent engedélyhiányt: akkor eszközhiba)
        const Tcc tcc = tccPreflight();
        const bool permission = owner->source_.load() == Source::ProcessTap && tapApiAvailable() &&
                                (tcc == Tcc::Denied || (tcc == Tcc::Unknown && tccHandle() != nullptr));
        std::cerr << "[Core Audio] Az IOProc újraépítés után sem futott (" << diagLine() << "); a feldolgozás leáll: "
                  << (permission ? "hiányzó rendszerhang-felvételi engedély" : "eszközhiba") << ".\n";
        fail(permission ? Problem::Permission : Problem::Device);
    }

    /**
     * Megnyitható-e a kimenet a mikrofonengedély szempontjából (input_permission.hpp). Ha nem, a motor leáll, amíg a
     * felhasználó válaszol: a gép hangja addig feldolgozás nélkül szól (élő keresztváltónál néma marad). A kérés
     * háttérszálon fut, így közben kimenetet váltani és kilépni is lehet; a válasz után a motor újraépül (konstruktor).
     */
    bool micReady(AudioObjectID output, AudioObjectID blackHole, const std::vector<std::pair<int, AudioObjectID>>& zones) {
        using aq::inperm::Step;
        const bool fromInput = blackHole != kAudioObjectUnknown;
        bool inputs = hasInputStreams(output);
        for (const auto& z : zones) inputs = inputs || hasInputStreams(z.second);

        watch.step("mac-engine: mikrofonengedély lekérdezése");
        const Step step = MicPermission::shared().next(aq::inperm::Client::Engine, inputs, fromInput);
        if (step == Step::Open) return true;
        if (fromInput && crossoverLocked) routeToBlackHole(blackHole, output);   // néma marad
        else if (fromInput) restoreSystemDefault();
        if (step == Step::Refuse)
            std::cerr << "[Core Audio] A mikrofonengedély el van utasítva: a BlackHole hangja nem olvasható.\n";
        fail(Problem::Permission, /*mic=*/true);
        if (step == Step::Ask)
            std::cout << "[Core Audio] A kimenet (" << deviceName(output) << ") megnyitásához a macOS mikrofonengedélyt kér, mert "
                      << (fromInput ? "a BlackHole bemenet" : "az eszköznek bemenete is van") << "; a motor a válaszra vár.\n";
        return false;
    }

    /**
     * A forrás és a kimenet kiválasztása, az aggregált eszköz felépítése és az IO indítása.
     * fromGuard: az indítás-felügyelet kérte (az újrapróbák száma ilyenkor nem nullázódik).
     */
    void rebuild(bool fromGuard = false) {
        ++buildGen;
        owner->buildEpoch_.fetch_add(1, std::memory_order_relaxed);   // túlterhelés-figyelő (1m): beállási kulcs
        ioGuard.disarm();
        if (!fromGuard) ioGuard.resetRetries();
        tapOwnExcluded = -1;
        if (crossoverLocked && started) holdMute();   // az újraépítés szünetében se szóljon teljes sáv
        teardown();
        if (!started) { releaseMute(); return; }

        watch.step("mac-engine: felépítés, eszközválasztás");
        const bool tapOk = tapApiAvailable() && !tapDenied;
        const AudioObjectID blackHole = tapOk ? kAudioObjectUnknown : findBlackHole();
        if (!tapOk && blackHole == kAudioObjectUnknown) {
            restoreSystemDefault();
            fail(tapApiAvailable() ? Problem::Permission : Problem::NoSource);
            std::cerr << (tapApiAvailable() ? "[Core Audio] Nincs engedély a rendszerhang rögzítésére, és nincs BlackHole.\n"
                                            : "[Core Audio] Ehhez a macOS-hez (14.2 előtt) a BlackHole 2ch kell.\n");
            return;
        }
        owner->source_ = tapOk ? Source::ProcessTap : Source::BlackHole;
        if (tapOk) restoreSystemDefault();
        else publishPlayerChain();   // BlackHole: a lejátszó lánca álljon le, mielőtt a hangja a motorhoz kerül

        const AudioObjectID output = chooseOutput();
        if (output == kAudioObjectUnknown) {
            if (crossoverLocked) {
                if (!tapOk) routeToBlackHole(blackHole, kAudioObjectUnknown);
                std::cerr << "[Több kimenet] Élő keresztváltó: a fő kimenet hangkártyája nincs jelen, minden kimenet néma, amíg "
                             "vissza nem jön.\n";
            }
            fail(Problem::Device);
            return;
        }

        const auto zones = zoneDevices(output);
        if (!micReady(output, blackHole, zones)) return;

        // BlackHole módban a rendszer kimenete a BlackHole (az alkalmazások oda szólnak), a motor a valódi eszközre
        if (!tapOk) routeToBlackHole(blackHole, output);

        watch.step("mac-engine: felépítés, tap");
        std::string tapUid;
        if (tapOk && !createTap(tapUid)) { fail(Problem::Device); return; }
        if (tapOk) publishPlayerChain();   // most derült ki, hogy a saját hang ki van-e zárva

        // Saját motoros (libsoxr / Aqulify FFT64) élő rendszerhang-felmintavételezés:
        // ha be van kapcsolva és a kimeneti DAC támogat a forrásnál magasabb cél mintavételt, a rögzítést (srcRate)
        // és a lejátszást (dstRate) két független Core Audio IOProc-ra választjuk szét a LiveUpsampleBridge-en át.
        watch.step("mac-engine: felépítés, élő felmintavételezés");
        bool decoupledOk = false;
        uint32_t decSrcRate = 0, decDstRate = 0;
        if (liveOpts.upsampleSystemAudio && liveOpts.upsampleRule != audioopt::UpsampleRule::Off) {
            Float64 srcSrF = 48000.0;
            if (!tapOk && blackHole != kAudioObjectUnknown) {
                getProp(blackHole, kAudioDevicePropertyNominalSampleRate, srcSrF);
            } else {
                getProp(output, kAudioDevicePropertyNominalSampleRate, srcSrF);
            }
            if (!(srcSrF >= 8000.0)) srcSrF = 48000.0;
            decSrcRate = static_cast<uint32_t>(std::lround(srcSrF));
            const auto dacRates = availableSampleRates(output);
            std::string reason;
            decDstRate = UpsampleEngine::selectTargetRate(
                decSrcRate, liveOpts.upsampleRule, dacRates, liveOpts.upsampleCustom,
                /*bypassUpsample=*/false, /*isDsd=*/false, &reason, liveOpts.upsampleMaxRate);
            if (decDstRate > decSrcRate) {
                bool capReady = false;
                if (tapOk) {
                    capReady = createTapOnlyAggregate(tapUid);
                    if (capReady) {
                        Float64 tapSr = 0.0;
                        if (getProp(capAggId, kAudioDevicePropertyNominalSampleRate, tapSr) && tapSr >= 8000.0) {
                            decSrcRate = static_cast<uint32_t>(std::lround(tapSr));
                        }
                    }
                } else {
                    capAggId = blackHole;
                    capIsAggregate = false;
                    capReady = (capAggId != kAudioObjectUnknown);
                }

                if (capReady && decDstRate > decSrcRate &&
                    createAggregate(output, /*tapUid=*/"", /*blackHole=*/kAudioObjectUnknown, zones)) {
                    setNominalSampleRate(output, decDstRate);
                    setNominalSampleRate(aggId, decDstRate);
                    Float64 actualOutSr = 0.0;
                    getProp(aggId, kAudioDevicePropertyNominalSampleRate, actualOutSr);
                    if (std::abs(actualOutSr - static_cast<double>(decDstRate)) < 200.0 &&
                        liveBridge.configure(decSrcRate, decDstRate, liveOpts) &&
                        liveBridge.start()) {
                        if (AudioDeviceCreateIOProcID(capAggId, &Impl::capIoProc, this, &capProcId) == noErr && capProcId) {
                            decoupledOk = true;
                            setLiveReason("");
                        }
                    }
                }
                if (!decoupledOk) {
                    // Sikertelen szétválasztás: tiszta visszalépés a normál egy-aggregált útra
                    liveBridge.stop();
                    if (capAggId != kAudioObjectUnknown && capProcId) {
                        AudioDeviceDestroyIOProcID(capAggId, capProcId);
                        capProcId = nullptr;
                    }
                    if (capIsAggregate && capAggId != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(capAggId);
                    capAggId = kAudioObjectUnknown;
                    capIsAggregate = false;
                    if (aggId != kAudioObjectUnknown) {
                        AudioHardwareDestroyAggregateDevice(aggId);
                        aggId = kAudioObjectUnknown;
                    }
                    setLiveReason("decouple_failed");
                }
            } else {
                setLiveReason(reason.empty() ? "same_rate" : reason);
            }
        } else {
            setLiveReason("off");
        }

        watch.step("mac-engine: felépítés, aggregált eszköz");
        if (!decoupledOk) {
            if (!createAggregate(output, tapUid, tapOk ? kAudioObjectUnknown : blackHole, zones)) { fail(Problem::Device); return; }
        }

        layoutGuard.reset();   // az IO még nem fut
        outputDev = output;
        sourceDev = blackHole;
        // A forrás bemenetei előtt: a kimeneti eszköz saját bemenetei; Tap módban a zónaeszközök bemenetei is
        // (a Tap csatornái az összes alárendelt eszköz után jönnek), BlackHole módban a zónák a BlackHole után vannak
        inputSkip = channelCount(output, kAudioObjectPropertyScopeInput);
        if (tapOk) for (const auto& z : zones) inputSkip += channelCount(z.second, kAudioObjectPropertyScopeInput);
        // A 2–4. kimenet csatornái az aggregált eszköz kimenetei között (az alárendelt eszközök sorrendjében)
        for (int k = 0; k < 3; ++k) zoneActive[k] = false;
        {
            UInt32 base = channelCount(output, kAudioObjectPropertyScopeOutput);
            if (!decoupledOk && !tapOk && blackHole != kAudioObjectUnknown) base += channelCount(blackHole, kAudioObjectPropertyScopeOutput);
            for (const auto& z : zones) {
                const UInt32 nch = channelCount(z.second, kAudioObjectPropertyScopeOutput);
                UInt32 l = 0, r = 1;
                preferredStereo(z.second, l, r);
                if (nch < 2) l = r = 0;
                zoneLeft[z.first] = base + std::min(l, nch ? nch - 1 : 0);
                zoneRight[z.first] = base + std::min(r, nch ? nch - 1 : 0);
                zoneActive[z.first] = nch > 0;
                std::cout << "[Core Audio] " << (z.first + 2) << ". kimenet: " << deviceName(z.second) << "\n";
                base += nch;
            }
        }
        preferredStereo(output, outLeft, outRight);
        if (channelCount(output, kAudioObjectPropertyScopeOutput) < 2) outLeft = outRight = 0;

        Float64 sr = 48000.0;
        getProp(aggId, kAudioDevicePropertyNominalSampleRate, sr);
        if (!(sr >= 8000.0)) sr = 48000.0;
        owner->sampleRate_ = static_cast<uint32_t>(std::lround(sr));
        watch.step("mac-engine: felépítés, DSP-lánc");
        owner->chain.setSampleRate(sr);   // az IO még nem fut
        multi.setSampleRate(sr);

        // Mintavétel-váltás (pl. Audio MIDI Setupban): újraindítás az új értékkel
        Impl* impl = this;
        // (a figyelőt a saját értesítéséből nem távolítjuk el: az újraépítés a sorban utána fut)
        watch.step("mac-engine: felépítés, figyelők");
        rateListener = ^(UInt32, const AudioObjectPropertyAddress*) {
            dispatch_async(impl->queue, ^{
                const aq::wd::QueueWatch::Task task(impl->watch, "mac-engine: rátaváltás");
                Float64 now = 0.0;
                if (impl->aggId != kAudioObjectUnknown && getProp(impl->aggId, kAudioDevicePropertyNominalSampleRate, now) &&
                    now >= 8000.0 && static_cast<uint32_t>(std::lround(now)) != impl->owner->sampleRate_.load())
                    impl->rebuild();
            });
        };
        const auto ra = addr(kAudioDevicePropertyNominalSampleRate);
        AudioObjectAddPropertyListenerBlock(aggId, &ra, queue, rateListener);

        // T3 (túlterhelés-figyelő, 1m): a Core Audio saját túlterhelés-jelzése az aggregált eszközön (az IOProc lekéste
        // a határidejét). A blokk a motor sorában fut, nem a hangszálon; csak egy relaxed atomi számláló nő. A
        // lejelentkezés a teardown()-ban van, az aggregált eszköz megszüntetése előtt (újraépítés, #116 újrapróba is).
        overloadListener = ^(UInt32, const AudioObjectPropertyAddress*) {
            impl->owner->processorOverloads_.add(1);
        };
        const auto oa = addr(kAudioDeviceProcessorOverload);
        AudioObjectAddPropertyListenerBlock(aggId, &oa, queue, overloadListener);

        // Forrásráta-követés: a BlackHole (a programok kimenete) rátaváltása újraépíti a hidat az új forrásrátával. Az
        // összehasonlítási alap a felépítés utáni ráta, így a saját aggregált eszközünk okozta váltás nem okoz hurkot.
        if (!tapOk && blackHole != kAudioObjectUnknown) {
            Float64 bhSr = 0.0;
            getProp(blackHole, kAudioDevicePropertyNominalSampleRate, bhSr);
            capRateObj = blackHole;
            capRateSeen = bhSr >= 8000.0 ? static_cast<uint32_t>(std::lround(bhSr)) : 0;
            capRateListener = ^(UInt32, const AudioObjectPropertyAddress*) {
                dispatch_async(impl->queue, ^{
                    const aq::wd::QueueWatch::Task task(impl->watch, "mac-engine: a forrás rátaváltása");
                    Float64 now = 0.0;
                    if (impl->capRateObj != kAudioObjectUnknown &&
                        getProp(impl->capRateObj, kAudioDevicePropertyNominalSampleRate, now) && now >= 8000.0 &&
                        static_cast<uint32_t>(std::lround(now)) != impl->capRateSeen) {
                        std::cout << "[Felmintavételezés/macOS] A forrás (BlackHole) mintavétele: " << impl->capRateSeen
                                  << " -> " << std::lround(now) << " Hz; a híd újraépül.\n";
                        impl->rebuild();
                    }
                });
            };
            AudioObjectAddPropertyListenerBlock(capRateObj, &ra, queue, capRateListener);
        }

        watch.step("mac-engine: felépítés, pufferméret");
        defaultFrames = 0;
        getProp(aggId, kAudioDevicePropertyBufferFrameSize, defaultFrames);
        applyBufferFrames();
        watch.step("mac-engine: AudioDeviceCreateIOProcID");
        if (const OSStatus st = AudioDeviceCreateIOProcID(aggId, &Impl::ioProc, this, &procId); st != noErr || !procId) {
            startFailed("a visszahívás nem hozható létre", st);
            return;
        }
        watch.step("mac-engine: felépítés, bemenetek kikapcsolása");
        disableUnusedInputs(output);
        for (const auto& z : zones) disableDeviceInputs(z.second, output, (!decoupledOk && !tapOk) ? blackHole : kAudioObjectUnknown);
        if (decoupledOk) {
            liveUpsActive.store(true, std::memory_order_release);
            watch.step("mac-engine: AudioDeviceStart (rögzítés)");
            if (const OSStatus st = AudioDeviceStart(capAggId, capProcId); st != noErr) {
                startFailed("a rögzítés nem indul", st);
                return;
            }
        }
        watch.step("mac-engine: AudioDeviceStart");
        if (const OSStatus st = AudioDeviceStart(aggId, procId); st != noErr) {
            startFailed("a kimenet nem indul", st);
            return;
        }
        watch.step("mac-engine: felépítés, állapot");

        owner->problem_ = Problem::None;
        if (crossoverLocked && selectedUid.empty() && lockedUid.empty()) lockedUid = deviceUid(output);
        releaseMute();   // a motor már szól
        // Az őrszem órája innen indul. Saját címkével: ha az IOProc el sem indul, az őrszem sora ezt mondja (a
        // visszahívás az első hívásakor a saját címkéjére írja át)
        owner->outputHeartbeat_.beat("mac-output: felépítés (az IOProc még nem futott)");
        owner->processing_ = true;
        owner->ioExpected_ = true;
        silenceLogged = false;
        // Túlterhelés-figyelő (1m, átnézés A1): az IO tényleges indulásakor is nő, így a beállási idő innen is újraindul
        // (a tap és az aggregált eszköz létrehozása másodpercekig tarthat, az indulás körüli periódusok nem számítanak)
        owner->buildEpoch_.fetch_add(1, std::memory_order_relaxed);
        ioGuard.arm(owner->ioCalls_.load(std::memory_order_relaxed), aq::wd::nowNs(), /*tap=*/tapOk);
        scheduleIoCheck(buildGen);
        const std::string src = tapOk ? "Core Audio Tap" : deviceName(blackHole);
        setInfo(deviceUid(output), deviceName(output), src);
        if (decoupledOk) {
            std::cout << "[Felmintavételezés/macOS] Rendszerhang aktív: " << src << " (" << decSrcRate
                      << " Hz) -> " << deviceName(output) << " (" << decDstRate << " Hz, "
                      << audioopt::upsampleEngineLabel(liveOpts.upsampleEngine) << ").\n";
        } else {
            std::cout << "[Core Audio] Forrás: " << src << ", kimenet: " << deviceName(output) << ", " << sr << " Hz\n";
        }
        updateDiag();
    }

    /** A kimeneti eszköz saját bemeneteit (pl. egy hangkártya mikrofonbemenetét) nem olvassuk. */
    void disableUnusedInputs(AudioObjectID output) {
        const auto sa = addr(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput);
        UInt32 size = 0;
        if (AudioObjectGetPropertyDataSize(output, &sa, 0, nullptr, &size) != noErr) return;
        const UInt32 ownStreams = size / sizeof(AudioStreamID);
        if (ownStreams == 0) return;
        const auto ua = addr(kAudioDevicePropertyIOProcStreamUsage, kAudioObjectPropertyScopeInput);
        if (AudioObjectGetPropertyDataSize(aggId, &ua, 0, nullptr, &size) != noErr || size < sizeof(AudioHardwareIOProcStreamUsage)) return;
        std::vector<uint8_t> buf(size);
        auto* usage = reinterpret_cast<AudioHardwareIOProcStreamUsage*>(buf.data());
        usage->mIOProc = reinterpret_cast<void*>(procId);
        if (AudioObjectGetPropertyData(aggId, &ua, 0, nullptr, &size, usage) != noErr) return;
        for (UInt32 i = 0; i < usage->mNumberStreams && i < ownStreams; ++i) usage->mStreamIsOn[i] = 0;
        AudioObjectSetPropertyData(aggId, &ua, 0, nullptr, size, usage);
    }

    /**
     * A zónaeszköz bemeneteit sem olvassuk. Az aggregált eszköz bemeneti streamjei az alárendelt eszközök sorrendjében
     * jönnek: a fő kimenet, (BlackHole), majd a zónák; a zónaeszköz streamjeinek helye ebből számolható.
     */
    void disableDeviceInputs(AudioObjectID dev, AudioObjectID output, AudioObjectID blackHole) {
        auto streams = [](AudioObjectID d) {
            const auto sa = addr(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput);
            UInt32 size = 0;
            if (AudioObjectGetPropertyDataSize(d, &sa, 0, nullptr, &size) != noErr) return UInt32(0);
            return UInt32(size / sizeof(AudioStreamID));
        };
        const UInt32 own = streams(dev);
        if (own == 0) return;
        UInt32 first = streams(output) + (blackHole != kAudioObjectUnknown ? streams(blackHole) : 0);
        for (int k = 0; k < 3; ++k) {
            const AudioObjectID d = deviceForUid(zoneUids[k]);
            if (d == dev) break;
            if (d != kAudioObjectUnknown && d != output) first += streams(d);
        }
        const auto ua = addr(kAudioDevicePropertyIOProcStreamUsage, kAudioObjectPropertyScopeInput);
        UInt32 size = 0;
        if (AudioObjectGetPropertyDataSize(aggId, &ua, 0, nullptr, &size) != noErr || size < sizeof(AudioHardwareIOProcStreamUsage)) return;
        std::vector<uint8_t> buf(size);
        auto* usage = reinterpret_cast<AudioHardwareIOProcStreamUsage*>(buf.data());
        usage->mIOProc = reinterpret_cast<void*>(procId);
        if (AudioObjectGetPropertyData(aggId, &ua, 0, nullptr, &size, usage) != noErr) return;
        for (UInt32 i = first; i < usage->mNumberStreams && i < first + own; ++i) usage->mStreamIsOn[i] = 0;
        AudioObjectSetPropertyData(aggId, &ua, 0, nullptr, size, usage);
    }

    /** A rendszer eszközei és alapértelmezett kimenete (a saját aggregált eszközünk nélkül) egy szövegben. */
    static std::string systemSignature() {
        std::string sig = deviceUid(defaultOutputDevice()) + "|";
        for (AudioObjectID d : allDevices()) {
            const std::string uid = deviceUid(d);
            if (uid.rfind("io.github.szorgos.aqulify.", 0) == 0) continue;
            sig += uid + ";";
        }
        return sig;
    }

    void restoreSystemDefault() {
        if (weSetDefault && restoreDefault != kAudioObjectUnknown && isBlackHole(defaultOutputDevice()))
            setDefaultOutputDevice(restoreDefault);
        weSetDefault = false;
    }

    /** Indítás: Tap esetén először az engedély (ha még nincs döntés, a rendszer megkérdezi). */
    void startOnQueue() {
        started = true;
        if (tapApiAvailable()) {
            const Tcc t = tccPreflight();
            if (t == Tcc::Denied) {
                tapDenied = true;
            } else if (t == Tcc::Unknown && !waitingForPermission) {
                waitingForPermission = true;
                owner->problem_ = Problem::Permission;
                dispatch_queue_t q = queue;
                Impl* impl = this;
                const bool asked = tccRequest(^(bool granted) {
                    dispatch_async(q, ^{
                        const aq::wd::QueueWatch::Task task(impl->watch, "mac-engine: engedély utáni indítás");
                        impl->waitingForPermission = false;
                        impl->tapDenied = !granted;
                        impl->rebuild();
                    });
                });
                if (asked) {
                    publishPlayerChain();   // a válaszig nincs forrás: a lejátszó hangját addig a saját lánca dolgozza fel
                    return;
                }
                waitingForPermission = false;   // nincs TCC: a rendszer az első olvasáskor kérdez
            }
        }
        rebuild();
    }

    /** Rendszerszintű értesítések: alapértelmezett kimenet és eszközlista változása. */
    void listenSystem() {
        Impl* impl = this;
        lastSignature = systemSignature();
        systemListener = ^(UInt32, const AudioObjectPropertyAddress*) {
            if (!impl->started) return;
            const aq::wd::QueueWatch::Task task(impl->watch, "mac-engine: eszközlista változása");
            // A saját aggregált eszközünk létrehozása és törlése is értesítést küld: azzal nem foglalkozunk
            const std::string sig = systemSignature();
            if (sig == impl->lastSignature) return;
            impl->lastSignature = sig;

            const AudioObjectID def = defaultOutputDevice();
            // A lejátszó az alapértelmezett kimeneten szól: ha annak nincs bemenete, már nem vár a mikrofonengedélyre
            if (def != kAudioObjectUnknown && !hasInputStreams(def)) MicPermission::shared().stopWaiting(aq::inperm::Client::Player);
            const bool realDefault = def != kAudioObjectUnknown && !isBlackHole(def) && isUsableOutput(def);
            const bool lost = impl->outputDev != kAudioObjectUnknown && deviceUid(impl->outputDev).empty();
            const bool recover = !impl->owner->processing_.load() && !impl->waitingForPermission;
            bool need = lost || recover;
            if (impl->owner->source_ == Source::BlackHole) {
                // A felhasználó másik kimenetet választott a rendszerben: a motor ott szóljon, a rendszer
                // kimenete pedig visszaáll a BlackHole-ra (különben a hang feldolgozás nélkül szólna)
                if (realDefault) {
                    impl->restoreDefault = def;
                    impl->weSetDefault = false;
                    need = true;
                }
                if (impl->sourceDev != kAudioObjectUnknown && deviceUid(impl->sourceDev).empty()) need = true;
            } else if (impl->selectedUid.empty() && !impl->crossoverLocked && realDefault && def != impl->outputDev) {
                need = true;   // a rendszer alapértelmezett kimenetét követjük
            }
            // Élő keresztváltónál a 2–4. kimenet kártyájának eltűnése is elcsúsztatja a csatornákat (layoutGuard)
            if (impl->crossoverLocked && impl->owner->processing_.load() && impl->zonesChanged()) need = true;
            if (need) impl->rebuild();
        };
        for (AudioObjectPropertySelector sel : kSystemSelectors) {
            const auto a = addr(sel);
            AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &a, queue, systemListener);
        }
    }

    void unlistenSystem() {
        if (!systemListener) return;
        for (AudioObjectPropertySelector sel : kSystemSelectors) {
            const auto a = addr(sel);
            AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject, &a, queue, systemListener);
        }
        systemListener = nil;
    }
};

// ======================================================================== Engine

Engine::Engine() : p_(std::make_unique<Impl>()) {
    p_->owner = this;
    p_->queue = dispatch_queue_create("io.github.szorgos.aqulify.engine", DISPATCH_QUEUE_SERIAL);
    p_->L.assign(kMaxFrames, 0.0f);
    p_->R.assign(kMaxFrames, 0.0f);
    p_->inL.assign(kMaxFrames, 0.0f);
    p_->inR.assign(kMaxFrames, 0.0f);
    p_->capInterleaved.assign(kMaxFrames * 2, 0.0f);
    p_->playInterleaved.assign(kMaxFrames * 2, 0.0f);
    for (int k = 0; k < 3; ++k) {
        p_->zL[k].assign(kMaxFrames, 0.0f);
        p_->zR[k].assign(kMaxFrames, 0.0f);
        p_->zoneActive[k] = false;
    }
    // A rendszerhang (tap) és a zónák élő úton futnak. Induláskor nincs késési korlát (live_source.hpp): az
    // üzemmód és a hangforrás szerint a main.mm kapcsolja (setLiveCapEnabled).
    chain.setLiveCap(false);
    p_->multi.setLiveCap(false);
    chain.setSampleRate(48000);
    chain.startWorker();
    p_->multi.setExternalMainChain(&chain);
    p_->multi.setSampleRate(48000);
    p_->multi.startWorkers();

    Impl* impl = p_.get();
    dispatch_queue_t queue = p_->queue;
    const std::shared_ptr<std::atomic<bool>> token = p_->alive;
    MicPermission::shared().setOnAnswer([impl, queue, token] {
        Impl* i = impl;
        const std::shared_ptr<std::atomic<bool>> t = token;
        dispatch_async(queue, ^{
            if (!t->load()) return;   // az Engine közben megszűnt
            const aq::wd::QueueWatch::Task task(i->watch, "mac-engine: mikrofonengedély utáni indítás");
            if (MicPermission::shared().takeReady(aq::inperm::Client::Engine) && i->started) i->rebuild();
        });
    });
}

Engine::~Engine() {
    stop();
    // A még függő késleltetett ellenőrzések (dispatch_after) ezután nem nyúlnak az Impl-hez
    Impl* p = p_.get();
    dispatch_sync(p->queue, ^{ p->alive->store(false); });
    chain.stopWorker();
    p_->multi.stopWorkers();
}

void Engine::setMultiOutput(const multiout::MultiConfig& cfg, const std::array<std::string, 3>& targetUids) {
    Impl* p = p_.get();
    p->multiCfg.write(cfg);
    std::array<std::string, 3> want{};
    for (int k = 0; k < 3; ++k) want[k] = (cfg.enabled && k + 1 < cfg.numOutputs) ? targetUids[k] : std::string();
    const bool live = xguard::crossoverLive(cfg);
    dispatch_async(p->queue, ^{
        if (want == p->zoneUids && live == p->crossoverLocked) return;   // csak DSP-változás: az aggregált eszköz marad
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: több kimenet");
        if (live != p->crossoverLocked) {
            // A keresztváltó bekapcsolásakor a most szóló eszköz marad a fő kimenet; kikapcsoláskor a kötés megszűnik
            p->crossoverLocked = live;
            p->lockedUid = live && p->selectedUid.empty() && p->outputDev != kAudioObjectUnknown && p->owner->processing_.load()
                               ? deviceUid(p->outputDev) : std::string();
            for (const auto& z : want)
                if (!z.empty() && z == p->lockedUid) p->lockedUid.clear();   // a további kimenetek eszköze nem lehet a fő
        }
        p->zoneUids = want;
        if (p->started) p->rebuild();
    });
}

std::string Engine::multiStatusJson() const {
    std::string s = "[";
    for (int k = 0; k < 3; ++k) {
        if (k) s += ",";
        s += "{\"output\":" + std::to_string(k + 2) + ",\"streaming\":" +
             ((processing_.load() && p_->zoneActive[k].load()) ? "true" : "false") + ",\"underruns\":0}";
    }
    return s + "]";
}

AetherChain& Engine::zoneChain(int k) { return p_->multi.chain(k); }

void Engine::setLiveUpsampleOptions(const audioopt::AudioOptions& opts) {
    Impl* p = p_.get();
    const audioopt::AudioOptions copy = opts;
    dispatch_async(p->queue, ^{
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: felmintavételezés beállítása");
        p->liveSavedOpts = copy;
        p->applyLiveUpsOpts();
    });
}

void Engine::setLiveQualityTier(int32_t tier) {
    Impl* p = p_.get();
    if (p->liveQualityTierSet.exchange(tier) == tier) return;
    dispatch_async(p->queue, ^{
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: minőségi fokozat");
        p->liveQualityTier = tier;
        p->applyLiveUpsOpts();
    });
}

bool Engine::liveUpsampleActive() const {
    return p_->liveUpsActive.load(std::memory_order_acquire);
}

livebridge::BridgeStatus Engine::liveUpsampleStatus() const {
    return p_->liveBridge.status();
}

load::BridgeCountersSnapshot Engine::liveBridgeLoadCounters() const noexcept { return p_->liveBridge.loadCountersSnapshot(); }

load::ThreadPairCpuSnapshot Engine::liveBridgeCpuSnapshot() const noexcept { return p_->liveBridge.bridgePairCpuSnapshot(); }

int Engine::liveBridgeThreadsInUse() const noexcept { return p_->liveBridge.threadsInUse(); }

int Engine::liveBridgePrecisionInUse() const noexcept { return p_->liveBridge.precisionInUse(); }

uint64_t Engine::zoneHelperStops() const noexcept {
    uint64_t sum = 0;
    for (int k = 1; k < multiout::kMaxOutputs; ++k) sum += p_->multi.chain(k).helperStops();
    return sum;
}

bool Engine::zoneHelperFallbackActive() const noexcept {
    for (int k = 1; k < multiout::kMaxOutputs; ++k) {
        if (p_->multi.chain(k).helperFallbackActive()) return true;
    }
    return false;
}

std::string Engine::liveUpsampleReason() const {
    std::lock_guard<std::mutex> lk(p_->infoMutex);
    return p_->liveUpsReason;
}

namespace {
AudioObjectPropertyAddress volAddr(AudioObjectPropertySelector sel, UInt32 element) {
    return AudioObjectPropertyAddress{ sel, kAudioObjectPropertyScopeOutput, element };
}
/** Az állítható hangerejű elemek: a fő elem, vagy ha az nincs, az 1. és a 2. csatorna. */
std::vector<UInt32> volumeElements(AudioObjectID dev) {
    std::vector<UInt32> el;
    auto settable = [&](UInt32 e) {
        const auto a = volAddr(kAudioDevicePropertyVolumeScalar, e);
        Boolean w = false;
        return AudioObjectHasProperty(dev, &a) && AudioObjectIsPropertySettable(dev, &a, &w) == noErr && w;
    };
    if (settable(kAudioObjectPropertyElementMain)) el.push_back(kAudioObjectPropertyElementMain);
    else for (UInt32 e : { 1u, 2u }) if (settable(e)) el.push_back(e);
    return el;
}
} // namespace

bool Engine::outputVolume(float& level, bool& muted) const {
    const AudioObjectID dev = p_->outputDev;
    if (dev == kAudioObjectUnknown) return false;
    const auto el = volumeElements(dev);
    if (el.empty()) return false;
    float sum = 0.0f;
    for (UInt32 e : el) {
        Float32 v = 0.0f;
        UInt32 size = sizeof(v);
        const auto a = volAddr(kAudioDevicePropertyVolumeScalar, e);
        if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, &v) != noErr) return false;
        sum += v;
    }
    level = sum / static_cast<float>(el.size());
    UInt32 m = 0, size = sizeof(m);
    const auto ma = volAddr(kAudioDevicePropertyMute, kAudioObjectPropertyElementMain);
    muted = AudioObjectHasProperty(dev, &ma) && AudioObjectGetPropertyData(dev, &ma, 0, nullptr, &size, &m) == noErr && m != 0;
    return true;
}

void Engine::setOutputVolume(float level, int mute) {
    const AudioObjectID dev = p_->outputDev;
    if (dev == kAudioObjectUnknown) return;
    if (level >= 0.0f) {
        Float32 v = std::clamp(level, 0.0f, 1.0f);
        for (UInt32 e : volumeElements(dev)) {
            const auto a = volAddr(kAudioDevicePropertyVolumeScalar, e);
            AudioObjectSetPropertyData(dev, &a, 0, nullptr, sizeof(v), &v);
        }
    }
    if (mute >= 0) {
        UInt32 m = mute ? 1 : 0;
        const auto ma = volAddr(kAudioDevicePropertyMute, kAudioObjectPropertyElementMain);
        if (AudioObjectHasProperty(dev, &ma)) AudioObjectSetPropertyData(dev, &ma, 0, nullptr, sizeof(m), &m);
    }
}

void Engine::setLiveCapEnabled(bool on) {
    chain.setLiveCap(on);
    p_->multi.setLiveCap(on);
}

bool Engine::readLiveSources(std::vector<livesrc::Source>& out) {
    out.clear();
#if AQ_HAVE_TAP_SDK
    if (@available(macOS 14.2, *)) {
        @autoreleasepool {
            const auto a = addr(kAudioHardwarePropertyProcessObjectList);
            UInt32 size = 0;
            if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr) return false;
            std::vector<AudioObjectID> procs(size / sizeof(AudioObjectID) + 8);   // közben új folyamat is jöhet
            size = static_cast<UInt32>(procs.size() * sizeof(AudioObjectID));
            if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, procs.data()) != noErr) return false;
            procs.resize(size / sizeof(AudioObjectID));
            for (const AudioObjectID p : procs) {
                UInt32 on = 0;
                pid_t pid = -1;
                if (!getProp(p, kAudioProcessPropertyIsRunningOutput, on) || on == 0) continue;   // közben kiléphetett
                if (!getProp(p, kAudioProcessPropertyPID, pid) || pid == getpid()) continue;
                CFStringRef ref = nullptr;
                std::string bundle;
                if (getProp(p, kAudioProcessPropertyBundleID, ref) && ref) {
                    NSString* b = (__bridge_transfer NSString*)ref;
                    bundle = b.UTF8String ? b.UTF8String : "";
                }
                std::string browser = livesrc::browserFromBundleId(bundle);
                if (livesrc::appKey(bundle) == livesrc::kWebKitAudioBundle &&
                    [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.Safari"].count == 0)
                    browser.clear();
                livesrc::Source s;
                NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
                NSString* name = browser == "safari" ? @"Safari" : app.localizedName;
                s.name = name.UTF8String ? name.UTF8String : bundle;
                s.binary = !browser.empty() ? browser : s.name;
                s.sounding = true;
                if (const char* t = livesrc::browserTitle(browser)) s.name = t;   // a segédfolyamat neve helyett
                if (!s.name.empty()) out.push_back(std::move(s));
            }
        }
        return true;
    }
#endif
    return false;
}

void Engine::setBufferFrames(uint32_t frames) {
    wantFrames_ = frames;
    Impl* p = p_.get();
    dispatch_async(p->queue, ^{
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: pufferméret");
        p->applyBufferFrames();
    });
}

void Engine::start() {
    Impl* p = p_.get();
    dispatch_async(p->queue, ^{
        if (p->started) return;
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: indulás");
        p->listenSystem();
        p->startOnQueue();
    });
}

void Engine::retry() {
    Impl* p = p_.get();
    dispatch_async(p->queue, ^{
        if (!p->started || processing_.load() || p->waitingForPermission) return;
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: újrapróbálás");
        if (tapApiAvailable() && p->tapDenied && tccPreflight() == Tcc::Authorized) p->tapDenied = false;
        p->rebuild();
    });
}

bool Engine::stop(double maxSec) {
    Impl* p = p_.get();
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    dispatch_async(p->queue, ^{
        {
            const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: leállítás");
            p->started = false;
            p->unlistenSystem();
            p->teardown();
            p->releaseMute();
            p->restoreSystemDefault();
        }
        dispatch_semaphore_signal(done);
    });
    const auto within = [&](double sec) {
        return dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(sec * 1e9))) == 0;
    };
    if (maxSec <= 0.0) {
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        return true;
    }
    if (within(maxSec)) return true;
    if (p->weSetDefault.load()) {
        // BlackHole módban a rendszer kimenete a program nélkül némán maradna: a visszaállítás a sor helyett külön szálon,
        // mert ez a hívás is várhat a hangkiszolgálóra
        dispatch_semaphore_t restored = dispatch_semaphore_create(0);
        std::thread([p, restored] {
            p->restoreSystemDefault();
            dispatch_semaphore_signal(restored);
        }).detach();
        dispatch_semaphore_wait(restored, dispatch_time(DISPATCH_TIME_NOW, 1'000'000'000LL));
    }
    return false;
}

bool Engine::stalled() const { return !processing_.load() && p_->watch.stuck(10.0); }

std::string Engine::outputDiagJson(bool playerExclusive) const {
    aq::iostart::OutputDiag d;
    {
        std::lock_guard<std::mutex> lk(p_->diagMutex);
        d = p_->diag;
    }
    // A megosztott módú lejátszó saját AudioUnittal mindig a rendszer alapértelmezett kimenetére szól
    // (player_output_coreaudio.hpp: DefaultOutput AudioUnit), a kizárólagos mód saját kimenettel (hog mode)
    d.playerOutput = playerExclusive ? "exclusive" : "system_default";
    return aq::iostart::toJsonFields(d);
}

std::vector<OutputDevice> Engine::outputDevices() const {
    std::vector<OutputDevice> v;
    const AudioObjectID def = defaultOutputDevice();
    for (AudioObjectID d : allDevices()) {
        if (!isUsableOutput(d)) continue;
        v.push_back({ deviceUid(d), deviceName(d), d == def, deviceKind(d) });
    }
    return v;
}

std::string Engine::selectedOutputUid() const {
    std::lock_guard<std::mutex> lk(p_->infoMutex);
    return p_->selectedUidCopy;
}

std::string Engine::activeOutputUid() const {
    std::lock_guard<std::mutex> lk(p_->infoMutex);
    return p_->activeUid;
}

std::string Engine::activeOutputName() const {
    std::lock_guard<std::mutex> lk(p_->infoMutex);
    return p_->activeName;
}

std::string Engine::sourceName() const {
    std::lock_guard<std::mutex> lk(p_->infoMutex);
    return p_->sourceName;
}

void Engine::setOutput(const std::string& uid) {
    Impl* p = p_.get();
    const std::string u = uid;
    dispatch_async(p->queue, ^{
        const aq::wd::QueueWatch::Task task(p->watch, "mac-engine: kimenetváltás");
        p->selectedUid = u;
        p->lockedUid.clear();
        {
            std::lock_guard<std::mutex> lk(p->infoMutex);
            p->selectedUidCopy = u;
        }
        p->rebuild();
    });
}

} // namespace ee_analyzer::mac
