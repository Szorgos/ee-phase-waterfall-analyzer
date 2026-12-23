#pragma once
/**
 * @file audio_service.hpp
 * @brief A Windows hangszolgáltatás (Audiosrv) újraindítása a tőle függő szolgáltatásokkal együtt.
 *
 * Az Audiosrv nem állítható le, amíg fut tőle függő szolgáltatás (pl. a Realtek hangszolgáltatása): a leállítás
 * ERROR_DEPENDENT_SERVICES_RUNNING hibát ad. Ezért előbb a futó függőket állítjuk le.
 *
 * A legfontosabb szabály: a gép egyetlen ágon sem maradhat hang nélkül. Bármi bukik el, a végén az Audiosrv és minden
 * általunk leállított szolgáltatás visszaindul (restart: a visszaindító rész minden kilépési út előtt lefut). Olyan
 * szolgáltatást, amely nem lenne visszaindítható (letiltott indítás), le sem állítunk. Minden várakozás korlátos.
 */
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace aether_setup::audiosvc {

constexpr const wchar_t* kAudioService = L"Audiosrv";
constexpr const wchar_t* kAudioHost = L"audiodg.exe";

constexpr DWORD kStopTimeoutMs = 15000;         // egy szolgáltatás leállása
constexpr DWORD kStartTimeoutMs = 20000;        // egy függő szolgáltatás visszaindulása
constexpr DWORD kAudioStartTimeoutMs = 60000;   // az Audiosrv visszaindulása: ezen múlik a hang, ezért tovább próbáljuk
constexpr DWORD kHostTimeoutMs = 5000;          // a régi audiodg.exe kilépése

/** A szolgáltatáskezelő hívásai; a teszt lecseréli őket. A DWORD-ot adók 0-val jelzik a sikert, különben hibakóddal. */
struct Ops {
    /** Az Audiosrv-tól (közvetve is) függő, nem leállt szolgáltatások, abban a sorrendben, ahogy le kell állítani őket. */
    std::function<DWORD(std::vector<std::wstring>&)> activeDependents;
    std::function<bool(const std::wstring&)> canStart;   // visszaindítható-e (az indítása nincs letiltva)
    std::function<DWORD(const std::wstring&)> stop;
    std::function<DWORD(const std::wstring&)> start;
    std::function<DWORD(const std::wstring&)> state;     // SERVICE_RUNNING, SERVICE_STOPPED …; 0: nem olvasható le
    std::function<std::vector<DWORD>()> audioHosts;      // a futó audiodg.exe folyamatok azonosítói
    std::function<void(DWORD)> sleep;
    std::function<ULONGLONG()> now;                      // ezredmásodperc
};

/** Az első hiba helye és kódja; ok: a hangszolgáltatás tényleg újraindult, és minden leállított szolgáltatás fut. */
struct Result {
    bool ok = true;
    std::wstring what;
    DWORD error = 0;
};

/** Leállítás és a leállás megvárása. 0: a szolgáltatás áll. */
inline DWORD stopAndWait(const Ops& ops, const std::wstring& name) {
    const ULONGLONG end = ops.now() + kStopTimeoutMs;
    bool asked = false;
    for (;;) {
        if (ops.state(name) == SERVICE_STOPPED) return 0;
        if (!asked) {
            const DWORD e = ops.stop(name);
            if (e == ERROR_SERVICE_NOT_ACTIVE) return 0;
            if (e == 0) asked = true;
            else if (e != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) return e;   // az utóbbi: épp indul vagy leáll, újrapróbáljuk
        }
        if (ops.now() >= end) return ERROR_SERVICE_REQUEST_TIMEOUT;
        ops.sleep(100);
    }
}

/** Indítás, amíg fut (újrapróbálva a határidőig). 0: a szolgáltatás fut. */
inline DWORD ensureRunning(const Ops& ops, const std::wstring& name, DWORD timeoutMs) {
    const ULONGLONG end = ops.now() + timeoutMs;
    DWORD last = ERROR_SERVICE_REQUEST_TIMEOUT;
    for (;;) {
        const DWORD s = ops.state(name);
        if (s == SERVICE_RUNNING || s == SERVICE_PAUSED) return 0;
        if (s == SERVICE_STOPPED || s == 0) {
            const DWORD e = ops.start(name);
            if (e == ERROR_SERVICE_ALREADY_RUNNING && s == 0) return 0;   // az állapota nem olvasható, de fut
            if (e != 0 && e != ERROR_SERVICE_ALREADY_RUNNING) last = e;
        }
        if (ops.now() >= end) return last;
        ops.sleep(s == SERVICE_STOPPED ? 250 : 100);
    }
}

/** Az Audiosrv újraindítása a futó függő szolgáltatásokkal együtt. */
inline Result restart(const Ops& ops) {
    Result r;
    auto fail = [&r](const std::wstring& what, DWORD error) {
        if (r.ok) r = { false, what, error };
    };
    const std::vector<DWORD> oldHosts = ops.audioHosts();
    std::vector<std::wstring> touched;   // amit leállítunk; a kérés ELŐTT kerül ide, így egy elhúzódó leállás után is visszaindul
    bool down = false;
    // Ha a leállítások közben új függő szolgáltatás indul el, az Audiosrv még nem áll le: ilyenkor újrakezdjük
    for (int round = 0; round < 3 && !down; ++round) {
        std::vector<std::wstring> deps;
        if (const DWORD e = ops.activeDependents(deps)) { fail(kAudioService, e); break; }
        std::vector<std::wstring> all = deps;
        all.push_back(kAudioService);
        const auto locked = std::find_if(all.begin(), all.end(), [&](const std::wstring& n) { return !ops.canStart(n); });
        if (locked != all.end()) { fail(*locked, ERROR_SERVICE_DISABLED); break; }

        DWORD e = 0;
        for (const auto& d : deps) {
            if (std::find(touched.begin(), touched.end(), d) == touched.end()) touched.push_back(d);
            if ((e = stopAndWait(ops, d)) != 0) { fail(d, e); break; }
        }
        if (e) break;
        e = stopAndWait(ops, kAudioService);
        if (e == 0) down = true;
        else if (e != ERROR_DEPENDENT_SERVICES_RUNNING || round == 2) { fail(kAudioService, e); break; }
    }
    if (down) {
        // A régi plugint az audiodg.exe tartja betöltve: csak akkor cserélődik le, ha ez a folyamat is kilépett
        const ULONGLONG end = ops.now() + kHostTimeoutMs;
        for (;;) {
            const std::vector<DWORD> hosts = ops.audioHosts();
            const bool old = std::any_of(oldHosts.begin(), oldHosts.end(),
                                         [&](DWORD id) { return std::find(hosts.begin(), hosts.end(), id) != hosts.end(); });
            if (!old) break;
            if (ops.now() >= end) { fail(kAudioHost, ERROR_TIMEOUT); break; }
            ops.sleep(100);
        }
    }

    // Visszaindítás: mindig lefut, bármi történt fent. Előbb a hang, utána a függők, a leállítás fordított sorrendjében
    if (const DWORD e = ensureRunning(ops, kAudioService, kAudioStartTimeoutMs)) fail(kAudioService, e);
    for (auto it = touched.rbegin(); it != touched.rend(); ++it)
        if (const DWORD e = ensureRunning(ops, *it, kStartTimeoutMs)) fail(*it, e);
    return r;
}

// ------------------------------------------------------------------ a valódi hívások

/** Egy szolgáltatás megnyitva; a destruktor bezárja. */
class Service {
public:
    Service(const std::wstring& name, DWORD access) {
        scm_ = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (scm_) svc_ = OpenServiceW(scm_, name.c_str(), access);
        if (!svc_) error_ = GetLastError();
    }
    ~Service() {
        if (svc_) CloseServiceHandle(svc_);
        if (scm_) CloseServiceHandle(scm_);
    }
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;
    SC_HANDLE get() const { return svc_; }
    DWORD error() const { return error_; }

private:
    SC_HANDLE scm_ = nullptr, svc_ = nullptr;
    DWORD error_ = 0;
};

inline DWORD systemActiveDependents(std::vector<std::wstring>& out) {
    out.clear();
    const Service s(kAudioService, SERVICE_ENUMERATE_DEPENDENTS);
    if (!s.get()) return s.error();
    DWORD bytes = 0, count = 0;
    std::vector<BYTE> buf;
    for (int i = 0; i < 5; ++i) {   // közben nőhet a lista
        if (EnumDependentServicesW(s.get(), SERVICE_ACTIVE, buf.empty() ? nullptr : reinterpret_cast<ENUM_SERVICE_STATUSW*>(buf.data()),
                                   static_cast<DWORD>(buf.size()), &bytes, &count)) {
            // A rendszer az indítási sorrend fordítottjában adja: ebben a sorrendben kell leállítani őket
            const auto* e = reinterpret_cast<const ENUM_SERVICE_STATUSW*>(buf.data());
            for (DWORD k = 0; k < count; ++k) out.push_back(e[k].lpServiceName);
            return 0;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_MORE_DATA) return err;
        buf.assign(bytes, 0);
    }
    return ERROR_MORE_DATA;
}

inline bool systemCanStart(const std::wstring& name) {
    const Service s(name, SERVICE_QUERY_CONFIG);
    if (!s.get()) return false;
    DWORD bytes = 0;
    QueryServiceConfigW(s.get(), nullptr, 0, &bytes);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return false;
    std::vector<BYTE> buf(bytes);
    auto* c = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(s.get(), c, bytes, &bytes) || c->dwStartType == SERVICE_DISABLED) return false;
    // Az indítás joga is kell: ha nincs meg, nem állítjuk le
    return Service(name, SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS).get() != nullptr;
}

inline DWORD systemStop(const std::wstring& name) {
    const Service s(name, SERVICE_STOP);
    if (!s.get()) return s.error();
    SERVICE_STATUS st{};
    return ControlService(s.get(), SERVICE_CONTROL_STOP, &st) ? 0 : GetLastError();
}

inline DWORD systemStart(const std::wstring& name) {
    const Service s(name, SERVICE_START);
    if (!s.get()) return s.error();
    return StartServiceW(s.get(), 0, nullptr) ? 0 : GetLastError();
}

inline DWORD systemState(const std::wstring& name) {
    const Service s(name, SERVICE_QUERY_STATUS);
    SERVICE_STATUS st{};
    return s.get() && QueryServiceStatus(s.get(), &st) ? st.dwCurrentState : 0;
}

inline std::vector<DWORD> systemAudioHosts() {
    std::vector<DWORD> ids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return ids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (_wcsicmp(pe.szExeFile, kAudioHost) == 0) ids.push_back(pe.th32ProcessID);
    CloseHandle(snap);
    return ids;
}

inline Ops systemOps() {
    return { &systemActiveDependents, &systemCanStart, &systemStop, &systemStart, &systemState, &systemAudioHosts,
             [](DWORD ms) { Sleep(ms); }, [] { return GetTickCount64(); } };
}

} // namespace aether_setup::audiosvc
