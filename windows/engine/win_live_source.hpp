#pragma once
/**
 * @file win_live_source.hpp
 * @brief Melyik program ad most hangot (Windows): az alapértelmezett kimenet hangmunkamenetei, az élő korlát döntéséhez.
 *
 * Az Equalizer APO pluginja már csak a kevert hangot látja, a programot nem; a Windows viszont munkamenetenként
 * megmondja a folyamatot, az állapotot és a pillanatnyi csúcsszintet. „Minden hang” módban az alapértelmezett kimenet a
 * virtuális kábel, ezért ugyanez a lekérdezés jó. Csak olvas: hangfolyamot nem nyit, és semmit nem állít.
 *
 * Szólónak az számít, amelyik munkamenet aktív és hallható (kAudiblePeak fölött): a néma lap és a szüneteltetett videó
 * nem. A kimenet hangját lehallgató program (a motor vízesése, képernyőfelvevő) is munkamenetet kap, a teljes kevert hang
 * szintjével, vagyis mindig szólni látszana: ezek kimaradnak (listensToOutput). A beépített lejátszóról a motor tudja,
 * hogy szól-e, és maga adja hozzá.
 */
#include <windows.h>
#include <audiopolicy.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "live_source.hpp"
#include "wasapi_loopback.hpp"

namespace ee_analyzer::win {

static const IID kIID_IAudioSessionManager2 = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
static const IID kIID_IAudioSessionControl2 = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
static const IID kIID_IAudioMeterInformation = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

/** Az IAudioMeterInformation első metódusa (a MinGW fejlécei csak a nevét ismerik; a többi metódus nem kell). */
struct AudioMeter : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
};

/** A saját ablak programja (AqulifyGui.exe): a videólejátszó hangja innen szól. */
constexpr const char* kOwnWindowKey = "aqulifygui";

/** Ennél halkabb csúcs (−80 dBFS) csendnek számít. */
constexpr float kAudiblePeak = 1e-4f;
/** A szintek lekérdezésének üteme, amíg fut valamelyik program hangfolyama: a rövid késés fél másodpercen belül beáll. */
constexpr std::chrono::milliseconds kLiveSourcePoll{250};
/** Álló hangfolyamoknál a feloldás kivárásához; ha az sem fut, a szál a Windows értesítésére vár. */
constexpr std::chrono::milliseconds kLiveSourceSettlePoll{1000};
/** Tartalék az elveszett értesítésre. */
constexpr std::chrono::milliseconds kLiveSourceFallback{60000};

/** A program neve útvonal és „.exe” nélkül, az eredeti betűkkel (a felületnek; a livesrc::appKey kisbetűsíti). */
inline std::wstring programStem(const std::wstring& path) {
    const size_t sl = path.find_last_of(L"\\/");
    std::wstring s = sl == std::wstring::npos ? path : path.substr(sl + 1);
    if (s.size() > 4 && _wcsicmp(s.c_str() + s.size() - 4, L".exe") == 0) s.resize(s.size() - 4);
    return s;
}

/** A kimenetet lehallgató programok (a nevük kisbetűvel): a munkamenetük a mások hangját mutatja. */
inline bool listensToOutput(const std::string& key) {
    return key == "aqulify" || key == "obs64" || key == "obs32";
}

/** A figyelő szál ébresztése (a Windows értesítései és a motor saját szálairól). */
struct LiveSourceWake {
    std::mutex mu;
    std::condition_variable cv;
    bool quit = false, woken = false, relist = true;   // relist: új munkamenet vagy kimenet, a listát újra kell kérni
    void signal(bool list) {
        {
            std::lock_guard<std::mutex> lk(mu);
            woken = true;
            relist = relist || list;
        }
        cv.notify_all();
    }
};

/** A Windows hang-értesítései: csak ébreszt, a lekérdezés mindig a figyelő szálon fut. A COM számolja a hivatkozásait. */
class LiveSourceEvents final : public IAudioSessionEvents, public IAudioSessionNotification, public IMMNotificationClient {
public:
    explicit LiveSourceEvents(std::shared_ptr<LiveSourceWake> w) : wake_(std::move(w)) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == __uuidof(IAudioSessionEvents) || iid == __uuidof(IUnknown)) *out = static_cast<IAudioSessionEvents*>(this);
        else if (iid == __uuidof(IAudioSessionNotification)) *out = static_cast<IAudioSessionNotification*>(this);
        else if (iid == __uuidof(IMMNotificationClient)) *out = static_cast<IMMNotificationClient*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnStateChanged(AudioSessionState) override { wake_->signal(false); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSessionDisconnected(AudioSessionDisconnectReason) override { wake_->signal(true); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl*) override { wake_->signal(true); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) wake_->signal(true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDisplayNameChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnIconPathChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSimpleVolumeChanged(float, WINBOOL, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnChannelVolumeChanged(DWORD, float[], DWORD, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnGroupingParamChanged(LPCGUID, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    ~LiveSourceEvents() = default;
    std::shared_ptr<LiveSourceWake> wake_;
    std::atomic<ULONG> refs_{1};
};

/** Az alapértelmezett kimenet hangot adó programjai. Egy szálról használható, ahol a COM (MTA) él. */
class LiveSourceReader {
public:
    explicit LiveSourceReader(std::shared_ptr<LiveSourceWake> wake) : events_(new LiveSourceEvents(std::move(wake))) {}
    ~LiveSourceReader() {
        drop();
        if (en_) en_->UnregisterEndpointNotificationCallback(events_);
        events_->Release();
    }
    LiveSourceReader(const LiveSourceReader&) = delete;
    LiveSourceReader& operator=(const LiveSourceReader&) = delete;

    /** @return false: nincs kimenet, vagy a lekérdezés nem sikerült (ilyenkor nincs felismerés). */
    bool read(std::vector<livesrc::Source>& out, bool relist) {
        out.clear();
        running_ = false;
        if ((relist || !mgr_) && !list()) return false;
        for (Session& s : sessions_) {
            AudioSessionState st = AudioSessionStateInactive;
            if (FAILED(s.control->GetState(&st)) || st == AudioSessionStateExpired) continue;
            livesrc::Source src;
            src.name = src.binary = s.name;
            const std::string key = livesrc::appKey(src.binary);
            if (const char* t = livesrc::browserTitle(key)) src.name = t;   // „msedge” helyett „Edge”
            else if (key == kOwnWindowKey) src.name = livesrc::kOwnVideoName;   // a saját ablak hangja a film
            if (st == AudioSessionStateActive) {
                float peak = 0.0f;
                src.sounding = s.meter && SUCCEEDED(s.meter->GetPeakValue(&peak)) && peak > kAudiblePeak;
                running_ = true;
            }
            out.push_back(std::move(src));
        }
        return true;
    }
    /** Fut-e valamelyik program hangfolyama (akár néma jellel); ha nem, a szinteket nincs miért kérdezni. */
    bool running() const { return running_; }

private:
    struct Session {
        ComPtr<IAudioSessionControl> control;
        ComPtr<AudioMeter> meter;
        std::string name;
    };

    void drop() {
        for (Session& s : sessions_) if (s.control) s.control->UnregisterAudioSessionNotification(events_);
        sessions_.clear();
        if (mgr_) mgr_->UnregisterSessionNotification(events_);
        mgr_.reset();
    }

    /** A kimenet és a munkamenetek listája; ettől kezdve a Windows szól a változásukról. */
    bool list() {
        drop();
        if (!en_) {
            if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                        reinterpret_cast<void**>(en_.put()))))
                return false;
            en_->RegisterEndpointNotificationCallback(events_);
        }
        ComPtr<IMMDevice> dev;
        ComPtr<IAudioSessionEnumerator> all;
        int n = 0;
        if (FAILED(en_->GetDefaultAudioEndpoint(eRender, eConsole, dev.put())) || !dev ||
            FAILED(dev->Activate(kIID_IAudioSessionManager2, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr_.put()))) || !mgr_)
            return false;
        mgr_->RegisterSessionNotification(events_);   // a lista előtt: ami közben indul, arról értesítés jön
        if (FAILED(mgr_->GetSessionEnumerator(all.put())) || !all || FAILED(all->GetCount(&n))) {
            drop();
            return false;
        }
        for (int i = 0; i < n; ++i) {
            auto s = std::make_unique<Session>();
            ComPtr<IAudioSessionControl2> c2;
            DWORD pid = 0;
            if (FAILED(all->GetSession(i, s->control.put())) || !s->control) continue;
            if (FAILED(s->control->QueryInterface(kIID_IAudioSessionControl2, reinterpret_cast<void**>(c2.put()))) || !c2) continue;
            if (c2->IsSystemSoundsSession() == S_OK || FAILED(c2->GetProcessId(&pid)) || pid == 0 || pid == GetCurrentProcessId()) continue;
            s->name = processName(pid);
            if (s->name.empty() || listensToOutput(livesrc::appKey(s->name))) continue;
            s->control->QueryInterface(kIID_IAudioMeterInformation, reinterpret_cast<void**>(s->meter.put()));
            s->control->RegisterAudioSessionNotification(events_);
            sessions_.emplace_back();
            std::swap(sessions_.back().control.p, s->control.p);
            std::swap(sessions_.back().meter.p, s->meter.p);
            sessions_.back().name = s->name;
        }
        return true;
    }

    static std::string processName(DWORD pid) {
        std::string name;
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[1024];
            DWORD n = 1024;
            if (QueryFullProcessImageNameW(h, 0, path, &n)) name = wideToUtf8(programStem(std::wstring(path, n)));
            CloseHandle(h);
        }
        return name;
    }
    static std::string wideToUtf8(const std::wstring& w) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    ComPtr<IMMDeviceEnumerator> en_;
    ComPtr<IAudioSessionManager2> mgr_;
    std::list<Session> sessions_;   // a ComPtr nem mozgatható: a lista a helyén hagyja
    LiveSourceEvents* events_;
    bool running_ = false;
};

/**
 * Háttérszál: átadja a hangforrásokat (GetTickCount64-idővel). Csak akkor jár ütemre, amíg valamelyik program hangfolyama fut,
 * vagy a feloldás ideje telik; csendben a Windows értesítésére ébred. Ha a needed hamis (kézi mód, vagy a lánc késése a
 * korlát alatt van), nem kérdez, amíg a recheck() nem szól. A stop() megvárja.
 */
class LiveSourceWatch {
public:
    using Sink = std::function<void(int64_t nowMs, bool ok, const std::vector<livesrc::Source>&)>;
    ~LiveSourceWatch() { stop(); }

    void start(Sink sink, std::function<bool()> needed, std::function<bool()> pending) {
        if (thread_.joinable()) return;
        thread_ = std::thread([this, w = wake_, sink = std::move(sink), needed = std::move(needed), pending = std::move(pending)] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            {
                std::unique_ptr<LiveSourceReader> reader;   // a COM-objektumok a CoUninitialize előtt szűnnek meg
                std::vector<livesrc::Source> src;
                for (;;) {
                    paused_.store(true, std::memory_order_seq_cst);   // a needed() előtt: a közben jövő recheck() ébresszen
                    if (!needed()) {
                        if (reader) {
                            reader.reset();   // az értesítések is leállnak
                            sink(static_cast<int64_t>(GetTickCount64()), true, {});
                        }
                        if (!wait(*w, kLiveSourceFallback)) break;
                        continue;
                    }
                    paused_.store(false, std::memory_order_seq_cst);
                    bool relist = false;
                    {
                        std::lock_guard<std::mutex> lk(w->mu);
                        relist = w->relist;
                        w->relist = false;
                    }
                    if (!reader) { reader = std::make_unique<LiveSourceReader>(w); relist = true; }
                    const bool ok = reader->read(src, relist);
                    reads_.fetch_add(1, std::memory_order_relaxed);
                    sink(static_cast<int64_t>(GetTickCount64()), ok, src);
                    if (!wait(*w, reader->running() ? kLiveSourcePoll : pending() ? kLiveSourceSettlePoll : kLiveSourceFallback)) break;
                }
            }
            if (SUCCEEDED(com)) CoUninitialize();
        });
    }
    /** A lánc vagy az üzemmód változott (bármely szálról): a szüneteltetett figyelő nézze meg újra, kell-e. */
    void recheck() { if (paused_.load(std::memory_order_seq_cst)) wake_->signal(false); }
    void stop() {
        {
            std::lock_guard<std::mutex> lk(wake_->mu);
            wake_->quit = true;
        }
        wake_->cv.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    /** Ennyiszer kérdezett (a próbaprogramnak). */
    uint64_t reads() const { return reads_.load(std::memory_order_relaxed); }

private:
    /** @return false: leállás. */
    static bool wait(LiveSourceWake& w, std::chrono::milliseconds ms) {
        std::unique_lock<std::mutex> lk(w.mu);
        w.cv.wait_for(lk, ms, [&] { return w.quit || w.woken; });
        w.woken = false;
        return !w.quit;
    }

    std::shared_ptr<LiveSourceWake> wake_ = std::make_shared<LiveSourceWake>();
    std::atomic<bool> paused_{true};
    std::atomic<uint64_t> reads_{0};
    std::thread thread_;
};

} // namespace ee_analyzer::win
