#pragma once
/**
 * @file media_session.hpp
 * @brief „Most szól” és lejátszásvezérlés: a gépen futó lejátszó (pl. a TIDAL alkalmazás) adatai és parancsai.
 *
 * A lejátszót a rendszer saját médiavezérlésén át érjük el (Windows: SMTC, Linux: MPRIS, macOS: MediaRemote),
 * ugyanúgy, mint a billentyűzet médiagombjai: a hang útja és a lejátszó működése nem változik, a hangot az Aqulify
 * a szokott módon dolgozza fel. Ez a fájl a platformfüggetlen adatmodell és a vezérlési protokoll JSON alakja.
 */
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ee_analyzer::media {

struct Info {
    bool available = false;        // van-e vezérelhető lejátszó
    std::string app;               // a lejátszó neve (pl. "TIDAL")
    std::string title, artist, album;
    double duration = 0.0;         // másodperc (0: ismeretlen)
    double position = 0.0;         // másodperc, a positionAt időpontban
    std::chrono::steady_clock::time_point positionAt{};
    bool playing = false;
    bool canPlay = false, canPause = false, canNext = false, canPrevious = false, canSeek = false;
    std::string artId;             // a borító azonosítója (üres: nincs); változik, ha a borító változik
    // A forrás formátuma (csak a beépített lejátszó tudja): PCM-nél bitmélység + mintavétel, DSD-nél a DSD-mintavétel
    uint32_t fmtBits = 0;          // 0: ismeretlen (pl. veszteséges forrás)
    uint32_t fmtRate = 0;          // Hz; 0: nincs adat
    uint32_t fmtDsd = 0;           // az eredeti DSD-mintavétel Hz-ben (pl. 2822400); 0: nem DSD
    bool live = false;             // élő folyam (internetrádió): nincs hossza, a cím menet közben változik
    bool video = false;            // a sorból szóló videó (a képet a felület játssza)
    std::string lyricsId;          // a dalszöveg azonosítója (lyrics::LyricsService); üres: nincs szöveg
    std::string path;              // a szóló fájl útvonala, csak a motoron belül: a protokollba nem kerül ki
};

/**
 * Melyik lejátszó látszik a „most szól” sávon, és melyik kapja a lejátszásvezérlő parancsokat: a beépített lejátszó
 * vagy a gépen futó másik lejátszó (pl. TIDAL).
 *
 * A beépített lejátszó csak addig van elöl, amíg szól, vagy amíg más nem szól. Ha a helyi szám szünetel vagy véget
 * ért, és közben a másik lejátszó elindul, az kerül előre, és ott is marad (szünet után is), amíg a beépített lejátszó
 * újra meg nem szólal. Enélkül a sáv a helyi szám régi borítóját és álló idejét mutatná, a gombok pedig a
 * szüneteltetett helyi lejátszót vezérelnék. A mediaJson és a mediaCommand ugyanazt a példányt kérdezi, így a gombok
 * mindig azt a lejátszót vezérlik, amelyik látszik. Bármelyik szálról hívható.
 */
class SourcePicker {
public:
    /** true: a beépített lejátszó adatai és parancsai; false: a másik lejátszóé. */
    bool usePlayer(bool playerHasTrack, bool playerPlaying, bool externalAvailable, bool externalPlaying) {
        if (!playerHasTrack) { external_.store(false); return false; }
        if (playerPlaying) { external_.store(false); return true; }
        if (externalAvailable && externalPlaying) { external_.store(true); return false; }
        return !(external_.load() && externalAvailable);
    }

private:
    std::atomic<bool> external_{false};
};

/**
 * A lejátszó helyének igazítása a hallott hanghoz, ha a kimenet nem tud a mögötte lévő DSP-lánc késéséről (Linux,
 * megosztott mód: a lánc a virtuális hangeszközben fut). A szám végén (megállt, végig lejátszott) a hely marad.
 */
inline void subtractLatency(Info& m, double seconds) {
    if (!m.available || m.live || !(seconds > 0.0)) return;
    if (!m.playing && m.duration > 0.0 && m.position >= m.duration) return;
    m.position = m.position > seconds ? m.position - seconds : 0.0;
}

/** Engedélyezett parancsok a "media" üzenetben. */
inline bool validAction(const std::string& a) {
    return a == "play" || a == "pause" || a == "toggle" || a == "next" || a == "previous" || a == "seek" || a == "stop";
}

inline std::string jsonEscape(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else out += static_cast<char>(c);
    }
    return out;
}

/** A "status" üzenet "media" mezője; a pozíció a küldés pillanatára számolva. */
inline std::string toJson(const Info& m) {
    if (!m.available) return "{\"available\":false}";
    double pos = m.position;
    if (m.playing && m.positionAt.time_since_epoch().count() != 0)
        pos += std::chrono::duration<double>(std::chrono::steady_clock::now() - m.positionAt).count();
    if (m.duration > 0.0 && pos > m.duration) pos = m.duration;
    if (pos < 0.0) pos = 0.0;
    char num[96];
    std::snprintf(num, sizeof(num), "\"duration\":%.3f,\"position\":%.3f", m.duration, pos);
    std::string s = "{\"available\":true,\"app\":\"" + jsonEscape(m.app) + "\",\"title\":\"" + jsonEscape(m.title) +
                    "\",\"artist\":\"" + jsonEscape(m.artist) + "\",\"album\":\"" + jsonEscape(m.album) + "\",";
    s += num;
    s += ",\"playing\":";
    s += m.playing ? "true" : "false";
    s += ",\"can\":{\"play\":";
    s += m.canPlay ? "true" : "false";
    s += ",\"pause\":";
    s += m.canPause ? "true" : "false";
    s += ",\"next\":";
    s += m.canNext ? "true" : "false";
    s += ",\"previous\":";
    s += m.canPrevious ? "true" : "false";
    s += ",\"seek\":";
    s += m.canSeek ? "true" : "false";
    s += "},\"art\":\"" + jsonEscape(m.artId) + "\"";
    if (m.fmtRate > 0 || m.fmtDsd > 0)
        s += ",\"fmt\":{\"bits\":" + std::to_string(m.fmtBits) + ",\"rate\":" + std::to_string(m.fmtRate) +
             ",\"dsd\":" + std::to_string(m.fmtDsd) + "}";
    if (m.live) s += ",\"live\":true";
    if (m.video) s += ",\"kind\":\"video\"";
    if (!m.lyricsId.empty()) s += ",\"lyrics\":\"" + jsonEscape(m.lyricsId) + "\"";
    s += "}";
    return s;
}

/**
 * A "media" mező (toJson kimenete), ahogy a nem jogosult eszköz kapja: a sorból szóló film címe helyett "Film"; minden más, a zene is változatlan.
 */
inline std::string hideFilm(std::string json) {
    if (json.find(",\"kind\":\"video\"") == std::string::npos) return json;   // a szövegekben az idézőjel \", ez ott nem fordulhat elő
    size_t at = 0;
    for (const char* key : { "\"title\":\"", "\"artist\":\"", "\"album\":\"" }) {
        const size_t from = json.find(key, at);
        if (from == std::string::npos) return "{\"available\":false}";
        const size_t a = from + std::char_traits<char>::length(key);
        size_t b = a;
        while (b < json.size() && json[b] != '"') b += json[b] == '\\' ? 2 : 1;
        const std::string shown = key[1] == 't' ? "Film" : "";
        json.replace(a, std::min(b, json.size()) - a, shown);
        at = a + shown.size();
    }
    return json;
}

/** Egyszerű, gyors kivonat a borító azonosításához (FNV-1a, 64 bit). */
inline std::string hashId(const std::string& data) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

/** Ismert lejátszó neve az azonosítójából (Windows AUMID, MPRIS név, macOS csomagazonosító); üres, ha ismeretlen. */
inline std::string knownApp(const std::string& id) {
    std::string low;
    for (char c : id) low += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    struct Known { const char* key; const char* name; };
    static const Known known[] = {
        { "tidal", "TIDAL" }, { "spotify", "Spotify" }, { "qobuz", "Qobuz" }, { "deezer", "Deezer" },
        { "applemusic", "Apple Music" }, { "com.apple.music", "Apple Music" }, { "foobar", "foobar2000" },
        { "msedge", "Microsoft Edge" }, { "chrome", "Google Chrome" }, { "chromium", "Chromium" },
        { "firefox", "Firefox" }, { "vlc", "VLC" }, { "roon", "Roon" }, { "strawberry", "Strawberry" },
        { "rhythmbox", "Rhythmbox" }, { "elisa", "Elisa" }, { "mpv", "mpv" }, { "zunemusic", "Media Player" },
    };
    for (const auto& k : known)
        if (low.find(k.key) != std::string::npos) return k.name;
    return {};
}

/** A lejátszó alkalmazás olvasható neve: ismert név, különben az azonosító értelmes része. */
inline std::string friendlyApp(const std::string& id) {
    if (std::string k = knownApp(id); !k.empty()) return k;
    // az azonosító utolsó, értelmes része (pl. "C:\\...\\player.exe" -> "player", "org.x.Player" -> "Player")
    std::string s = id;
    const size_t slash = s.find_last_of("\\/");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    if (s.size() > 4 && (s.compare(s.size() - 4, 4, ".exe") == 0 || s.compare(s.size() - 4, 4, ".EXE") == 0)) s.resize(s.size() - 4);
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < s.size()) s = s.substr(dot + 1);
    const size_t bang = s.find('!');
    if (bang != std::string::npos) s = s.substr(0, bang);
    return s;
}

} // namespace ee_analyzer::media
