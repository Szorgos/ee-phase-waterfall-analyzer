#pragma once
/**
 * @file live_source.hpp
 * @brief Hangminőség M1b: mikor fusson az élő út (rendszerhang, zónák) 30 ms-os késési korlátja.
 *
 * Az élő korlát (ParamData::liveCapMs, live_quality.hpp) a képhez kötött hangnál kell (videó, hívás): ott a hosszú,
 * lineáris fázisú szűrő késése elcsúsztatja a hangot a képhez képest. Máskor a választott mód fut: a korlát csak az
 * ismert videós forrás miatt van (a tulajdonos döntése, 2026-12-14). Ez a fájl a döntést tartalmazza
 * (platformfüggetlen, tesztelhető); a hangforrások felismerése platformonként történik (Linux: PipeWire-regiszter,
 * pipewire_sink_node.hpp). macOS-en a felismerés NINCS MEGVALÓSÍTVA: ott az Automatikus mód nem korlátoz
 * (Reason::NoDetection), csak a Mindig rövid (capWithoutDetection). Windowson élő korlát nincs.
 *
 * Szabály (Automatikus mód):
 *  - ha van aktív videós forrás (a beépített lista vagy a felhasználó „video” jelölése szerint): korlát, azonnal;
 *  - az ismeretlen (pl. a böngésző) és a zenei forrás nem kapcsol korlátot;
 *  - induláskor nincs korlát;
 *  - a videó megszűnése után a korlát kReleaseMs múlva old fel (hiszterézis: a váltás le-fel úsztatással és
 *    késésugrással jár, ne billegjen); az idő csak akkor telik, ha közben más (nem videós) forrás szól;
 *  - ha nincs aktív forrás, a döntés marad (a csendben váltás fölösleges; a szüneteltetett videó folytatásakor így
 *    nincs újabb váltás);
 *  - Mindig rövidről Automatikusra váltva nincs várakozás: a kézi korlát nem videó miatt élt.
 *
 * A beépített zenei lista nevei csak itt, a kódban vannak; a felületre csak a felismert (a felhasználó által látott)
 * forrásnév kerül.
 */
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ee_analyzer::livesrc {

/** Az élő korlát üzemmódja (AudioOptions::liveCapMode). */
enum class Mode : int { Auto = 0, Short = 1, Long = 2 };

/** Egy alkalmazás besorolása (a felhasználó felülbírálása vagy a beépített lista szerint). */
enum class Kind : int { Unknown = 0, Music = 1, Video = 2 };

/** Miért ez a döntés (state.quality.liveCap.reason). */
enum class Reason : int {
    ManualShort = 0,   // a felhasználó: mindig rövid
    ManualLong = 1,    // a felhasználó: mindig hosszú (nincs korlát)
    NoDetection = 2,   // Automatikus, de ezen a platformon nincs forrásfelismerés: nincs korlát
    Idle = 3,          // nincs aktív forrás: az előző döntés marad
    Video = 4,         // van aktív videós (képhez kötött) forrás: korlát
    Unknown = 5,       // nincs videó, és van aktív ismeretlen forrás: nincs korlát
    Settling = 6,      // a videó megszűnt, de még nem telt el kReleaseMs: a korlát még marad
    Music = 7,         // nincs videó, csak zene szól: nincs korlát
};

inline constexpr int64_t kReleaseMs = 3000;      // a videó után ennyi (nem videós) lejátszás után old fel a korlát
inline constexpr size_t kMaxAppKeyLen = 128;     // az alkalmazásazonosító legnagyobb hossza (bájt)
inline constexpr size_t kMaxApps = 64;           // a felülbírálási lista legnagyobb mérete

inline const char* modeName(Mode m) {
    return m == Mode::Short ? "short" : m == Mode::Long ? "long" : "auto";
}
/** -1: ismeretlen név. */
inline int modeFromName(const std::string& s) {
    if (s == "auto") return static_cast<int>(Mode::Auto);
    if (s == "short") return static_cast<int>(Mode::Short);
    if (s == "long") return static_cast<int>(Mode::Long);
    return -1;
}
inline const char* kindName(Kind k) {
    return k == Kind::Music ? "music" : k == Kind::Video ? "video" : "unknown";
}
/** A felülbírálás neve: "music", "video"; "auto" (= nincs felülbírálás) -> 0; -1: ismeretlen név. */
inline int overrideFromName(const std::string& s) {
    if (s == "music") return static_cast<int>(Kind::Music);
    if (s == "video") return static_cast<int>(Kind::Video);
    if (s == "auto") return 0;
    return -1;
}
inline const char* reasonName(Reason r) {
    switch (r) {
    case Reason::ManualShort: return "manual_short";
    case Reason::ManualLong: return "manual_long";
    case Reason::NoDetection: return "no_detection";
    case Reason::Idle: return "idle";
    case Reason::Video: return "video";
    case Reason::Unknown: return "unknown";
    case Reason::Settling: return "settling";
    case Reason::Music: return "music";
    }
    return "unknown";
}

/**
 * Alkalmazásazonosító: kisbetűs, szóköz a végein nélkül, vezérlőkarakter nélkül, legfeljebb kMaxAppKeyLen bájt
 * (UTF-8 határon). Útvonalból (process.binary) csak a fájlnév marad. Üres: érvénytelen.
 */
inline std::string appKey(const std::string& raw) {
    std::string s = raw;
    if (const size_t slash = s.find_last_of('/'); slash != std::string::npos) s = s.substr(slash + 1);
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F || c == '"' || c == '\\') continue;
        out += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    const size_t b = out.find_first_not_of(' ');
    if (b == std::string::npos) return {};
    out = out.substr(b, out.find_last_not_of(' ') - b + 1);
    if (out.size() > kMaxAppKeyLen) {
        size_t cut = kMaxAppKeyLen;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
    }
    return out;
}

/**
 * A beépített lista (csak a kódban): zenei lejátszók és zenei szolgáltatások asztali alkalmazásai, illetve képhez
 * kötött hangot adó programok (videólejátszók, hívások). Ami nincs rajta, ismeretlen (nem kapcsol korlátot).
 * A böngésző szándékosan ismeretlen: ugyanaz a program ad zenét és videót; a felhasználó „video”-nak jelölheti.
 */
inline Kind builtinKind(const std::string& key) {
    static const char* const kMusic[] = {
        "spotify", "tidal", "tidal-hifi", "qobuz", "deezer", "deezer-desktop", "nuclear", "cider", "youtube-music",
        "strawberry", "clementine", "rhythmbox", "lollypop", "elisa", "amarok", "audacious", "deadbeef", "quodlibet",
        "cmus", "mpd", "music player daemon", "mopidy", "musikcube", "harmonoid", "gnome-music", "tauon",
        "tauonmb", "sayonara", "guayadeque", "exaile", "juk", "foobar2000", "roon", "plexamp", "feishin",
        "sublime-music", "shortwave", "goodvibes",
    };
    static const char* const kVideo[] = {
        "mpv", "vlc", "totem", "celluloid", "kodi", "smplayer", "haruna", "dragon", "parole", "showtime", "plex",
        "jellyfin",
        "zoom", "teams", "teams-for-linux", "discord", "skype", "slack", "obs", "steam", "webcord", "vesktop",
    };
    for (const char* m : kMusic) if (key == m) return Kind::Music;
    for (const char* v : kVideo) if (key == v) return Kind::Video;
    return Kind::Unknown;
}

/**
 * A saját videólejátszónk hangfolyamának neve (application.name; a felület adja meg). Nem kap korlátot: a kép a lánc
 * jelzett késéséhez igazodik, a hangminőségből nem veszünk el.
 */
inline constexpr const char* kOwnVideoName = "Aqulify Video";

/** Egy felismert hangforrás (a platform tölti ki). */
struct Source {
    std::string binary;   // pl. application.process.binary (lehet üres)
    std::string name;     // pl. application.name (a felületen ez látszik)
    bool active = false;  // most szól (Linux: RUNNING és a saját nyelőre kötve)
    bool ownVideo() const { return name == kOwnVideoName; }
};

/** Az azonosító, amire a felhasználó felülbírálása vonatkozik: a program fájlneve, ha ismert, különben a neve. */
inline std::string sourceKey(const Source& s) {
    std::string k = appKey(s.binary);
    return k.empty() ? appKey(s.name) : k;
}

/** A forrás besorolása: előbb a felhasználó jelölése (fájlnév, majd név), utána a beépített lista. */
inline Kind classify(const Source& s, const std::map<std::string, int>& overrides) {
    const std::string kb = appKey(s.binary), kn = appKey(s.name);
    for (const std::string* k : { &kb, &kn }) {
        if (k->empty()) continue;
        if (auto it = overrides.find(*k); it != overrides.end() && (it->second == 1 || it->second == 2))
            return static_cast<Kind>(it->second);
    }
    for (const std::string* k : { &kb, &kn }) {
        if (k->empty()) continue;
        if (const Kind b = builtinKind(*k); b != Kind::Unknown) return b;
    }
    return Kind::Unknown;
}

/**
 * Felismerés nélküli platformon (macOS) az üzemmód szerint: korlát csak Mindig rövid módban. Az Automatikus itt nem
 * korlátoz, mert ismert videós forrást nem lát.
 */
inline bool capWithoutDetection(int mode) { return mode == static_cast<int>(Mode::Short); }

struct Decision {
    bool cap = false;
    Reason reason = Reason::Idle;
};

/** A döntés hiszterézissel (egy példány egy motorhoz; nem szálbiztos, a hívó egy szálról hívja). */
class Decider {
public:
    Decision update(int64_t nowMs, Mode mode, bool detection, const std::vector<Source>& sources,
                    const std::map<std::string, int>& overrides) {
        const Mode prev = lastMode_;
        lastMode_ = mode;
        if (mode == Mode::Short) return set(true, Reason::ManualShort);
        if (mode == Mode::Long) return set(false, Reason::ManualLong);
        if (!detection) return set(false, Reason::NoDetection);
        // Mindig rövidről Automatikusra: a kézi korlát nem videó miatt élt, ezért nem vár feloldásra (a felhasználó
        // váltása azonnal hat; ha videó szól, alább rögtön visszakapcsol)
        if (prev == Mode::Short) { cap_ = false; releaseSince_ = -1; }
        bool any = false, video = false, unknown = false, own = false;
        for (const Source& s : sources) {
            if (!s.active) continue;
            any = true;
            if (s.ownVideo()) { own = true; continue; }
            const Kind k = classify(s, overrides);
            if (k == Kind::Video) video = true;
            else if (k == Kind::Unknown) unknown = true;
        }
        if (!any) { releaseSince_ = -1; return Decision{ cap_, Reason::Idle }; }
        if (video) return set(true, Reason::Video);
        const Reason why = unknown || own ? Reason::Unknown : Reason::Music;
        if (own) return set(false, why);   // egy korábbi videós forrás miatti korlát se maradjon rajta
        if (!cap_) return set(false, why);
        // A videó megszűnt, de a korlát még él: kReleaseMs nem videós lejátszás után old fel
        if (releaseSince_ < 0) releaseSince_ = nowMs;
        if (nowMs - releaseSince_ >= kReleaseMs) return set(false, why);
        return Decision{ true, Reason::Settling };
    }
    bool cap() const { return cap_; }

private:
    Decision set(bool cap, Reason r) {
        cap_ = cap;
        releaseSince_ = -1;
        return Decision{ cap, r };
    }
    bool cap_ = false;             // induláskor nincs korlát (csak ismert videós forrás kapcsolja be)
    int64_t releaseSince_ = -1;    // a videó utáni (nem videós) lejátszás kezdete; -1: nem várunk feloldásra
    Mode lastMode_ = Mode::Auto;   // az előző hívás üzemmódja
};

} // namespace ee_analyzer::livesrc
