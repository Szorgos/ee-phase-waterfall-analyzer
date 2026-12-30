/**
 * @file music_library.cpp
 * @brief A 2.x zenetára (lásd music_library.hpp).
 */
#include "music_library.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#elif defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "aq_i18n.hpp"
#include "audio_decoder.hpp"
#include "cue_sheet.hpp"
#include "film_length.hpp"
#include "media_session.hpp"
#include "mini_json.hpp"
#include "natural_order.hpp"
#include "sacd_iso.hpp"
#include "video_types.hpp"

namespace fs = std::filesystem;

namespace ee_analyzer::library {

struct CueEntry {
    uint64_t size = 0;
    int64_t mtime = 0;    // külső CUE-nál a fájlrendszer teljes felbontásával, címkénél a hangfájl ideje (Track::mtime)
    bool ok = false;      // false: hibás CUE, illetve nincs CUESHEET címke
    cue::Sheet sheet;
};

namespace {

constexpr size_t kMaxTracks = 200000;          // ennél több fájlt nem indexelünk (védelem)
constexpr size_t kMaxVideos = 20000;
constexpr int kMaxDepth = 32;
constexpr size_t kMaxCoverBytes = 8u << 20;

std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path fromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string idOf(char prefix, const std::string& key) {
    return std::string(1, prefix) + media::hashId(key);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/** Virtuális útvonal ("<iso>#<N>") esetén a valódi ISO-útvonalat adja vissza, különben változatlanul a `path`-ot. */
std::string realFilePath(const std::string& path) {
    std::string isoPath;
    uint32_t trackNo = 0;
    if (player::splitVirtualPath(path, isoPath, trackNo, false)) return isoPath;
    return path;
}

bool isIsoFileName(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    return lower(path.substr(dot + 1)) == "iso";
}

/**
 * Ellenőrzi, hogy a valódi fájlútvonal valamelyik beállított gyökérmappán belül van-e.
 * A fájlútvonal szimlinkjeit NEM oldja fel (a zenetár követi a gyökéren belüli szimlinkeket, pl. ~/Zene/NAS -> /mnt/nas):
 * lexikális, komponensenkénti előtag-ellenőrzést végez `lexically_normal()`-lal, és a ".." komponenst elutasítja.
 */
bool isPathWithinRoots(const std::string& realPath, const std::vector<std::string>& roots) {
    if (realPath.empty() || roots.empty()) return false;
    const fs::path rawFile = fromUtf8(realPath);
    for (const auto& comp : rawFile) {
        if (utf8(comp) == "..") return false;
    }
    const fs::path fileNorm = rawFile.lexically_normal();
    for (const auto& comp : fileNorm) {
        if (utf8(comp) == "..") return false;
    }
    auto eqComp = [](const fs::path& a, const fs::path& b) {
#ifdef _WIN32
        return lower(utf8(a)) == lower(utf8(b));
#else
        return utf8(a) == utf8(b);
#endif
    };
    auto hasPrefix = [&](const fs::path& rootBase) -> bool {
        const fs::path rootNorm = rootBase.lexically_normal();
        auto fi = fileNorm.begin();
        auto ri = rootNorm.begin();
        bool anyRootComp = false;
        while (ri != rootNorm.end()) {
            const std::string rs = utf8(*ri);
            if (rs.empty() || rs == ".") { ++ri; continue; }
            anyRootComp = true;
            if (fi == fileNorm.end() || !eqComp(*fi, *ri)) return false;
            ++fi;
            ++ri;
        }
        return anyRootComp && fi != fileNorm.end();
    };
    for (const auto& r : roots) {
        const std::string norm = MusicLibrary::normalizeRootPath(r);
        if (norm.empty()) continue;
        const fs::path rp = fromUtf8(norm);
        if (hasPrefix(rp)) return true;
        // Ha maga a gyökérmappa szimlinken át érhető el (pl. macOS /var -> /private/var), a scan() a gyökeret kanonizálta
        std::error_code rec;
        const fs::path rootCan = fs::weakly_canonical(rp, rec);
        if (!rec && hasPrefix(rootCan)) return true;
    }
    return false;
}

bool isPermissionError(const std::error_code& ec) {
    return ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted;
}

int hexDigitVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            const int h1 = hexDigitVal(in[i + 1]), h2 = hexDigitVal(in[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                out.push_back(static_cast<char>((h1 << 4) | h2));
                i += 2;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

std::string homeDirUtf8() {
#ifdef _WIN32
    if (const char* up = std::getenv("USERPROFILE"); up && *up) return up;
    const char* hd = std::getenv("HOMEDRIVE");
    const char* hp = std::getenv("HOMEPATH");
    if (hd && *hd && hp && *hp) return std::string(hd) + hp;
    return {};
#else
    const char* home = std::getenv("HOME");
    return (home && *home) ? std::string(home) : std::string();
#endif
}

std::string unescapePosixShellPath(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char nx = s[i + 1];
            if (nx == ' ' || nx == '\'' || nx == '"' || nx == '(' || nx == ')' ||
                nx == '[' || nx == ']' || nx == '&' || nx == ';' || nx == '$' || nx == '\\') {
                out.push_back(nx);
                ++i;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string coverIn(const fs::path& dir) {
    static const char* names[] = { "cover", "folder", "front", "album", "albumart" };
    static const char* exts[] = { ".jpg", ".jpeg", ".png" };
    std::error_code ec;
    std::map<std::string, std::string> found;   // kisbetűs név -> valódi útvonal
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    fs::directory_iterator end;
    while (!ec && it != end) {
        std::error_code stEc;
        if (it->is_regular_file(stEc) && !stEc) {
            found.emplace(lower(utf8(it->path().filename())), utf8(it->path()));
        }
        it.increment(ec);
    }
    for (const char* n : names)
        for (const char* x : exts) {
            auto itf = found.find(std::string(n) + x);
            if (itf != found.end()) return itf->second;
        }
    return {};
}

bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
    std::ifstream f(fromUtf8(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const auto size = static_cast<size_t>(f.tellg());
    if (size == 0 || size > maxBytes) return false;
    f.seekg(0);
    out.resize(size);
    return static_cast<bool>(f.read(out.data(), static_cast<std::streamsize>(size)));
}

std::string mimeOf(const std::string& path) {
    const std::string l = lower(path);
    return l.size() > 4 && l.compare(l.size() - 4, 4, ".png") == 0 ? "image/png" : "image/jpeg";
}

void appendNum(std::string& s, const char* key, double v) {
    char b[64];
    std::snprintf(b, sizeof(b), ",\"%s\":%.3f", key, v);
    s += b;
}

std::string q(const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; }

/** A fájl módosítási ideje Unix-időben (s): a „felkerülés” ideje az okos listákhoz; 0, ha nem olvasható. */
int64_t fileTime(const fs::path& p) {
    std::error_code ec;
    const auto ft = fs::last_write_time(p, ec);
    if (ec) return 0;
    // a fájlrendszer órájáról a rendszerórára a mostani eltéréssel (a clock_cast nem minden szabványkönyvtárban van meg)
    const auto sys = std::chrono::system_clock::now() +
                     std::chrono::duration_cast<std::chrono::system_clock::duration>(ft - fs::file_time_type::clock::now());
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

/** Lemezszám a névből ("CD1", "Disc 2", "Album - cd 03"): a cd / disc / disk szó utáni 1–2 jegyű szám; 0: nincs. */
int discFromName(const std::string& name) {
    const std::string s = lower(name);
    for (const char* w : { "cd", "disc", "disk" }) {
        const size_t len = std::string(w).size();
        for (size_t p = s.find(w); p != std::string::npos; p = s.find(w, p + 1)) {
            if (p > 0 && std::isalnum(static_cast<unsigned char>(s[p - 1]))) continue;
            size_t i = p + len;
            while (i < s.size() && (s[i] == ' ' || s[i] == '_' || s[i] == '-' || s[i] == '.')) ++i;
            size_t e = i;
            while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
            if (e > i && e - i <= 2 && (e == s.size() || !std::isalnum(static_cast<unsigned char>(s[e])))) return std::atoi(s.substr(i, e - i).c_str());
        }
    }
    return 0;
}

/** A nagy fájl (w) számai a CUE szerint; base: a virtuális útvonalak alapja (a .cue vagy maga a hangfájl). */
std::vector<Track> cueTracks(const Track& w, const std::string& base, const cue::Sheet& s, const std::vector<cue::Piece>& list) {
    std::vector<Track> out;
    const fs::path bp = fromUtf8(base);
    const std::string stem = utf8(fromUtf8(w.path).stem());
    int disc = s.disc ? s.disc : w.disc;
    if (!disc) disc = discFromName(utf8(bp.stem()));
    if (!disc) disc = discFromName(utf8(bp.parent_path().filename()));
    for (const auto& p : list) {
        Track t = w;   // méret, idő, mintavétel, csatornák, borító, mappa: a hangfájlé
        t.path = base + "#" + std::to_string(p.n);
        t.id = idOf('t', t.path);
        t.audioPath = w.path;
        t.whole = false;
        t.title = p.title.empty() ? stem + " " + std::to_string(p.number) : p.title;
        t.artist = !p.performer.empty() ? p.performer : !s.performer.empty() ? s.performer : w.artist;
        if (!s.performer.empty()) t.albumArtist = s.performer;
        t.album = !s.title.empty() ? s.title : !w.album.empty() ? w.album : utf8(bp.stem());
        if (!s.genre.empty()) t.genre = s.genre;
        if (s.year) t.year = s.year;
        t.disc = disc;
        t.track = p.number;
        const double start = static_cast<double>(p.start) / cue::kFramesPerSecond;
        const double end = p.end == cue::kToEnd ? w.duration : static_cast<double>(p.end) / cue::kFramesPerSecond;
        t.duration = std::max(0.0, (w.duration > 0.0 ? std::min(end, w.duration) : end) - start);
        out.push_back(std::move(t));
    }
    return out;
}

std::string trackJson(const Track& t) {
    std::string s = "{\"id\":" + q(t.id) + ",\"title\":" + q(t.title) + ",\"artist\":" + q(t.artist) +
                    ",\"album\":" + q(t.album) + ",\"genre\":" + q(t.genre) + ",\"year\":" + std::to_string(t.year) +
                    ",\"track\":" + std::to_string(t.track) + ",\"disc\":" + std::to_string(t.disc);
    appendNum(s, "duration", t.duration);
    s += ",\"rate\":" + std::to_string(t.rate) + ",\"channels\":" + std::to_string(t.channels) + ",\"file\":" + q(t.file) + "}";
    return s;
}

} // namespace

// ---------------------------------------------------------------- bejárás

std::string MusicLibrary::defaultMusicDir() {
#ifdef _WIN32
    static const GUID kFolderMusic = { 0x4BD8D571, 0x6D19, 0x48D3, { 0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43 } };
    PWSTR p = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(kFolderMusic, 0, nullptr, &p)) && p) out = utf8(fs::path(p));
    if (p) CoTaskMemFree(p);
    return out;
#else
    const char* home = std::getenv("HOME");
    if (!home) return {};
    // XDG: ~/.config/user-dirs.dirs, pl. XDG_MUSIC_DIR="$HOME/Zene" (magyar rendszeren)
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const std::string cfg = (xdg && *xdg ? std::string(xdg) : std::string(home) + "/.config") + "/user-dirs.dirs";
    std::ifstream f(cfg);
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("XDG_MUSIC_DIR=", 0) != 0) continue;
        std::string v = line.substr(14);
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        if (v.rfind("$HOME", 0) == 0) v = std::string(home) + v.substr(5);
        if (!v.empty()) return v;
    }
    return std::string(home) + "/Music";
#endif
}

std::string MusicLibrary::normalizeRootPath(const std::string& raw) {
    auto trimWs = [](const std::string& in) -> std::string {
        size_t a = 0, b = in.size();
        while (a < b && (in[a] == ' ' || in[a] == '\t' || in[a] == '\r' || in[a] == '\n')) ++a;
        while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' || in[b - 1] == '\r' || in[b - 1] == '\n')) --b;
        return in.substr(a, b - a);
    };
    std::string s = trimWs(raw);
    if (s.empty()) return {};

    // Külső páros idézőjelek levágása (pl. Finder / terminál / Intéző másolásból)
    while (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = trimWs(s.substr(1, s.size() - 2));
    }
    if (s.empty()) return {};

    // file:/// URI kibontása
    if (s.rfind("file:///", 0) == 0) {
        s = percentDecode(s.substr(8));
        const bool winDrive = s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':';
        if (!winDrive && (s.empty() || s.front() != '/')) s.insert(s.begin(), '/');
        if (winDrive) {
            for (char& c : s) if (c == '/') c = '\\';
        }
    }

    // ~ vagy ~/... (~\\... Windowson) kibontása a felhasználó saját mappájára
    if (s == "~" || s.rfind("~/", 0) == 0 || s.rfind("~\\", 0) == 0) {
        const std::string home = homeDirUtf8();
        if (!home.empty()) {
            std::string h = home;
            while (h.size() > 1 && (h.back() == '/' || h.back() == '\\')) h.pop_back();
            s = h + s.substr(1);
        }
    }

    // POSIX shell-escape (pl. /Users/nev/My\ Music) feloldása, ha a nyers útvonal nem létezik
    if (s.find('\\') != std::string::npos) {
        std::error_code ec;
        const bool rawExists = fs::exists(fromUtf8(s), ec) && !ec;
        if (!rawExists) {
            const std::string unesc = unescapePosixShellPath(s);
            if (unesc != s) {
#ifdef _WIN32
                std::error_code ec2;
                if (fs::exists(fromUtf8(unesc), ec2) && !ec2) s = unesc;
#else
                s = unesc;
#endif
            }
        }
    }

    // Fölösleges záró perjelek eltávolítása (gyökerek megtartásával: "/", "C:\", "\\server\share")
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) {
        if (s.size() == 3 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':') break;
        s.pop_back();
    }
    return s;
}

MusicLibrary::~MusicLibrary() { stopScan(); }

void MusicLibrary::setCacheStorage(std::function<std::string()> loadCache, std::function<void(const std::string&)> saveCache) {
    std::lock_guard<std::mutex> lk(m_);
    loadCache_ = std::move(loadCache);
    saveCache_ = std::move(saveCache);
}

void MusicLibrary::setRoots(std::vector<std::string> roots) {
    stopScan();
    {
        std::lock_guard<std::mutex> lk(m_);
        // normalizálva, ismétlődés és üres elem nélkül, a megadott sorrendben
        std::vector<std::string> clean;
        for (auto& r : roots) {
            std::string norm = normalizeRootPath(r);
            if (!norm.empty() && std::find(clean.begin(), clean.end(), norm) == clean.end()) clean.push_back(std::move(norm));
        }
        roots_ = std::move(clean);
        lastErrorLogSig_.clear();

        // Gyorsítótár azonnali betöltése induláskor
        if (loadCache_) {
            const std::string doc = loadCache_();
            auto cachedIdx = parseCache(doc, roots_, &films_);
            if (cachedIdx && (!cachedIdx->tracks.empty() || !cachedIdx->videos.empty())) {
                index_ = std::move(cachedIdx);
                cached_ = true;
            } else {
                index_ = std::make_shared<Index>();
                cached_ = false;
            }
        } else {
            index_ = std::make_shared<Index>();
            cached_ = false;
        }
    }
    rev_.fetch_add(1);
    manual_ = rootsSet_ || !cached_.load();   // gyorsítótár nélkül üres volna a zenetár: az első bejárás nem várhat
    rootsSet_ = true;
    startScan();
}

std::vector<std::string> MusicLibrary::roots() const {
    std::lock_guard<std::mutex> lk(m_);
    return roots_;
}

/** A hívó szál a végéig csak a többi munka mellett maradó időt kapja, a lemezhez is. */
static void lowPriorityThread() {
#if defined(_WIN32)
    ::SetThreadPriority(::GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
#elif defined(__APPLE__)
    ::pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0);
#elif defined(__linux__)
    ::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 19);   // a lemez-elsőbbség is ebből adódik
#endif
}

void MusicLibrary::waitHeld() {
    using Clock = std::chrono::steady_clock;
    if (!holdCheck_ || manual_.load() || holdLeft_ <= Clock::duration::zero()) return;
    Clock::duration wait = holdCheck_();
    if (wait <= Clock::duration::zero()) return;
    held_ = true;
    const auto go = [this] { return manual_.load() || cancel_.load(); };
    std::unique_lock<std::mutex> lk(cvMutex_);
    while (wait > Clock::duration::zero() && holdLeft_ > Clock::duration::zero() && !go()) {
        const auto t = Clock::now();
        cv_.wait_for(lk, (std::min)(wait, holdLeft_), go);
        holdLeft_ -= Clock::now() - t;
        lk.unlock();
        wait = holdCheck_();
        lk.lock();
    }
    if (wait > Clock::duration::zero() && !go()) lowPriorityThread();   // letelt a leghosszabb várakozás, de a zene még szól
    held_ = false;
}

void MusicLibrary::rescan() {
    if (!thread_.joinable()) {
        manual_ = true;
        startScan();
    } else {
        scanning_ = true;
        {
            // a jelző a várakozás zárja alatt: a szál a feltétel ellenőrzése és az elalvás között sem maradhat le róla
            std::lock_guard<std::mutex> lk(cvMutex_);
            rescanRequested_ = true;
            manual_ = true;
        }
        cv_.notify_all();
    }
}

void MusicLibrary::stopScan() {
    {
        std::lock_guard<std::mutex> lk(cvMutex_);
        cancel_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
    cancel_ = false;
    scanning_ = false;
}

void MusicLibrary::startScan() {
    stopScan();
    cancel_ = false;
    rescanRequested_ = false;
    scanning_ = true;
    thread_ = std::thread([this] {
        // Rövid várakozás (alapból 20 ms), hogy induláskor a felület a gyorsítótárból azonnal, I/O-versenyhelyzet nélkül
        // megjelenhessen; a kézi újrabejárás (rescan) megszakítja
        {
            std::unique_lock<std::mutex> lk(cvMutex_);
            cv_.wait_for(lk, scanStartDelay_, [this] { return cancel_.load() || rescanRequested_.load(); });
        }
        while (!cancel_.load()) {
            scanned_ = 0;
            holdLeft_ = maxHold_;
            std::shared_ptr<Index> idx;
            // Külön szálon: az alacsony elsőbbség ezzel a bejárással véget ér (Linuxon egy szál nem veheti vissza)
            std::thread([&] {
                waitHeld();
                rescanRequested_ = false;   // a bejárás most indul: az addigi kérés teljesül
                if (!cancel_.load()) idx = scan(roots());
            }).join();
            if (!cancel_.load()) {
                std::string errSig;
                for (const auto& re : idx->errors) errSig += re.path + "|" + re.error + ";";
                if (idx->skipped > 0) errSig += "skipped=" + std::to_string(idx->skipped);
                bool logErr = false;
                {
                    std::lock_guard<std::mutex> lk(m_);
                    if (errSig != lastErrorLogSig_) {
                        lastErrorLogSig_ = errSig;
                        logErr = !errSig.empty();
                    }
                    index_ = std::move(idx);
                    cached_ = false;
                }
                if (logErr) {
                    const auto snap = snapshot();
                    for (const auto& re : snap->errors) {
                        std::cerr << "[Zenetár] Mappa hiba (" << re.error << "): " << re.path
                                  << (re.detail.empty() ? "" : (" — " + re.detail)) << "\n";
                    }
                    if (snap->skipped > 0) {
                        std::cerr << "[Zenetár] Kihagyott (nem olvasható vagy hibás) elemek száma: " << snap->skipped << "\n";
                    }
                }
            }
            // A gyorsítótár mentése a „kész” jelzés előtt: aki a bejárás végére vár (waitIdle), már a mentett állapotot látja
            if (saveCache_ && !cancel_.load()) {
                const auto snap = snapshot();
                saveCache_(serializeCache(*snap, roots(), films()));
            }
            scanning_ = false;
            rev_.fetch_add(1);

            // A filmek hossza a kész zenetár mellett, szintén külön, alacsony elsőbbségű szálon; új bejárás kérésére abbahagyja
            manual_ = false;
            holdLeft_ = maxHold_;
            bool fresh = false;
            std::thread([&] { lowPriorityThread(); fresh = readFilms(); }).join();
            if (fresh && saveCache_) saveCache_(serializeCache(*snapshot(), roots(), films()));

            // Időszakos ellenőrzés (10 perc) vagy kézi újrabejárás jelzése
            std::unique_lock<std::mutex> lk(cvMutex_);
            manual_ = rescanRequested_.load();
            cv_.wait_for(lk, std::chrono::minutes(10), [this] {
                return cancel_.load() || rescanRequested_.load();
            });
            if (cancel_.load()) break;
            scanning_ = true;
        }
        scanning_ = false;
    });
}

/**
 * Egy film adatait olvassa saját szálon. Elakadt hálózati meghajtónál az olvasás percekig nem tér vissza: ilyenkor a kérő továbbmegy, a szál
 * pedig magára marad (csak ezt az objektumot éri el), és magától véget ér, ha a meghajtó válaszol.
 */
struct FilmReader {
    std::mutex m;
    std::condition_variable cv;
    std::function<double(const std::string&)> length;
    std::string path;                // a kért fájl; üres: nincs dolga
    FilmInfo info;
    bool ok = false, quit = false;

    static std::shared_ptr<FilmReader> start(std::function<double(const std::string&)> length) {
        auto r = std::make_shared<FilmReader>();
        r->length = std::move(length);
        std::thread([r] { r->run(); }).detach();
        return r;
    }
    void run() {
        lowPriorityThread();
        std::unique_lock<std::mutex> lk(m);
        for (;;) {
            cv.wait(lk, [this] { return quit || !path.empty(); });
            if (path.empty()) return;
            const std::string file = path;
            lk.unlock();
            std::error_code ec;
            FilmInfo f;
            f.size = fs::file_size(fromUtf8(file), ec);
            if (!ec) {
                f.mtime = fileTime(fromUtf8(file));
                if (f.size != info.size || f.mtime != info.mtime) f.duration = length(file);   // különben a régi hossz érvényes
                else f.duration = info.duration;
            }
            lk.lock();
            info = f;
            ok = !ec;
            path.clear();
            cv.notify_all();
        }
    }
};

bool MusicLibrary::readFilms() {
    if (stuck_) {   // az előző kör olvasója még vár a meghajtóra: nem indul mellé másik
        std::lock_guard<std::mutex> lk(stuck_->m);
        if (!stuck_->path.empty()) return false;
    }
    stuck_.reset();
    const auto reader = FilmReader::start(filmReader_);
    const struct Quit { FilmReader& r; ~Quit() { { std::lock_guard<std::mutex> lk(r.m); r.quit = true; } r.cv.notify_all(); } } quit{ *reader };
    const auto idx = snapshot();
    FilmInfos known = films(), now;
    bool changed = false;
    auto shown = std::chrono::steady_clock::now();
    const auto publish = [&](const FilmInfos& m) {
        { std::lock_guard<std::mutex> lk(m_); films_ = m; }
        filmsRev_.fetch_add(1);
        shown = std::chrono::steady_clock::now();
    };
    for (const Video& v : idx->videos) {
        waitHeld();
        if (cancel_.load() || rescanRequested_.load()) break;
        const auto old = known.find(v.path);
        const FilmInfo was = old == known.end() ? FilmInfo{} : old->second;
        std::unique_lock<std::mutex> lk(reader->m);
        reader->info = was;
        reader->path = v.path;
        reader->cv.notify_all();
        const auto end = std::chrono::steady_clock::now() + filmTimeout_;
        while (!reader->path.empty() && !cancel_.load() && std::chrono::steady_clock::now() < end) reader->cv.wait_for(lk, std::chrono::milliseconds(50));
        if (!reader->path.empty()) {   // kilépés, vagy elakadt meghajtó: a többi film a következő körben
            stuck_ = reader;
            break;
        }
        const FilmInfo f = reader->info;
        const bool ok = reader->ok;
        lk.unlock();
        if (!ok || (old != known.end() && f.size == was.size && f.mtime == was.mtime)) continue;
        known[v.path] = f;
        changed = true;
        if (std::chrono::steady_clock::now() - shown > std::chrono::seconds(3)) publish(known);   // sok filmnél se a végén derüljön ki minden
    }
    // ami már nincs a zenetárban, kiesik (félbehagyott körnél nem)
    if (!stuck_ && !cancel_.load() && !rescanRequested_.load() && known.size() > idx->videos.size()) {
        for (const Video& v : idx->videos) if (const auto it = known.find(v.path); it != known.end()) now.insert(*it);
        known.swap(now);
        changed = true;
    }
    if (changed) publish(known);
    return changed;
}

FilmInfos MusicLibrary::films() const {
    std::lock_guard<std::mutex> lk(m_);
    return films_;
}

double MusicLibrary::filmLength(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    const auto v = index_->videoById.find(id);
    if (v == index_->videoById.end()) return 0.0;
    const auto f = films_.find(index_->videos[v->second].path);
    return f == films_.end() ? 0.0 : f->second.duration;
}

bool MusicLibrary::waitIdle(int timeoutMs) const {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (scanning_.load()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

std::shared_ptr<const Index> MusicLibrary::snapshot() const {
    std::lock_guard<std::mutex> lk(m_);
    return index_;
}

static void buildAlbumsAndMaps(Index& idx);

/** Egy film felvétele a mappájába. */
static void addVideo(Index& idx, size_t folder, const fs::path& file) {
    if (idx.videos.size() >= kMaxVideos) return;
    Video v;
    v.path = utf8(file);
    if (!player::validUtf8(v.path)) { ++idx.skipped; return; }   // a megnyitás is elutasítaná
    v.id = "v_" + media::hashId(v.path);   // ugyanaz, mint a VideoStore-ban
    v.title = utf8(file.stem());
    idx.folders[folder].videos.push_back(idx.videos.size());
    idx.videoById.emplace(v.id, idx.videos.size());
    idx.videos.push_back(std::move(v));
}

/** A filmek száma részfánként, majd az üres részfák kihagyása (szám és film sincs bennük). Az almappa indexe mindig nagyobb a szülőjénél. */
static void finishFolders(Index& idx) {
    for (size_t i = idx.folders.size(); i-- > 0;) {
        Folder& f = idx.folders[i];
        f.totalVideos = f.videos.size();
        for (size_t c : f.folders) f.totalVideos += idx.folders[c].totalVideos;
        std::erase_if(f.folders, [&](size_t c) { return idx.folders[c].totalTracks == 0 && idx.folders[c].totalVideos == 0; });
    }
}

std::shared_ptr<Index> MusicLibrary::scan(const std::vector<std::string>& roots) {
    auto idx = std::make_shared<Index>();
    try {
        std::set<std::string> seenRoots;
        std::set<std::string> visitedDirs;   // kanonikus könyvtár-útvonalak a szimlink-hurkok kiszűrésére

        // Gyorsítótár valódi fájlútvonal szerint: egy ISO fájlhoz több (N db) virtuális szám tartozhat
        std::unordered_map<std::string, std::vector<const Track*>> cachedByPath;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (index_) {
                for (const auto& t : index_->tracks) {
                    if (t.size > 0 && t.mtime > 0 && t.audioPath.empty()) {   // a CUE-számok a nagy fájlból újra előállnak
                        cachedByPath[realFilePath(t.path)].push_back(&t);
                    }
                }
            }
        }

        // A CUE-k: melyik hangfájlt melyik CUE bontja számokra. A bontás a teljes bejárás után történik: egy CUE almappában
        // lévő fájlra is mutathat, és az almappa (ha az is megadott gyökér) a szülője előtt is sorra kerülhet. A beolvasott
        // CUE-k a következő bejárásra is megmaradnak.
        struct Claim {
            std::string cuePath;
            std::shared_ptr<const CueEntry> entry;
            std::vector<cue::Piece> pieces;
            cue::Match match = cue::Match::None;
        };
        std::unordered_map<std::string, std::vector<Claim>> claims;
        std::unordered_map<std::string, std::shared_ptr<const CueEntry>> cuesSeen;
        const auto cueEntry = [&](const std::string& path, uint64_t size, int64_t mtime, auto&& load) {
            auto it = cueCache_.find(path);
            std::shared_ptr<const CueEntry> e = it != cueCache_.end() ? it->second : nullptr;
            if (!e || e->size != size || e->mtime != mtime) {
                auto n = std::make_shared<CueEntry>();
                n->size = size;
                n->mtime = mtime;
                n->ok = load(n->sheet);
                e = std::move(n);
            }
            cuesSeen[path] = e;
            return e;
        };
        const auto claimFiles = [&](const fs::path& cueFile, cue::DirCache& listed) {
            const std::string path = utf8(cueFile);
            std::error_code ec;
            const uint64_t size = fs::file_size(cueFile, ec);
            if (ec) return;
            const auto when = fs::last_write_time(cueFile, ec);
            if (ec) return;
            const auto e = cueEntry(path, size, static_cast<int64_t>(when.time_since_epoch().count()), [&](cue::Sheet& s) { return cue::readSheet(path, s); });
            if (!e->ok) return;
            for (size_t f = 0; f < e->sheet.files.size(); ++f) {
                Claim c{ path, e, cue::pieces(e->sheet, f), cue::Match::None };
                if (c.pieces.empty()) continue;   // számonként külön fájl, vagy hibás időpontok
                const std::string audio = cue::findAudio(path, e->sheet.files[f], e->sheet.files.size() == 1, c.match, &listed);
                if (!audio.empty()) claims[audio].push_back(std::move(c));
            }
        };
        // A nagy fájl számai: külső CUE, ennek híján a CUESHEET címke szerint; üres: a fájl rendes szám marad (hibánál is)
        const auto partsOf = [&](const Track& w) {
            std::vector<Track> parts;
            const uint64_t total = static_cast<uint64_t>(std::llround(w.duration * w.rate));
            if (auto it = claims.find(w.path); it != claims.end()) {
                std::stable_sort(it->second.begin(), it->second.end(), [](const Claim& a, const Claim& b) { return a.match < b.match; });
                for (const Claim& c : it->second) {
                    // a mappa egyetlen fájlja csak ismert hossznál fogadható el: a név nem utal rá
                    if (!cue::fits(c.pieces, w.rate, total) || (c.match == cue::Match::OnlyFile && total == 0)) continue;
                    return cueTracks(w, c.cuePath, c.entry->sheet, c.pieces);
                }
            }
            if (w.sheet == 1 && cue::mayEmbedSheet(w.path)) {
                const auto e = cueEntry(w.path, w.size, w.mtime, [&](cue::Sheet& s) {
                    auto d = player::openDecoder(w.path, nullptr, true);
                    return d && cue::parse(d->tags().cueSheet, s) && s.files.size() == 1;
                });
                if (e->ok) {
                    const auto list = cue::pieces(e->sheet, 0);
                    if (cue::fits(list, w.rate, total)) parts = cueTracks(w, w.path, e->sheet, list);
                }
            }
            return parts;
        };
        // A számok beillesztése a nagy fájl mögé (az csak a Mappák nézetben látszik egyben), a mappák listája és számlálója
        const auto expandCues = [&] {
            std::vector<Track> flat = std::move(idx->tracks);
            idx->tracks.clear();
            std::vector<std::pair<size_t, size_t>> placed;   // a régi index helye és a tételek száma
            placed.reserve(flat.size());
            for (size_t i = 0; i < flat.size(); ++i) {
                Track& w = flat[i];
                std::vector<Track> parts;
                waitHeld();
                if (!cancel_.load()) parts = partsOf(w);
                if (idx->tracks.size() + parts.size() + (flat.size() - i) > kMaxTracks) parts.clear();   // a bontás nem szoríthat ki más fájlt
                w.whole = !parts.empty();
                placed.emplace_back(idx->tracks.size(), 1 + parts.size());
                idx->tracks.push_back(std::move(w));
                for (auto& t : parts) idx->tracks.push_back(std::move(t));
            }
            for (Folder& f : idx->folders) {
                std::vector<size_t> list;
                for (size_t i : f.tracks)
                    for (size_t k = 0; k < placed[i].second; ++k) list.push_back(placed[i].first + k);
                f.tracks = std::move(list);
                f.totalTracks = static_cast<size_t>(std::count_if(f.tracks.begin(), f.tracks.end(), [&](size_t i) { return !idx->tracks[i].whole; }));
            }
            for (size_t i = idx->folders.size(); i-- > 0;)   // az almappa indexe mindig nagyobb a szülőjénél
                for (size_t c : idx->folders[i].folders) idx->folders[i].totalTracks += idx->folders[c].totalTracks;
        };

        // mappa bejárása (mélységi), a mappák és számok indexbe vétele; visszaadja a mappa indexét (vagy SIZE_MAX)
        std::function<size_t(const fs::path&, const std::string&, int, bool, const std::string&)> walk =
            [&](const fs::path& dir, const std::string& parentId, int depth, bool isRoot,
                const std::string& rootDisplayPath) -> size_t {
            if (cancel_.load() || depth > kMaxDepth || idx->tracks.size() >= kMaxTracks) return SIZE_MAX;

            // Szimlink-hurok és duplikált bejárás elleni védelem a kanonikus cél alapján
            std::error_code canonEc;
            const fs::path canon = fs::canonical(dir, canonEc);
            const std::string canonKey = canonEc ? utf8(dir) : utf8(canon);
            if (!visitedDirs.insert(canonKey).second) {
                return SIZE_MAX;
            }

            // A mappa megnyitása skip_permission_denied NÉLKÜL, hogy a gyökér/almappa jogosultsági hibája ne vesszen el
            std::error_code openEc;
            fs::directory_iterator it(dir, openEc);
            if (openEc) {
                if (isRoot) {
                    idx->errors.push_back({ rootDisplayPath, isPermissionError(openEc) ? "permission_denied" : "error",
                                            openEc.message() });
                } else {
                    ++idx->skipped;
                }
                return SIZE_MAX;
            }

            Folder f;
            f.path = utf8(dir);
            f.id = idOf('f', f.path);
            f.name = utf8(dir.filename());
            if (f.name.empty()) f.name = f.path;
            f.parentId = parentId;
            const size_t self = idx->folders.size();
            idx->folders.push_back(f);

            std::vector<fs::path> dirs, files, cues, videos;
            fs::directory_iterator end;
            while (!openEc && it != end) {
                waitHeld();
                if (cancel_.load()) break;
                const fs::path entryPath = it->path();
                const std::string name = utf8(entryPath.filename());
                if (!name.empty() && name[0] != '.') {   // rejtett elemek kihagyása
                    std::error_code ecSym, ecSt;
                    const auto symSt = it->symlink_status(ecSym);
                    const bool isLink = !ecSym && fs::is_symlink(symSt);
                    const auto st = isLink ? fs::status(entryPath, ecSt) : symSt;
                    if (ecSym || (isLink && ecSt)) {
                        // törött szimlink vagy olvasási / jogosultsági hiba egy elemen
                        ++idx->skipped;
                    } else if (fs::is_directory(st)) {
                        dirs.push_back(entryPath);
                    } else if (fs::is_regular_file(st) && player::isSupportedFile(name)) {
                        files.push_back(entryPath);
                    } else if (fs::is_regular_file(st) && cue::isCueFileName(name)) {
                        cues.push_back(entryPath);
                    } else if (fs::is_regular_file(st) && player::isVideoFile(name)) {
                        videos.push_back(entryPath);
                    }
                }
                std::error_code incEc;
                it.increment(incEc);
                if (incEc) {
                    ++idx->skipped;
                    break;
                }
            }

            std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) { return naturalLess(utf8(a.filename()), utf8(b.filename())); });
            std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return naturalLess(utf8(a.filename()), utf8(b.filename())); });
            std::sort(cues.begin(), cues.end());
            std::sort(videos.begin(), videos.end(), [](const fs::path& a, const fs::path& b) { return naturalLess(utf8(a.filename()), utf8(b.filename())); });
            for (const auto& v : videos) addVideo(*idx, self, v);
            cue::DirCache listed;
            for (const auto& c : cues) {
                if (cancel_.load()) break;
                claimFiles(c, listed);
            }
            for (const auto& p : files) {
                waitHeld();
                if (cancel_.load() || idx->tracks.size() >= kMaxTracks) break;
                const std::string path = utf8(p);
                std::error_code ecSz;
                const uint64_t sz = fs::file_size(p, ecSz);
                const int64_t mt = fileTime(p);
                if (!ecSz) {
                    auto cit = cachedByPath.find(path);
                    if (cit != cachedByPath.end() && !cit->second.empty()) {
                        bool allMatch = true;
                        for (const Track* ct : cit->second) {
                            // a régi gyorsítótárból hiányzik, hogy van-e a fájlban CUESHEET címke: egyszer újra megnézzük
                            if (ct->size != sz || ct->mtime != mt || (ct->sheet < 0 && cue::mayEmbedSheet(path))) {
                                allMatch = false;
                                break;
                            }
                        }
                        if (allMatch) {
                            for (const Track* ct : cit->second) {
                                if (idx->tracks.size() >= kMaxTracks) break;
                                Track t = *ct;
                                t.folderId = idx->folders[self].id;
                                idx->folders[self].tracks.push_back(idx->tracks.size());
                                idx->tracks.push_back(std::move(t));
                            }
                            ++scanned_;
                            continue;
                        }
                    }
                }
                if (isIsoFileName(path)) {
                    sacd::SacdDiscInfo disc{};
                    std::string sacdErr;
                    const sacd::ProbeStatus st = sacd::probeSacdIso(path, disc, sacdErr);
                    ++scanned_;
                    if (st == sacd::ProbeStatus::MultiChannelOnly) {
                        std::cerr << "[Zenetár] NINCS MEGVALÓSÍTVA: csak többcsatornás SACD-terület (" << path << ")\n";
                        ++idx->skipped;
                        continue;
                    }
                    if (st != sacd::ProbeStatus::Ok || disc.tracks.empty()) {
                        ++idx->skipped;
                        continue;
                    }
                    const std::string isoFileName = utf8(p.filename());
                    for (const auto& stTrack : disc.tracks) {
                        if (idx->tracks.size() >= kMaxTracks) break;
                        Track t;
                        t.path = path + "#" + std::to_string(stTrack.trackNumber);
                        t.id = idOf('t', t.path);
                        t.file = isoFileName;
                        t.size = sz;
                        t.mtime = mt;
                        t.added = mt;
                        t.title = stTrack.title;
                        t.artist = stTrack.artist;
                        t.album = stTrack.album;
                        t.albumArtist = stTrack.albumArtist;
                        t.track = static_cast<int>(stTrack.trackNumber);
                        t.disc = stTrack.disc;
                        t.year = stTrack.year;
                        t.genre = stTrack.genre;
                        t.rate = 88200u; // DSD64 -> 88,2 kHz PCM dekóder ráta (mint .dsf / .dff)
                        t.channels = disc.stereoChannels;
                        t.duration = stTrack.durationSec();
                        t.embeddedArt = false;
                        t.folderId = idx->folders[self].id;
                        idx->folders[self].tracks.push_back(idx->tracks.size());
                        idx->tracks.push_back(std::move(t));
                    }
                    continue;
                }
                auto dec = player::openDecoder(path, nullptr, true);
                ++scanned_;
                if (!dec) {
                    ++idx->skipped;
                    continue;
                }
                Track t;
                t.path = path;
                t.id = idOf('t', path);
                t.file = utf8(p.filename());
                t.size = sz;
                t.mtime = mt;
                t.added = mt;
                const auto& tg = dec->tags();
                t.title = tg.title.empty() ? utf8(p.stem()) : tg.title;
                t.artist = tg.artist;
                t.album = tg.album;
                t.albumArtist = tg.albumArtist;
                t.track = tg.track;
                t.disc = tg.disc;
                t.year = tg.year;
                t.genre = tg.genre;
                t.rate = dec->sampleRate();
                t.channels = dec->channels();
                t.duration = t.rate && dec->totalFrames() ? static_cast<double>(dec->totalFrames()) / t.rate : 0.0;
                t.embeddedArt = !tg.art.empty();
                t.sheet = !tg.cueSheet.empty() && cue::mayEmbedSheet(path) ? 1 : 0;
                t.folderId = idx->folders[self].id;
                if (t.sheet == 1) {   // a címke most a kezünkben van: a fájlt nem kell miatta újra megnyitni
                    cueEntry(path, sz, mt, [&](cue::Sheet& s) { return cue::parse(tg.cueSheet, s) && s.files.size() == 1; });
                }
                idx->folders[self].tracks.push_back(idx->tracks.size());
                idx->tracks.push_back(std::move(t));
            }
            if (!idx->folders[self].tracks.empty()) idx->folders[self].coverFile = coverIn(dir);
            size_t total = idx->folders[self].tracks.size();
            for (const auto& d : dirs) {
                const size_t child = walk(d, idx->folders[self].id, depth + 1, false, rootDisplayPath);
                if (child == SIZE_MAX) continue;
                idx->folders[self].folders.push_back(child);
                total += idx->folders[child].totalTracks;
            }
            idx->folders[self].totalTracks = total;
            return self;
        };

        for (const auto& rawRoot : roots) {
            if (cancel_.load()) break;
            const std::string norm = normalizeRootPath(rawRoot);
            if (norm.empty()) continue;
            const fs::path p = fromUtf8(norm);
            std::error_code ec;
            const auto st = fs::status(p, ec);
            if (ec) {
                const std::string kind = isPermissionError(ec) ? "permission_denied"
                    : (ec == std::errc::no_such_file_or_directory ? "not_found" : "error");
                idx->errors.push_back({ norm, kind, ec.message() });
                continue;
            }
            if (!fs::exists(st)) {
                idx->errors.push_back({ norm, "not_found", {} });
                continue;
            }
            if (!fs::is_directory(st)) {
                idx->errors.push_back({ norm, "not_directory", {} });
                continue;
            }
            fs::path root = fs::weakly_canonical(p, ec);
            if (ec) {
                ec.clear();
                root = p;
            }
            if (!seenRoots.insert(utf8(root)).second) continue;
            const size_t i = walk(root, std::string(), 0, true, norm);
            if (i != SIZE_MAX) {
                idx->folders[i].name = utf8(root.filename()).empty() ? utf8(root) : utf8(root.filename());
                idx->roots.push_back(i);
            }
        }

        expandCues();

        // üres részfák nem látszanak (a gyökér igen, hogy a felhasználó lássa a beállított mappát)
        finishFolders(*idx);

        if (!cancel_.load()) cueCache_ = std::move(cuesSeen);
        buildAlbumsAndMaps(*idx);
    } catch (const std::exception& ex) {
        std::cerr << "[Zenetár] Váratlan kivétel a bejárás közben: " << ex.what() << "\n";
        idx->errors.push_back({ {}, "error", ex.what() });
    } catch (...) {
        std::cerr << "[Zenetár] Ismeretlen kivétel a bejárás közben.\n";
        idx->errors.push_back({ {}, "error", "unknown" });
    }
    return idx;
}

static void buildAlbumsAndMaps(Index& idx) {
    // albumok: albumelőadó (ennek hiányában előadó) + albumcím; címke nélkül a mappa
    std::map<std::string, size_t> albumByKey;
    std::unordered_map<std::string, size_t> folderIdx;
    for (size_t i = 0; i < idx.folders.size(); ++i) folderIdx.emplace(idx.folders[i].id, i);
    for (size_t i = 0; i < idx.tracks.size(); ++i) {
        Track& t = idx.tracks[i];
        if (t.whole) {   // a számai vannak az albumban
            ++idx.wholeFiles;
            continue;
        }
        const Folder& fo = idx.folders[folderIdx[t.folderId]];
        std::string key, title;
        if (!t.album.empty()) {
            key = "a|" + lower(t.albumArtist.empty() ? t.artist : t.albumArtist) + "|" + lower(t.album);
            title = t.album;
        } else {
            key = "f|" + fo.path;
            title = fo.name;
        }
        auto it = albumByKey.find(key);
        if (it == albumByKey.end()) {
            Album a;
            a.id = idOf('a', key);
            a.title = title;
            a.artist = t.albumArtist.empty() ? t.artist : t.albumArtist;
            it = albumByKey.emplace(key, idx.albums.size()).first;
            idx.albums.push_back(std::move(a));
        }
        Album& a = idx.albums[it->second];
        if (t.albumArtist.empty() && !a.various && !a.tracks.empty() && t.artist != idx.tracks[a.tracks.front()].artist) {
            a.various = true;
            a.artist.clear();
        }
        if (!a.year && t.year) a.year = t.year;
        a.duration += t.duration;
        if (a.artTrack.empty() && t.embeddedArt) a.artTrack = t.path;
        if (a.coverFile.empty()) a.coverFile = fo.coverFile;
        t.albumId = a.id;
        a.tracks.push_back(i);
    }
    for (Album& a : idx.albums)
        std::sort(a.tracks.begin(), a.tracks.end(), [&](size_t x, size_t y) {
            const Track &tx = idx.tracks[x], &ty = idx.tracks[y];
            if (tx.disc != ty.disc) return tx.disc < ty.disc;
            if (tx.track != ty.track) return tx.track < ty.track;
            return naturalLess(tx.file, ty.file);
        });
    std::sort(idx.albums.begin(), idx.albums.end(), [](const Album& x, const Album& y) {
        const std::string ax = x.various ? std::string("\xff") : x.artist, ay = y.various ? std::string("\xff") : y.artist;
        if (lower(ax) != lower(ay)) return naturalLess(ax, ay);
        if (x.year != y.year) return x.year < y.year;
        return naturalLess(x.title, y.title);
    });
    for (size_t i = 0; i < idx.tracks.size(); ++i) idx.trackById.emplace(idx.tracks[i].id, i);
    for (size_t i = 0; i < idx.albums.size(); ++i) idx.albumById.emplace(idx.albums[i].id, i);
    idx.folderById = std::move(folderIdx);
}

std::shared_ptr<Index> buildIndexFromTracks(const std::vector<std::string>& roots, std::vector<Track> tracks, std::vector<std::string> videoPaths) {
    auto idx = std::make_shared<Index>();
    if (roots.empty()) return idx;

    std::map<std::string, size_t> folderByPath;
    for (const auto& r : roots) {
        const std::string norm = MusicLibrary::normalizeRootPath(r);
        if (norm.empty()) continue;
        std::error_code ec;
        fs::path rp = fs::weakly_canonical(fromUtf8(norm), ec);
        if (ec) rp = fromUtf8(norm);
        std::string rPath = utf8(rp);
        if (folderByPath.find(rPath) != folderByPath.end()) continue;

        Folder f;
        f.path = rPath;
        f.id = idOf('f', rPath);
        f.name = utf8(rp.filename()).empty() ? rPath : utf8(rp.filename());
        const size_t fi = idx->folders.size();
        folderByPath[rPath] = fi;
        idx->folders.push_back(std::move(f));
        idx->roots.push_back(fi);
    }

    std::function<size_t(const fs::path&, int)> ensureFolder = [&](const fs::path& dir, int depth) -> size_t {
        std::string dPath = utf8(dir);
        auto it = folderByPath.find(dPath);
        if (it != folderByPath.end()) return it->second;

        // A köztes szülőmappák létrehozása a gyökérig (ha egy köztes mappában nincs közvetlen szám)
        const fs::path parent = dir.parent_path();
        if (depth < kMaxDepth && !parent.empty() && parent != dir) {
            ensureFolder(parent, depth + 1);
        }

        Folder f;
        f.path = dPath;
        f.id = idOf('f', dPath);
        f.name = utf8(dir.filename()).empty() ? dPath : utf8(dir.filename());
        const size_t fi = idx->folders.size();
        folderByPath[dPath] = fi;
        idx->folders.push_back(std::move(f));
        return fi;
    };

    for (const auto& t : tracks) {
        fs::path p = fromUtf8(t.audioPath.empty() ? realFilePath(t.path) : t.audioPath);
        fs::path dir = p.parent_path();
        if (!dir.empty()) ensureFolder(dir, 0);
    }
    for (const auto& v : videoPaths) {
        const fs::path file = fromUtf8(v), dir = file.parent_path();
        if (!dir.empty()) addVideo(*idx, ensureFolder(dir, 0), file);
    }

    for (size_t i = 0; i < idx->folders.size(); ++i) {
        fs::path dir = fromUtf8(idx->folders[i].path);
        fs::path parent = dir.parent_path();
        auto it = folderByPath.find(utf8(parent));
        if (it != folderByPath.end() && it->second != i) {
            idx->folders[i].parentId = idx->folders[it->second].id;
            idx->folders[it->second].folders.push_back(i);
        }
    }

    idx->tracks = std::move(tracks);
    for (size_t i = 0; i < idx->tracks.size(); ++i) {
        const Track& ti = idx->tracks[i];
        fs::path p = fromUtf8(ti.audioPath.empty() ? realFilePath(ti.path) : ti.audioPath);
        fs::path dir = p.parent_path();
        auto it = folderByPath.find(utf8(dir));
        if (it != folderByPath.end()) {
            idx->folders[it->second].tracks.push_back(i);
            idx->tracks[i].folderId = idx->folders[it->second].id;
        }
    }

    for (auto& f : idx->folders) {
        if (!f.tracks.empty()) {
            f.coverFile = coverIn(fromUtf8(f.path));
        }
        f.totalTracks = static_cast<size_t>(std::count_if(f.tracks.begin(), f.tracks.end(), [&](size_t i) { return !idx->tracks[i].whole; }));
    }
    for (size_t i = idx->folders.size(); i > 0; --i) {
        const size_t fi = i - 1;
        for (size_t child : idx->folders[fi].folders) {
            idx->folders[fi].totalTracks += idx->folders[child].totalTracks;
        }
    }

    finishFolders(*idx);

    buildAlbumsAndMaps(*idx);
    return idx;
}

std::string serializeCache(const Index& idx, const std::vector<std::string>& roots, const FilmInfos& films) {
    std::string s = "{\"version\":1,\"roots\":[";
    for (size_t i = 0; i < roots.size(); ++i) s += (i ? "," : "") + q(roots[i]);
    s += "],\"tracks\":[";
    for (size_t i = 0; i < idx.tracks.size(); ++i) {
        const Track& t = idx.tracks[i];
        if (i) s += ',';
        s += "{\"path\":" + q(t.path) +
             ",\"size\":" + std::to_string(t.size) +
             ",\"mtime\":" + std::to_string(t.mtime) +
             ",\"title\":" + q(t.title) +
             ",\"artist\":" + q(t.artist) +
             ",\"album\":" + q(t.album) +
             ",\"albumArtist\":" + q(t.albumArtist) +
             ",\"genre\":" + q(t.genre) +
             ",\"track\":" + std::to_string(t.track) +
             ",\"disc\":" + std::to_string(t.disc) +
             ",\"year\":" + std::to_string(t.year) +
             ",\"duration\":" + std::to_string(t.duration) +
             ",\"rate\":" + std::to_string(t.rate) +
             ",\"channels\":" + std::to_string(t.channels) +
             ",\"art\":" + (t.embeddedArt ? "true" : "false") +
             (t.sheet >= 0 ? std::string(",\"sheet\":") + (t.sheet ? "true" : "false") : std::string()) +
             (t.whole ? ",\"whole\":true" : "") +
             (t.audioPath.empty() ? std::string() : ",\"audio\":" + q(t.audioPath)) + "}";
    }
    s += "],\"videos\":[";
    for (size_t i = 0; i < idx.videos.size(); ++i) s += (i ? "," : "") + q(idx.videos[i].path);
    s += "]";
    bool any = false;
    for (const Video& v : idx.videos) {
        const auto f = films.find(v.path);
        if (f == films.end()) continue;
        s += (any ? ",{\"path\":" : ",\"films\":[{\"path\":") + q(v.path) + ",\"size\":" + std::to_string(f->second.size) + ",\"mtime\":" + std::to_string(f->second.mtime);
        appendNum(s, "duration", f->second.duration);
        s += "}";
        any = true;
    }
    return s + (any ? "]}" : "}");
}

std::shared_ptr<Index> parseCache(const std::string& doc, const std::vector<std::string>& roots, FilmInfos* films) {
    if (doc.empty() || doc.size() > 64 * 1024 * 1024) return nullptr;
    json::Value rootVal;
    if (!json::parse(doc, rootVal) || rootVal.type != json::Value::Type::Object) return nullptr;

    const json::Value* ver = rootVal.get("version");
    if (!ver || ver->type != json::Value::Type::Number || ver->num != 1.0) return nullptr;

    const json::Value* rArr = rootVal.get("roots");
    if (!rArr || rArr->type != json::Value::Type::Array) return nullptr;
    auto canonicalRootList = [](const std::vector<std::string>& in) {
        std::vector<std::string> out;
        out.reserve(in.size());
        for (const auto& r : in) {
            const std::string norm = MusicLibrary::normalizeRootPath(r);
            std::error_code ec;
            const fs::path wp = fs::weakly_canonical(fromUtf8(norm), ec);
            out.push_back(ec ? norm : utf8(wp));
        }
        return out;
    };
    std::vector<std::string> cachedRoots;
    for (const auto& r : rArr->arr)
        if (r.type == json::Value::Type::String) cachedRoots.push_back(r.str);
    if (canonicalRootList(cachedRoots) != canonicalRootList(roots)) return nullptr;

    const json::Value* tArr = rootVal.get("tracks");
    if (!tArr || tArr->type != json::Value::Type::Array) return nullptr;

    std::vector<Track> tracks;
    tracks.reserve(tArr->arr.size());
    for (const auto& tv : tArr->arr) {
        if (tv.type != json::Value::Type::Object) continue;
        auto s = [&](const char* k) { const auto* v = tv.get(k); return (v && v->type == json::Value::Type::String) ? v->str : std::string(); };
        auto n = [&](const char* k, double def) { const auto* v = tv.get(k); return v ? v->numberOr(def) : def; };
        auto b = [&](const char* k) { const auto* v = tv.get(k); return v && v->type == json::Value::Type::Bool && v->b; };

        Track t;
        t.path = s("path");
        if (t.path.empty()) continue;
        t.id = idOf('t', t.path);
        t.size = static_cast<uint64_t>(std::max(0.0, n("size", 0.0)));
        t.mtime = static_cast<int64_t>(n("mtime", 0.0));
        t.added = t.mtime;
        t.title = s("title");
        t.artist = s("artist");
        t.album = s("album");
        t.albumArtist = s("albumArtist");
        t.genre = s("genre");
        t.track = static_cast<int>(n("track", 0.0));
        t.disc = static_cast<int>(n("disc", 0.0));
        t.year = static_cast<int>(n("year", 0.0));
        t.duration = n("duration", 0.0);
        t.rate = static_cast<uint32_t>(n("rate", 0.0));
        t.channels = static_cast<uint32_t>(n("channels", 0.0));
        t.embeddedArt = b("art");
        if (tv.get("sheet")) t.sheet = b("sheet") ? 1 : 0;
        t.whole = b("whole");
        t.audioPath = s("audio");

        const std::string rp = t.audioPath.empty() ? realFilePath(t.path) : t.audioPath;
        size_t slash = rp.find_last_of("/\\");
        t.file = (slash == std::string::npos) ? rp : rp.substr(slash + 1);
        tracks.push_back(std::move(t));
    }
    std::vector<std::string> videos;   // a régi gyorsítótárból hiányzik: a filmek az első bejárás után jelennek meg
    if (const json::Value* a = rootVal.get("videos"); a && a->type == json::Value::Type::Array)
        for (const auto& v : a->arr)
            if (v.type == json::Value::Type::String && player::isVideoFile(v.str)) videos.push_back(v.str);
    if (tracks.empty() && videos.empty()) return nullptr;
    if (const json::Value* a = rootVal.get("films"); films && a && a->type == json::Value::Type::Array) {
        films->clear();
        for (const auto& v : a->arr) {
            const auto n = [&](const char* k) { const json::Value* x = v.get(k); return x ? std::max(0.0, x->numberOr(0.0)) : 0.0; };
            const std::string path = v.get("path") ? v.get("path")->stringOr("") : "";
            if (!path.empty()) (*films)[path] = { static_cast<uint64_t>(n("size")), static_cast<int64_t>(n("mtime")), n("duration") };
        }
    }

    return buildIndexFromTracks(roots, std::move(tracks), std::move(videos));
}

// ---------------------------------------------------------------- lekérdezések

std::string MusicLibrary::infoJson(bool includeRoots, bool videos) const {
    const auto idx = snapshot();
    std::string s = "{\"type\":\"library\",\"rev\":" + std::to_string(rev_.load()) + ",\"scanning\":";
    s += scanning() ? "true" : "false";
    s += ",\"scanned\":" + std::to_string(scanned_.load()) + ",\"tracks\":" + std::to_string(idx->tracks.size() - idx->wholeFiles) +
         ",\"albums\":" + std::to_string(idx->albums.size()) + ",\"folders\":" + std::to_string(idx->folders.size()) +
         ",\"cached\":" + (cached_.load() ? "true" : "false") +
         ",\"skipped\":" + std::to_string(idx->skipped) +
         ",\"errorCount\":" + std::to_string(idx->errors.size());
    if (videos) s += ",\"videos\":" + std::to_string(idx->videos.size());
    if (includeRoots) {
        s += ",\"roots\":[";
        const auto r = roots();
        for (size_t i = 0; i < r.size(); ++i) s += (i ? "," : "") + q(r[i]);
        s += "],\"errors\":[";
        for (size_t i = 0; i < idx->errors.size(); ++i) {
            if (i) s += ',';
            s += "{\"path\":" + q(idx->errors[i].path) + ",\"error\":" + q(idx->errors[i].error) + "}";
        }
        s += "]";
    }
    return s + "}";
}

std::string MusicLibrary::statusJson() const {
    const auto idx = snapshot();
    return "{\"rev\":" + std::to_string(rev_.load()) +
           ",\"scanning\":" + (scanning() ? "true" : "false") +
           ",\"scanned\":" + std::to_string(scanned_.load()) +
           ",\"tracks\":" + std::to_string(idx->tracks.size() - idx->wholeFiles) +
           ",\"albums\":" + std::to_string(idx->albums.size()) +
           ",\"errorCount\":" + std::to_string(idx->errors.size()) +
           ",\"skipped\":" + std::to_string(idx->skipped) + "}";
}

std::string MusicLibrary::albumsJson(size_t offset, size_t limit) const {
    const auto idx = snapshot();
    limit = std::clamp<size_t>(limit, 1, 500);
    std::string s = "{\"type\":\"library_albums\",\"offset\":" + std::to_string(offset) + ",\"total\":" +
                    std::to_string(idx->albums.size()) + ",\"items\":[";
    for (size_t i = offset, n = 0; i < idx->albums.size() && n < limit; ++i, ++n) {
        const Album& a = idx->albums[i];
        if (n) s += ',';
        s += "{\"id\":" + q(a.id) + ",\"title\":" + q(a.title) + ",\"artist\":" + q(a.artist) + ",\"various\":" +
             (a.various ? "true" : "false") + ",\"year\":" + std::to_string(a.year) + ",\"tracks\":" + std::to_string(a.tracks.size());
        appendNum(s, "duration", a.duration);
        s += std::string(",\"art\":") + (a.artTrack.empty() && a.coverFile.empty() ? "false" : "true") + "}";
    }
    return s + "]}";
}

std::string MusicLibrary::albumJson(const std::string& id) const {
    const auto idx = snapshot();
    auto it = idx->albumById.find(id);
    if (it == idx->albumById.end()) return {};
    const Album& a = idx->albums[it->second];
    std::string s = "{\"type\":\"library_album\",\"id\":" + q(a.id) + ",\"title\":" + q(a.title) + ",\"artist\":" + q(a.artist) +
                    ",\"various\":" + (a.various ? "true" : "false") + ",\"year\":" + std::to_string(a.year);
    appendNum(s, "duration", a.duration);
    s += std::string(",\"art\":") + (a.artTrack.empty() && a.coverFile.empty() ? "false" : "true") + ",\"tracks\":[";
    for (size_t k = 0; k < a.tracks.size(); ++k) s += (k ? "," : "") + trackJson(idx->tracks[a.tracks[k]]);
    return s + "]}";
}

/** A részfa első (legfeljebb max) filmjének azonosítója a csempe kis képeihez. */
static void firstVideos(const Index& idx, const Folder& f, size_t max, std::vector<std::string>& out) {
    for (size_t k = 0; k < f.videos.size() && out.size() < max; ++k) out.push_back(idx.videos[f.videos[k]].id);
    for (size_t k = 0; k < f.folders.size() && out.size() < max; ++k) firstVideos(idx, idx.folders[f.folders[k]], max, out);
}

std::string MusicLibrary::folderJson(const std::string& id, bool videos, const KnownVideo& known) const {
    const auto idx = snapshot();
    auto folderEntry = [&](const Folder& f) {
        std::string s = "{\"id\":" + q(f.id) + ",\"name\":" + q(f.name) + ",\"tracks\":" + std::to_string(f.totalTracks) +
                        ",\"art\":" + (f.coverFile.empty() ? "false" : "true");
        if (videos) {
            s += ",\"videos\":" + std::to_string(f.totalVideos);
            if (f.totalTracks == 0 && f.totalVideos > 0) {
                std::vector<std::string> ids;
                firstVideos(*idx, f, 3, ids);
                s += ",\"videoIds\":[";
                for (size_t k = 0; k < ids.size(); ++k) s += (k ? "," : "") + q(ids[k]);
                s += "]";
            }
        }
        return s + "}";
    };
    if (id.empty()) {
        std::string s = "{\"type\":\"library_folder\",\"id\":\"\",\"name\":\"\",\"parent\":null,\"folders\":[";
        for (size_t k = 0; k < idx->roots.size(); ++k) s += (k ? "," : "") + folderEntry(idx->folders[idx->roots[k]]);
        return s + "],\"tracks\":[]" + (videos ? ",\"videos\":[]" : "") + "}";
    }
    auto it = idx->folderById.find(id);
    if (it == idx->folderById.end()) return {};
    const Folder& f = idx->folders[it->second];
    std::string s = "{\"type\":\"library_folder\",\"id\":" + q(f.id) + ",\"name\":" + q(f.name) + ",\"parent\":" +
                    (f.parentId.empty() ? std::string("\"\"") : q(f.parentId)) + ",\"art\":" +
                    (f.coverFile.empty() ? "false" : "true") + ",\"folders\":[";
    bool first = true;
    for (size_t k : f.folders) {
        if (idx->folders[k].totalTracks == 0 && !videos) continue;   // csak filmek vannak benne
        s += (first ? "" : ",") + folderEntry(idx->folders[k]);
        first = false;
    }
    s += "],\"tracks\":[";
    for (size_t k = 0; k < f.tracks.size(); ++k) s += (k ? "," : "") + trackJson(idx->tracks[f.tracks[k]]);
    if (videos) {
        s += "],\"videos\":[";
        for (size_t k = 0; k < f.videos.size(); ++k) {
            const Video& v = idx->videos[f.videos[k]];
            double duration = 0.0, position = 0.0;
            if (known) known(v.id, duration, position);
            s += (k ? ",{" : "{") + std::string("\"id\":") + q(v.id) + ",\"title\":" + q(v.title);
            appendNum(s, "duration", duration);
            appendNum(s, "position", position);
            s += "}";
        }
    }
    return s + "]}";
}

bool MusicLibrary::trackPath(const std::string& id, std::string& path) const {
    std::shared_ptr<const Index> idx;
    std::vector<std::string> curRoots;
    {
        std::lock_guard<std::mutex> lk(m_);
        idx = index_;
        curRoots = roots_;
    }
    if (!idx) return false;
    auto it = idx->trackById.find(id);
    if (it == idx->trackById.end()) return false;
    const std::string& cand = idx->tracks[it->second].path;
    std::string realPath = cand;
    std::string virtIso;
    uint32_t trkNo = 0;
    if (player::splitVirtualPath(cand, virtIso, trkNo, false)) {
        // Virtuális SACD ISO útvonal: a valódi ISO-fájlnak léteznie kell és a gyökérmappákon belül kell állnia
        std::string existingIso;
        uint32_t existingTrk = 0;
        if (!player::splitVirtualPath(cand, existingIso, existingTrk, true)) return false;
        realPath = existingIso;
    }
    // CUE-s lemez száma: a CUE és a hangfájl is a megadott mappákon belül legyen
    if (const Track& tr = idx->tracks[it->second]; !tr.audioPath.empty()) {
        uint32_t n = 0;
        if (!cue::splitPath(cand, realPath, n) || !isPathWithinRoots(tr.audioPath, curRoots)) return false;
    }
    if (!isPathWithinRoots(realPath, curRoots)) return false;
    path = cand;
    return true;
}

bool MusicLibrary::videoPath(const std::string& id, std::string& path) const {
    std::shared_ptr<const Index> idx;
    std::vector<std::string> curRoots;
    {
        std::lock_guard<std::mutex> lk(m_);
        idx = index_;
        curRoots = roots_;
    }
    const auto it = idx->videoById.find(id);
    if (it == idx->videoById.end() || !isPathWithinRoots(idx->videos[it->second].path, curRoots)) return false;
    path = idx->videos[it->second].path;
    return true;
}

bool MusicLibrary::art(const std::string& id, std::string& mime, std::string& bytes) const {
    const auto idx = snapshot();
    auto embedded = [&](const std::string& path) {
        if (path.empty()) return false;
        auto d = player::openDecoder(path, nullptr, true);
        if (!d || d->tags().art.empty()) return false;
        mime = d->tags().artMime;
        bytes = d->tags().art;
        return true;
    };
    auto file = [&](const std::string& path) {
        if (path.empty() || !readFile(path, bytes, kMaxCoverBytes)) return false;
        mime = mimeOf(path);
        return true;
    };
    if (auto a = idx->albumById.find(id); a != idx->albumById.end()) {
        const Album& al = idx->albums[a->second];
        return embedded(al.artTrack) || file(al.coverFile);
    }
    if (auto f = idx->folderById.find(id); f != idx->folderById.end()) {
        const Folder& fo = idx->folders[f->second];
        if (file(fo.coverFile)) return true;
        for (size_t t : fo.tracks)
            if (idx->tracks[t].embeddedArt) return embedded(idx->tracks[t].path);
        return false;
    }
    if (auto t = idx->trackById.find(id); t != idx->trackById.end()) {
        const Track& tr = idx->tracks[t->second];
        if (tr.embeddedArt && embedded(tr.path)) return true;
        auto f = idx->folderById.find(tr.folderId);
        return f != idx->folderById.end() && file(idx->folders[f->second].coverFile);
    }
    return false;
}

bool MusicLibrary::matchLocalTrack(const std::string& title, const std::string& artist, double duration, std::string& outId) const {
    if (title.empty()) return false;
    auto snap = snapshot();
    if (!snap || snap->tracks.empty()) return false;

    auto normalize = [](const std::string& s) {
        std::string r;
        r.reserve(s.size());
        for (unsigned char c : s) {
            if (c >= 'A' && c <= 'Z') r += static_cast<char>(c + ('a' - 'A'));
            else if (c > 32) r += static_cast<char>(c);
        }
        return r;
    };
    const std::string tNorm = normalize(title);
    const std::string aNorm = normalize(artist);
    if (tNorm.empty()) return false;

    for (const auto& tr : snap->tracks) {
        if (!tr.whole && normalize(tr.title) == tNorm) {
            if (!aNorm.empty() && !tr.artist.empty()) {
                if (normalize(tr.artist) != aNorm) continue;
            }
            if (duration > 0.0 && tr.duration > 0.0) {
                if (std::abs(duration - tr.duration) > 2.5) continue;
            }
            outId = tr.id;
            return true;
        }
    }
    return false;
}

static std::string sanitizePathSegment(const std::string& in, const std::string& def) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 32) {
            out += '_';
        } else {
            out += c;
        }
    }
    size_t start = out.find_first_not_of(" .");
    size_t end = out.find_last_not_of(" .");
    if (start == std::string::npos || end == std::string::npos) return def;
    out = out.substr(start, end - start + 1);
    if (out.empty() || out == "." || out == "..") return def;
    return out.substr(0, 100);
}

bool MusicLibrary::importTrack(const std::string& sourcePath, const std::string& artist,
                               const std::string& album, const std::string& filename,
                               std::string& outPath) {
    if (sourcePath.empty()) return false;
    std::error_code ec;
    fs::path src = fromUtf8(sourcePath);
    if (!fs::exists(src, ec) || !fs::is_regular_file(src, ec)) return false;

    std::string targetRoot;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (!roots_.empty()) targetRoot = roots_[0];
    }
    if (targetRoot.empty()) targetRoot = defaultMusicDir();
    if (targetRoot.empty()) return false;

    const std::string safeArtist = sanitizePathSegment(artist, aq_i18n::tr(aq_i18n::Msg::library_unknownArtist));
    const std::string safeAlbum = sanitizePathSegment(album, aq_i18n::tr(aq_i18n::Msg::library_unknownAlbum));
    std::string safeFilename = sanitizePathSegment(filename, utf8(src.filename()));
    if (safeFilename.empty()) safeFilename = "track.flac";

    fs::path destDir = fromUtf8(targetRoot) / u8"Aqulify a telefonról" / fromUtf8(safeArtist) / fromUtf8(safeAlbum);
    fs::create_directories(destDir, ec);
    if (ec) return false;

    fs::path destFile = destDir / fromUtf8(safeFilename);
    if (fs::exists(destFile, ec)) {
        if (fs::file_size(src, ec) == fs::file_size(destFile, ec)) {
            outPath = utf8(destFile);
            rescan();
            return true;
        }
    }

    fs::copy_file(src, destFile, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;

    outPath = utf8(destFile);
    rescan();
    return true;
}

bool folderCover(const std::string& audioPath, std::string& mime, std::string& bytes) {
    const std::string cover = coverIn(fs::path(fromUtf8(realFilePath(audioPath))).parent_path());
    if (cover.empty() || !readFile(cover, bytes, kMaxCoverBytes)) return false;
    mime = mimeOf(cover);
    return true;
}

} // namespace ee_analyzer::library
