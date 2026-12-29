#pragma once
/**
 * @file video_download.hpp
 * @brief A videócsomag letöltése a kiadótól. Közös a telepítővel és az ablak „Letöltés most” gombjával.
 *
 *  - Csak a listán szereplő cím kérhető (video_trusted_libs.hpp, zipUrl).
 *  - Az átirányítást nem a rendszer követi, hanem ez a kód: minden ugrás címe előbb átmegy a videoUrlAllowed-on.
 *  - A várt méretnél több nem íródik ki. A letöltött fájl itt még nem számít jónak: az összegét az installPackage nézi meg
 *    (video_package.hpp), és a könyvtár csak egyezés után kerülhet a helyére.
 */
#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "../gui/video_trusted_libs.hpp"

namespace aq_video {

/** Teljes időkorlát: 66 MB 30 perc alatt kb. 37 kB/s-mal is lejön. Egy-egy műveletre 15 s jut, adat nélkül. */
inline constexpr uint64_t kVideoFetchMs = 30ull * 60 * 1000;
inline constexpr int kVideoStepMs = 15000;
inline constexpr int kVideoMaxHops = 5;

enum class Fetch {
    Ok,
    Network,    // nincs kapcsolat, a kiszolgáló hibát adott, vagy a letöltés félbeszakadt
    Timeout,
    Cancelled,
    Wrong,      // más méretű fájl jön
    Refused,    // nem elfogadott cím (a listán nem szereplő, vagy átirányítás idegen helyre)
    Disk,       // a fájl nem írható
};

/** Megszakítás másik szálról: a várakozó hálózati műveletet is azonnal leállítja. */
class FetchStop {
public:
    void cancel() {
        const std::lock_guard<std::mutex> l(m_);
        stop_ = true;
        if (req_) WinHttpCloseHandle(std::exchange(req_, nullptr));
    }
    bool cancelled() const { return stop_; }
    /** A kérés innentől megszakítható; hamis, ha már megszakították (a hívó zárja le). */
    bool attach(HINTERNET req) {
        const std::lock_guard<std::mutex> l(m_);
        if (stop_) return false;
        req_ = req;
        return true;
    }
    /** A kérés vége: lezárja, ha a megszakítás még nem tette meg. */
    void finish() {
        const std::lock_guard<std::mutex> l(m_);
        if (req_) WinHttpCloseHandle(std::exchange(req_, nullptr));
    }

private:
    std::mutex m_;
    std::atomic<bool> stop_{ false };
    HINTERNET req_ = nullptr;
};

struct VideoUrl {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool https = false;
};

/** hamis: nem http(s) cím, vagy felhasználónév van benne. */
inline bool splitUrl(const std::wstring& url, VideoUrl& out) {
    URL_COMPONENTS c{};
    c.dwStructSize = sizeof c;
    c.dwHostNameLength = c.dwUrlPathLength = c.dwExtraInfoLength = c.dwUserNameLength = static_cast<DWORD>(-1);
    if (url.empty() || !WinHttpCrackUrl(url.c_str(), 0, 0, &c) || c.dwUserNameLength || !c.dwHostNameLength) return false;
    out.host.assign(c.lpszHostName, c.dwHostNameLength);
    out.path.assign(c.lpszUrlPath, c.dwUrlPathLength);
    out.path.append(c.lpszExtraInfo ? c.lpszExtraInfo : L"", c.dwExtraInfoLength);
    if (const size_t hash = out.path.find(L'#'); hash != std::wstring::npos) out.path.resize(hash);
    if (out.path.empty()) out.path = L"/";
    out.port = c.nPort;
    out.https = c.nScheme == INTERNET_SCHEME_HTTPS;
    return true;
}

/** hop 0: a listán szereplő cím, betűre; utána csak a kiadó tárhelyének fájlkiszolgálói. Mindig https, a szokásos porton. */
inline bool videoUrlAllowed(const std::wstring& url, int hop) {
    VideoUrl u;
    if (!splitUrl(url, u) || !u.https || u.port != INTERNET_DEFAULT_HTTPS_PORT) return false;
    if (hop == 0) {
        for (const TrustedLib& t : trustedLibs())
            if (*t.zipUrl && url == std::wstring(t.zipUrl, t.zipUrl + std::char_traits<char>::length(t.zipUrl))) return true;
        return false;
    }
    for (const wchar_t* host : { L"release-assets.githubusercontent.com", L"objects.githubusercontent.com" })
        if (CompareStringOrdinal(u.host.c_str(), -1, host, -1, TRUE) == CSTR_EQUAL) return true;
    return false;
}

using UrlPolicy = std::function<bool(const std::wstring& url, int hop)>;

/** bytes: a várt pontos méret. progress: (letöltött, összes), a letöltő szálán. Hibánál a dest nem marad meg. */
inline Fetch fetchVideoZip(const std::wstring& url, const std::wstring& dest, uint64_t bytes, FetchStop& stop,
                           const std::function<void(uint64_t, uint64_t)>& progress, const UrlPolicy& allowed = videoUrlAllowed,
                           uint64_t limitMs = kVideoFetchMs) {
    const ULONGLONG start = GetTickCount64();
    const auto late = [&] { return GetTickCount64() - start > limitMs; };
    struct Handle {
        HINTERNET h = nullptr;
        ~Handle() { if (h) WinHttpCloseHandle(h); }
    } ses;
    ses.h = WinHttpOpen(L"Aqulify", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses.h) ses.h = WinHttpOpen(L"Aqulify", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses.h) return Fetch::Network;
    WinHttpSetTimeouts(ses.h, kVideoStepMs, kVideoStepMs, kVideoStepMs, kVideoStepMs);

    std::wstring at = url;
    for (int hop = 0; hop <= kVideoMaxHops; ++hop) {
        VideoUrl u;
        if (!allowed(at, hop) || !splitUrl(at, u)) return Fetch::Refused;
        Handle con;
        con.h = WinHttpConnect(ses.h, u.host.c_str(), u.port, 0);
        const HINTERNET req = con.h ? WinHttpOpenRequest(con.h, L"GET", u.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                         u.https ? WINHTTP_FLAG_SECURE : 0) : nullptr;
        if (!req) return Fetch::Network;
        if (!stop.attach(req)) { WinHttpCloseHandle(req); return Fetch::Cancelled; }
        struct Finish { FetchStop& s; ~Finish() { s.finish(); } } finish{ stop };
        const auto failed = [&] { return stop.cancelled() ? Fetch::Cancelled : late() ? Fetch::Timeout : Fetch::Network; };

        DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) ||
            !WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req, nullptr))
            return failed();
        DWORD status = 0, n = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            std::vector<wchar_t> to(8192);   // az aláírt letöltési cím több száz jegyű
            n = static_cast<DWORD>(to.size() * sizeof(wchar_t));
            if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, nullptr, to.data(), &n, nullptr)) return failed();
            at.assign(to.data(), n / sizeof(wchar_t));
            continue;
        }
        if (status != 200) return failed();
        wchar_t len[32] = {};
        n = sizeof len;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, len, &n, nullptr) && _wcstoui64(len, nullptr, 10) != bytes) return Fetch::Wrong;

        const HANDLE f = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return Fetch::Disk;
        uint64_t got = 0;
        std::vector<char> buf(256 * 1024);
        Fetch r = Fetch::Ok;
        for (;;) {
            if (stop.cancelled() || late()) { r = failed(); break; }
            if (!WinHttpReadData(req, buf.data(), static_cast<DWORD>(buf.size()), &n)) { r = failed(); break; }
            if (n == 0) { if (got != bytes) r = failed(); break; }
            if (got + n > bytes) { r = Fetch::Wrong; break; }
            DWORD w = 0;
            if (!WriteFile(f, buf.data(), n, &w, nullptr) || w != n) { r = Fetch::Disk; break; }
            got += n;
            if (progress) progress(got, bytes);
        }
        CloseHandle(f);
        if (r != Fetch::Ok) DeleteFileW(dest.c_str());
        return r;
    }
    return Fetch::Refused;   // túl sok átirányítás
}

} // namespace aq_video
