#pragma once
/**
 * @file open_files_win.hpp
 * @brief „Megnyitás ezzel”: a parancssorból kapott fájlok ellenőrzése, és átadásuk a már futó ablaknak (WM_COPYDATA).
 *
 * Csak létező fájl megy át, ismert kiterjesztéssel, „X:\…” vagy „\\gép\megosztás\…” alakban; eszközútvonal (\\?\, \\.\) és
 * webcím nem, a webes megosztás (\\gép@port\…) sem. A küldő és a fogadó is ellenőriz: a fogadó nem bízhat a küldőben, mert
 * ugyanazon az asztalon más program is küldhet ilyet. Az útvonal naplóba nem kerül.
 *
 * Az alak ellenőrzése (wellFormed) nem nyúl a fájlhoz. Hogy létezik-e, azt mindig külön szál nézi meg (Checker): egy nem
 * válaszoló hálózati tároló másodpercekre megakasztaná az ablakot.
 */
#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio_types.hpp"
#include "video_types.hpp"

namespace aq_open {

inline constexpr ULONG_PTR kCopyId = 0x4E504F51;   // „QOPN”: a mi üzenetünk
inline constexpr size_t kMaxFiles = 200, kMaxPath = 4096, kMaxChars = 512 * 1024;

inline std::string utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/** „\\gép\megosztás\fájl” alakú-e; webes megosztás és eszközútvonal nem. */
inline bool isShare(const std::wstring& p) {
    if (p.rfind(L"\\\\", 0) != 0) return false;
    const size_t host = p.find(L'\\', 2), share = host == std::wstring::npos ? host : p.find(L'\\', host + 1);
    if (share == std::wstring::npos || host == 2 || share == host + 1 || share + 1 >= p.size()) return false;
    const std::wstring name = p.substr(2, host - 2);
    return name != L"?" && name != L"." && name.find(L'@') == std::wstring::npos;
}

/** Megnyitható alakú-e: feloldott, helyi vagy megosztott útvonal egy zene- vagy filmfájlra. A fájlhoz nem nyúl. */
inline bool wellFormed(const std::wstring& p) {
    if (p.size() < 4 || p.size() > kMaxPath) return false;
    const bool drive = ((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z')) && p[1] == L':' && p[2] == L'\\';
    if (!drive && !isShare(p)) return false;
    for (size_t i = 2; i < p.size(); ++i)
        if (p[i] < 0x20 || wcschr(L":/*?\"<>|", p[i])) return false;   // a „:” más adatfolyamot jelölne
    std::vector<wchar_t> full(kMaxPath + 1);
    const DWORD n = GetFullPathNameW(p.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (n == 0 || n >= full.size() || p != std::wstring(full.data(), n)) return false;   // „..” és társai
    const std::string name = utf8(p);
    return ee_analyzer::player::isVideoFile(name) || ee_analyzer::player::isAudioFile(name);
}

/** Létezik-e fájlként. Hálózati útvonalnál sokáig tarthat: csak külön szálon. */
inline bool existsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE));
}

struct Request {
    std::vector<std::wstring> files;
    bool asked = false;   // fájllal indították; ha a files üres, egyiket sem lehet megnyitni
};

/** A program paraméterei közül a megnyitható alakú fájlok; a „--” kezdetűek kapcsolók. */
inline Request fromArgs(int argc, wchar_t** argv) {
    Request r;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i] ? argv[i] : L"";
        if (a.empty() || a.rfind(L"--", 0) == 0) continue;
        r.asked = true;
        std::vector<wchar_t> full(kMaxPath + 1);
        const DWORD n = GetFullPathNameW(a.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
        if (n == 0 || n >= full.size()) continue;
        const std::wstring p(full.data(), n);
        if (r.files.size() < kMaxFiles && wellFormed(p)) r.files.push_back(p);
    }
    return r;
}

/** Az üzenet tartalma: a fájlok egymás után, mindegyik nullával zárva; üres lista: egy nulla. */
inline std::wstring pack(const std::vector<std::wstring>& files) {
    std::wstring s;
    for (const auto& f : files) { s += f; s += L'\0'; }
    if (s.empty()) s += L'\0';
    return s;
}

/** Idegen üzenet, rossz méret vagy lezárás: false. A nem megfelelő alakú útvonalak kimaradnak. */
inline bool unpack(const COPYDATASTRUCT* c, Request& r) {
    r = {};
    if (!c || c->dwData != kCopyId || !c->lpData || c->cbData < sizeof(wchar_t) || c->cbData % sizeof(wchar_t) || c->cbData > kMaxChars * sizeof(wchar_t)) return false;
    const std::wstring s(static_cast<const wchar_t*>(c->lpData), c->cbData / sizeof(wchar_t));
    if (s.back() != L'\0') return false;
    r.asked = true;
    for (size_t b = 0; b < s.size() && r.files.size() < kMaxFiles;) {
        const size_t e = s.find(L'\0', b);
        if (e > b && wellFormed(s.substr(b, e - b))) r.files.push_back(s.substr(b, e - b));
        b = e + 1;
    }
    return true;
}

/** Az ablak ugyanazé a felhasználóé-e, mint ez a folyamat. (A küldő azonosítóját a küldő adja: tájékoztató erejű.) */
inline bool sameUser(HWND w) {
    struct User {
        std::vector<BYTE> b;
        PSID sid() { return b.empty() ? nullptr : reinterpret_cast<TOKEN_USER*>(b.data())->User.Sid; }
        explicit User(HANDLE process) {
            HANDLE t = nullptr;
            DWORD n = 0;
            if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return;
            GetTokenInformation(t, TokenUser, nullptr, 0, &n);
            b.resize(n);
            if (n == 0 || !GetTokenInformation(t, TokenUser, b.data(), n, &n)) b.clear();
            CloseHandle(t);
        }
    };
    DWORD pid = 0;
    if (!w || !GetWindowThreadProcessId(w, &pid) || !pid) return false;
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    User other(p), own(GetCurrentProcess());
    CloseHandle(p);
    return other.sid() && own.sid() && EqualSid(other.sid(), own.sid());
}

/** Átadás a futó ablaknak; true: átvette. */
inline bool send(HWND target, const std::vector<std::wstring>& files) {
    std::wstring s = pack(files);
    COPYDATASTRUCT c{ kCopyId, static_cast<DWORD>(s.size() * sizeof(wchar_t)), s.data() };
    // a fogadó ebből tudja, melyik folyamat küldte
    const HWND self = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    DWORD_PTR taken = 0;
    const LRESULT ok = SendMessageTimeoutW(target, WM_COPYDATA, reinterpret_cast<WPARAM>(self), reinterpret_cast<LPARAM>(&c), SMTO_ABORTIFHUNG, 5000, &taken);
    if (self) DestroyWindow(self);
    return ok && taken == TRUE;
}

/** A lapnak átadott alak, „Megnyitás ezzel” és behúzás után is. A quote az útvonal JSON-alakja. */
template <class Quote>
std::string filesJson(const std::vector<std::wstring>& files, bool add, bool refused, Quote&& quote) {
    std::string s = "{\"files\":[";
    for (size_t i = 0; i < files.size(); ++i)
        s += (i ? ",{\"path\":" : "{\"path\":") + quote(files[i]) + ",\"kind\":\"" + (ee_analyzer::player::isVideoFile(utf8(files[i])) ? "video" : "music") + "\"}";
    return s + "],\"add\":" + (add ? "true" : "false") + ",\"refused\":" + (refused ? "true" : "false") + "}";
}

/**
 * A fájlok létezésének ellenőrzése, kérésenként külön szálon. Ha kész, a target ablak a message üzenetet kapja (tartalom
 * nélkül, így idegen üzenet legfeljebb egy üres átvételt okoz), és a collect() adja át az eredményt. A szál a bezárást sem
 * tartja fel: csak a közös, önállóan élő eredménylistához nyúl.
 */
class Checker {
public:
    void start(HWND target, UINT message, Request r, std::function<bool(const std::wstring&)> exists = existsFile) {
        std::thread([done = done_, target, message, r = std::move(r), exists = std::move(exists)]() mutable {
            std::erase_if(r.files, [&](const std::wstring& f) { return !exists(f); });
            { std::lock_guard<std::mutex> l(done->m); done->list.push_back(std::move(r)); }
            PostMessageW(target, message, 0, 0);
        }).detach();
    }
    std::vector<Request> collect() {
        std::lock_guard<std::mutex> l(done_->m);
        return std::exchange(done_->list, {});
    }

private:
    struct Done { std::mutex m; std::vector<Request> list; };
    std::shared_ptr<Done> done_ = std::make_shared<Done>();
};

/**
 * Az ablakra váró fájlok. A Windows több kijelölt fájlnál annyi példányt indít, ahány fájl van, ezért az egymás után érkezők
 * egy csomagba kerülnek, név szerint sorban; ami egy átvétel után rögtön jön, az a sor végére való (add).
 */
class Inbox {
public:
    static constexpr UINT kGatherMs = 400;
    static constexpr ULONGLONG kSameChoiceMs = 3000;

    void put(const Request& r) {
        for (const auto& f : r.files)
            if (files_.size() < kMaxFiles && std::find(files_.begin(), files_.end(), f) == files_.end()) files_.push_back(f);
        refused_ = refused_ || (r.asked && r.files.empty());
    }
    /** A várakozók a lapnak (filesJson), és a doboz kiürül. */
    template <class Quote>
    std::string take(ULONGLONG now, Quote&& quote) {
        std::sort(files_.begin(), files_.end(), [](const std::wstring& a, const std::wstring& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
        const std::string s = filesJson(files_, !files_.empty() && taken_ && now - taken_ < kSameChoiceMs, refused_ && files_.empty(), quote);
        if (!files_.empty()) taken_ = now;
        files_.clear();
        refused_ = false;
        return s;
    }

private:
    std::vector<std::wstring> files_;
    bool refused_ = false;
    ULONGLONG taken_ = 0;
};

} // namespace aq_open
