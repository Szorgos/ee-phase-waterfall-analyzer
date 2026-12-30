/**
 * @file video_controller.cpp
 * @brief Videó a lejátszási sorban, motoroldal (lásd video_controller.hpp).
 */
#include "video_controller.hpp"
#include "film_folder.hpp"
#include "film_series.hpp"
#include "video_types.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>

namespace ee_analyzer::player {

namespace {
constexpr double kLfeOff = -100;   // a mélysugárzó-csatorna nincs a lekeverésben (alapállás)
constexpr size_t kMaxTracks = 64, kMaxChapters = 500, kMaxText = 200, kMaxScreens = 16, kMaxHosts = 8, kMaxDecoders = 128, kMaxFeatures = 32;

std::string q(const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; }

std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof(b), "%.3f", std::isfinite(v) ? std::clamp(v, -1e9, 1e9) : 0.0);
    return b;
}

/** Szöveg a gazdától: hosszkorlát karakterhatáron; hibás UTF-8: üres. */
std::string text(const json::Value* v, size_t max = kMaxText) {
    std::string s = v ? v->stringOr("") : "";
    if (!validUtf8(s)) return {};
    if (s.size() > max) {
        size_t cut = max;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
        s.resize(cut);
    }
    return s;
}

double number(const json::Value* v, double def = 0.0) {
    const double d = v && v->type == json::Value::Type::Number ? v->num : def;
    return std::isfinite(d) ? std::clamp(d, -1e9, 1e9) : def;
}
bool boolean(const json::Value* v) { return v && v->type == json::Value::Type::Bool && v->b; }

/** A tétel jele az üzenetből (0: nincs vagy hibás). */
uint64_t tokenOf(const json::Value& msg) {
    const double d = number(msg.get("token"), 0.0);
    return d >= 1.0 && d <= 1e9 && d == std::floor(d) ? static_cast<uint64_t>(d) : 0;
}

/** Egy lejátszási beállítás ellenőrzése: a JSON-értéke, vagy üres, ha a kulcs ismeretlen vagy az érték hibás. */
std::string settingJson(const std::string& key, const json::Value& v) {
    struct Range { const char* key; double lo, hi; bool whole; };
    static const Range kRanges[] = {
        { "aid", -1, 999, true }, { "sid", -1, 999, true }, { "speed", 0.25, 4, false }, { "audioDelayMs", -10000, 10000, true },
        { "sid2", -1, 999, true }, { "subDelayMs", -600000, 600000, true }, { "subPos", 0, 150, false }, { "subScale", 0.2, 5, false },
        { "centerDb", -6, 9, false }, { "lfeDb", kLfeOff, 6, false },   // csak 5.1-nél hat; a lekeverés a gazdáé
        { "brightness", -50, 50, true }, { "contrast", -50, 50, true }, { "saturation", -50, 50, true }, { "gamma", 0.5, 2, false },
    };
    if (key == "aspect") {
        const std::string a = text(&v, 16);
        return a == "original" || a == "fill" || a == "stretch" ? q(a) : "";
    }
    if (key == "crop") { const std::string a = text(&v, 8); return a == "off" || a == "auto" ? q(a) : ""; }
    if (key == "mirror" || key == "keepPicture") return v.type != json::Value::Type::Bool ? "" : v.b ? "true" : "false";
    if (key == "channels") {   // csak kétcsatornás hangnál hat; a választást a gazda végzi
        const std::string c = text(&v, 16);
        return c == "stereo" || c == "mono" || c == "swap" || c == "left" || c == "right" ? q(c) : "";
    }
    if (v.type != json::Value::Type::Number || !std::isfinite(v.num) || (key == "sid2" && v.num == 0)) return {};
    if (key == "rotate") return v.num == 0 || v.num == 90 || v.num == 180 || v.num == 270 ? std::to_string(static_cast<int>(v.num)) : "";
    for (const auto& r : kRanges)
        if (key == r.key && v.num >= r.lo && v.num <= r.hi && (!r.whole || v.num == std::floor(v.num)))
            return r.whole ? std::to_string(static_cast<int>(v.num)) : num(v.num);
    return {};
}

/** Amit filmenként megjegyzünk, az alapértékével: az alapértékűt nem írjuk ki. A sebesség és a felirat mérete nem ilyen. */
const std::pair<const char*, std::string> kRemembered[] = {
    { "aid", "0" }, { "sid", "0" }, { "sid2", "-1" }, { "audioDelayMs", "0" }, { "subDelayMs", "0" }, { "aspect", "\"original\"" }, { "rotate", "0" },
    { "mirror", "false" }, { "centerDb", num(0) }, { "lfeDb", num(kLfeOff) }, { "channels", "\"stereo\"" },
    { "crop", "\"off\"" }, { "keepPicture", "false" },
    { "brightness", "0" }, { "contrast", "0" }, { "saturation", "0" }, { "gamma", num(1) },
};
/** Melyik képesség kell a beállításhoz (üres: minden ablak tudja). A színek csak a „Jegyezd meg ennél a filmnél” kérésre maradnak meg. */
bool isColor(const std::string& key) { return key == "brightness" || key == "contrast" || key == "saturation" || key == "gamma"; }
const char* needs(const std::string& key) { return isColor(key) || key == "keepPicture" ? "picture" : key == "crop" ? "crop" : key == "channels" ? "channels" : key == "sid2" ? "sub2" : ""; }

/** A feliratok kinézete, az egész programra: kulcs, alapérték, lehetséges értékek (a szín "#RRGGBB"). */
struct StyleKey { const char* key; const char* def; std::vector<const char*> values; };
const StyleKey kSubStyle[] = {
    { "subStyle", "box", { "box", "outline", "yellow", "custom" } }, { "subFont", "sans", { "sans", "serif", "mono" } }, { "subColor", "#FFFFFF", {} },
    { "subOutline", "none", { "none", "thin", "thick" } }, { "subBox", "solid", { "none", "half", "solid" } },
};
/** Ismert kulcs és jó érték JSON-ban; üres: hibás. known: a feliratstílus kulcsa-e. */
std::string styleJson(const std::string& key, const json::Value& v, bool* known = nullptr) {
    for (const auto& k : kSubStyle) {
        if (key != k.key) continue;
        if (known) *known = true;
        std::string s = text(&v, 16);
        if (!k.values.empty()) return std::any_of(k.values.begin(), k.values.end(), [&](const char* x) { return s == x; }) ? q(s) : "";
        if (s.size() != 7 || s[0] != '#') return {};
        for (size_t i = 1; i < s.size(); ++i) {
            if (s[i] >= 'a' && s[i] <= 'f') s[i] = static_cast<char>(s[i] - 'a' + 'A');
            if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'F'))) return {};
        }
        return q(s);
    }
    return {};
}
bool pictureSub(const std::string& codec) { return codec == "hdmv_pgs_subtitle" || codec == "dvd_subtitle" || codec == "dvb_subtitle" || codec == "xsub"; }

std::string settingsJson(const VideoStore::Settings& m) {
    std::string s = "{";
    for (const auto& [k, v] : m) s += (s.size() > 1 ? ",\"" : "\"") + k + "\":" + v;
    return s + "}";
}

std::string voiceJson(const VideoStore::Voice& v) {
    return v.off ? "{\"off\":true}" : "{\"lang\":" + q(v.lang) + ",\"title\":" + q(v.title) + "}";
}
VideoStore::Voice voiceOf(const json::Value* v) {
    return v ? VideoStore::Voice{ text(v->get("lang"), 16), text(v->get("title")), boolean(v->get("off")) } : VideoStore::Voice{};
}

std::filesystem::path u8Path(const std::string& p) {
    return std::filesystem::path(std::u8string(p.begin(), p.end()));
}
/** Fájl teljes útvonala lehet-e; a fájl megléte nem számít. */
bool isFilePath(const std::string& p) { return !p.empty() && p.size() < 4096 && validUtf8(p) && u8Path(p).is_absolute(); }
std::string fileName(const std::string& path) {
    const auto s = u8Path(path).filename().u8string();
    return std::string(s.begin(), s.end());
}
std::string stem(const std::string& path) {
    const auto s = u8Path(path).stem().u8string();
    return std::string(s.begin(), s.end());
}
} // namespace

// ------------------------------------------------------------------ VideoStore

bool VideoStore::isVideoPath(const std::string& path) { return isVideoFile(path); }

VideoStore::Entry* VideoStore::findLocked(const std::string& id) {
    auto it = std::find_if(items_.begin(), items_.end(), [&](const Entry& e) { return e.id == id; });
    return it == items_.end() ? nullptr : &*it;
}

bool VideoStore::add(const std::string& path, QueueItem& item, std::string* error) {
    auto fail = [&](const char* e) { if (error) *error = e; return false; };
    if (path.empty() || path.size() >= 4096 || !validUtf8(path) || !u8Path(path).is_absolute()) return fail("file");
    if (!isVideoPath(path)) return fail("not_video");
    std::error_code ec;
    if (!std::filesystem::is_regular_file(u8Path(path), ec)) return fail("file");
    Entry e;
    e.id = "v_" + media::hashId(path);
    e.path = path;
    e.title = stem(path);
    std::lock_guard<std::mutex> lk(m_);
    if (const Entry* old = findLocked(e.id)) { e.duration = old->duration; e.position = old->position; e.settings = old->settings; e.audioFile = old->audioFile; }
    std::erase_if(items_, [&](const Entry& x) { return x.id == e.id; });
    items_.insert(items_.begin(), e);
    if (items_.size() > kMaxItems) items_.resize(kMaxItems);
    saveLocked();
    item = QueueItem{};
    item.id = e.id;
    item.title = e.title;
    item.duration = e.duration;
    item.kind = QueueItem::Kind::Video;
    return true;
}

/** A cím utolsó része lekérdezés nélkül (jelszó, kulcs nem látszik); ha nincs, a kiszolgáló neve. */
static std::string urlTitle(const std::string& url) {
    std::string s = url.substr(url.find("://") + 3);
    s = s.substr(0, s.find_first_of("?#"));
    const size_t slash = s.find('/');
    std::string host = s.substr(0, slash), raw = slash == std::string::npos ? "" : s.substr(s.find_last_of('/') + 1), out;
    if (const size_t at = host.find_last_of('@'); at != std::string::npos) host = host.substr(at + 1);
    for (size_t i = 0; i < raw.size(); ++i) {
        const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
        if (raw[i] == '%' && i + 2 < raw.size() && hex(raw[i + 1]) >= 0 && hex(raw[i + 2]) >= 0) { out += static_cast<char>(hex(raw[i + 1]) * 16 + hex(raw[i + 2])); i += 2; }
        else out += raw[i];
    }
    if (const size_t dot = out.find_last_of('.'); dot != std::string::npos && dot > 0) out.resize(dot);
    const bool bad = out.empty() || out.size() > kMaxText || !validUtf8(out) || std::any_of(out.begin(), out.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
    return bad ? host : out;
}

bool VideoStore::addUrl(const std::string& url, QueueItem& item, std::string* error) {
    if (!isVideoUrl(url)) { if (error) *error = "bad_url"; return false; }
    Entry e;
    e.id = "v_" + media::hashId(url);
    e.path = url;
    e.title = urlTitle(url);
    e.url = true;
    std::lock_guard<std::mutex> lk(m_);
    if (const Entry* old = findLocked(e.id)) { e.duration = old->duration; e.position = old->position; e.settings = old->settings; e.audioFile = old->audioFile; }
    std::erase_if(items_, [&](const Entry& x) { return x.id == e.id; });
    items_.insert(items_.begin(), e);
    if (items_.size() > kMaxItems) items_.resize(kMaxItems);
    item = QueueItem{};
    item.id = e.id;
    item.title = e.title;
    item.duration = e.duration;
    item.kind = QueueItem::Kind::Video;
    return true;
}

bool VideoStore::resolve(const std::string& id, std::string& path) const {
    {
        std::lock_guard<std::mutex> lk(m_);
        for (const auto& e : items_)
            if (e.id == id) { path = e.path; return true; }
        for (const auto& [b, p] : beside_)
            if (b == id) { path = p; return true; }
    }
    return library_ && library_(id, path);
}

void VideoStore::started(const std::string& id) {
    std::string path;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (findLocked(id)) return;
    }
    if (!resolve(id, path)) return;
    std::lock_guard<std::mutex> lk(m_);
    if (findLocked(id)) return;
    Entry e;
    e.id = id;
    e.path = path;
    e.title = stem(path);
    items_.insert(items_.begin(), std::move(e));
    if (items_.size() > kMaxItems) items_.resize(kMaxItems);
    saveLocked();
}

void VideoStore::watchLocked(const std::string& id, bool on) {
    if (!on) { watched_.erase(id); return; }
    watched_[id] = static_cast<int64_t>(std::time(nullptr));
    if (watched_.size() > kMaxWatched)
        watched_.erase(std::min_element(watched_.begin(), watched_.end(), [](const auto& a, const auto& b) { return a.second < b.second; }));
}

void VideoStore::finished(const std::string& id) {
    std::lock_guard<std::mutex> lk(m_);
    Entry* e = findLocked(id);
    if (!e || !resume_ || (e->position == 0.0 && (e->url || watched_.count(id)))) return;
    e->position = 0.0;
    if (!e->url) watchLocked(id, true);
    ++filmsRev_;
    saveLocked();
}

void VideoStore::setWatched(const std::vector<std::string>& ids, bool on) {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& id : ids) {
        Entry* e = findLocked(id);
        if (!isVideoId(id) || (e && e->url)) continue;
        watchLocked(id, on);
        if (e && on) e->position = 0.0;
    }
    ++filmsRev_;
    saveLocked();
}

void VideoStore::startOver(const std::string& id) { std::lock_guard<std::mutex> lk(m_); fromStart_ = id; }

double VideoStore::startAt(const std::string& id, bool& fromStart) {
    {
        std::lock_guard<std::mutex> lk(m_);
        fromStart = !fromStart_.empty() && fromStart_ == id;
        fromStart_.clear();
    }
    return fromStart ? 0.0 : resumeAt(id);
}

std::map<std::string, VideoStore::State> VideoStore::states() const {
    std::lock_guard<std::mutex> lk(m_);
    std::map<std::string, State> m;
    for (size_t i = 0; i < items_.size(); ++i) m[items_[i].id] = { items_[i].duration, items_[i].position, i + 1, 0 };
    for (const auto& [id, when] : watched_) m[id].watched = when;
    return m;
}

bool VideoStore::item(const std::string& id, QueueItem& out) const {
    std::unique_lock<std::mutex> lk(m_);
    for (const auto& e : items_)
        if (e.id == id) {
            out = QueueItem{};
            out.id = e.id;
            out.title = e.title;
            out.duration = e.duration;
            out.kind = QueueItem::Kind::Video;
            lk.unlock();
            if (out.duration <= 0.0 && libraryLength_) out.duration = libraryLength_(id);
            return true;
        }
    lk.unlock();
    std::string path;
    if (!resolve(id, path)) return false;
    out = QueueItem{};
    out.id = id;
    out.title = stem(path);
    out.duration = libraryLength_ ? libraryLength_(id) : 0.0;
    out.kind = QueueItem::Kind::Video;
    return true;
}

bool VideoStore::isUrl(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    return std::any_of(items_.begin(), items_.end(), [&](const Entry& e) { return e.url && e.id == id; });
}

PlayQueue::Beside VideoStore::beside(const FilmFolder& f) {
    {
        std::lock_guard<std::mutex> lk(m_);
        beside_.clear();
        for (const auto& p : f.paths) beside_.emplace_back("v_" + media::hashId(p), p);
        saveLocked();
    }
    PlayQueue::Beside b;
    for (size_t i = 0; i < f.paths.size(); ++i) {
        QueueItem it;
        if (i != f.at && item("v_" + media::hashId(f.paths[i]), it)) (i < f.at ? b.before : b.after).push_back(std::move(it));
    }
    return b;
}

void VideoStore::known(const std::string& id, double& duration, double& position) const {
    {
        std::lock_guard<std::mutex> lk(m_);
        for (const auto& e : items_)
            if (e.id == id) { duration = e.duration; position = e.position; break; }
    }
    if (duration <= 0.0 && libraryLength_) duration = libraryLength_(id);
}

std::string VideoStore::pathsJson(const std::vector<std::string>& ids) const {
    std::string s = "{\"type\":\"video_paths\",\"items\":[";
    bool first = true;
    for (const auto& id : ids) {
        std::string path;
        if (!resolve(id, path) || isVideoUrl(path) || !validUtf8(path)) continue;
        s += (first ? "{\"id\":" : ",{\"id\":") + q(id) + ",\"path\":" + q(path) + "}";
        first = false;
    }
    return s + "]}";
}

std::string VideoStore::listJson() const {
    std::vector<Entry> v;
    {
        std::lock_guard<std::mutex> lk(m_);
        v.assign(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(std::min(items_.size(), kMaxListed)));
    }
    std::string s = "{\"type\":\"video_list\",\"items\":[";
    for (size_t i = 0; i < v.size(); ++i) {
        std::error_code ec;
        const bool there = v[i].url || std::filesystem::is_regular_file(u8Path(v[i].path), ec);   // a zár nélkül
        s += (i ? ",{" : "{") + std::string("\"id\":") + q(v[i].id) + ",\"title\":" + q(v[i].title) + ",\"duration\":" + num(v[i].duration) +
             ",\"position\":" + num(v[i].position) + ",\"available\":" + (there ? "true" : "false") + "}";
    }
    return s + "]}";
}

double VideoStore::resumeAt(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    if (!resume_) return 0.0;
    for (const auto& e : items_)
        if (e.id == id) return e.position;
    return 0.0;
}

void VideoStore::remember(const std::string& id, double position, double duration) {
    std::lock_guard<std::mutex> lk(m_);
    Entry* e = findLocked(id);
    if (!e || !resume_) return;
    const bool keep = position >= kMinResumeSeconds && (duration <= 0 || position < duration * kEndFraction);
    const double p = keep ? position : 0.0, d = duration > 0 ? duration : e->duration;
    const bool seen = duration > 0 && position >= duration * kEndFraction && !e->url && !watched_.count(id);
    if (p == e->position && d == e->duration && !seen) return;
    if (seen) watchLocked(id, true);
    if (seen || d != e->duration || (p > 0) != (e->position > 0)) ++filmsRev_;
    e->position = p;
    e->duration = d;
    saveLocked();
}

VideoStore::Settings VideoStore::settings(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& e : items_)
        if (e.id == id) return e.settings;
    return {};
}

void VideoStore::setSettings(const std::string& id, const Settings& s) {
    Settings keep;
    for (const auto& [k, def] : kRemembered)
        if (const auto it = s.find(k); it != s.end() && it->second != def) keep.insert(*it);
    if (!keep.count("keepPicture")) std::erase_if(keep, [](const auto& e) { return isColor(e.first); });
    std::lock_guard<std::mutex> lk(m_);
    Entry* e = findLocked(id);
    if (!e || e->settings == keep) return;
    e->settings = std::move(keep);
    saveLocked();
}

std::string VideoStore::audioFile(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& e : items_)
        if (e.id == id) return e.audioFile;
    return {};
}
void VideoStore::setAudioFile(const std::string& id, const std::string& path) {
    std::lock_guard<std::mutex> lk(m_);
    Entry* e = findLocked(id);
    if (!e || e->audioFile == path) return;
    e->audioFile = path;
    saveLocked();
}

/** A film mappája, ha a nevében sorszám van, de sorozatnév nincs; nullopt: nem sorozat része. */
static std::optional<std::string> seriesDir(const std::string& path) {
    Episode e;
    const std::string name = stem(path);
    const bool two = name.size() > 2 && std::isdigit(static_cast<unsigned char>(name[0])) && std::isdigit(static_cast<unsigned char>(name[1])) && name[2] == ' ';
    if (!parseEpisode(name, e) && !(two && parseEpisode("0" + name, e))) return {};   // „10 Cím”: a mappa jelenti a sorozatot
    return e.series.empty() ? path.substr(0, path.size() - fileName(path).size()) : std::string();
}

bool VideoStore::ofSeries(const Series& s, const std::string& path) {
    const auto dir = seriesDir(path);
    return dir && *dir == s.dir && (!dir->empty() || sameSeries(s.title, stem(path)));
}

void VideoStore::setSeriesVoice(const std::string& id, bool audio, const Voice& v) {
    std::lock_guard<std::mutex> lk(m_);
    const Entry* e = findLocked(id);
    const auto dir = e && !e->url ? seriesDir(e->path) : std::nullopt;
    if (!dir) return;
    Series s;
    if (const auto it = std::find_if(series_.begin(), series_.end(), [&](const Series& x) { return ofSeries(x, e->path); }); it != series_.end()) {
        s = *it;
        series_.erase(it);
    }
    s.title = e->title;
    s.dir = *dir;
    (audio ? s.audio : s.sub) = v;
    if (!s.audio.empty() || !s.sub.empty()) series_.insert(series_.begin(), std::move(s));
    if (series_.size() > kMaxSeries) series_.resize(kMaxSeries);
    saveLocked();
}
VideoStore::Voice VideoStore::seriesVoice(const std::string& id, bool audio) const {
    std::string path;
    if (!resolve(id, path) || isVideoUrl(path)) return {};
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& s : series_) if (ofSeries(s, path)) return audio ? s.audio : s.sub;
    return {};
}

void VideoStore::setResume(bool on) {
    std::lock_guard<std::mutex> lk(m_);
    if (resume_ == on) return;
    resume_ = on;
    if (!on) for (auto& e : items_) e.position = 0.0;
    ++filmsRev_;
    saveLocked();
}
bool VideoStore::resume() const { std::lock_guard<std::mutex> lk(m_); return resume_; }

void VideoStore::setNight(bool on) {
    std::lock_guard<std::mutex> lk(m_);
    if (night_ == on) return;
    night_ = on;
    saveLocked();
}
bool VideoStore::night() const { std::lock_guard<std::mutex> lk(m_); return night_; }

VideoStore::Settings VideoStore::subtitleStyle() const {
    std::lock_guard<std::mutex> lk(m_);
    Settings s = subStyle_;
    for (const auto& k : kSubStyle) s.emplace(k.key, q(k.def));
    return s;
}
bool VideoStore::setSubtitleStyle(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& k : kSubStyle) {
        if (key != k.key) continue;
        const auto it = subStyle_.find(key);
        if ((it == subStyle_.end() ? q(k.def) : it->second) == value) return false;
        if (value == q(k.def)) subStyle_.erase(key);
        else subStyle_[key] = value;
        saveLocked();
        return true;
    }
    return false;
}

std::string VideoStore::docLocked() const {
    std::string s = std::string("{\"version\":1,\"resume\":") + (resume_ ? "true" : "false") + (night_ ? ",\"night\":true" : "") +
                    (subStyle_.empty() ? "" : ",\"subtitles\":" + settingsJson(subStyle_)) + ",\"items\":[";
    bool first = true;
    for (const Entry& e : items_) {
        if (e.url) continue;
        s += (first ? "{" : ",{") + std::string("\"path\":") + q(e.path) + ",\"duration\":" + num(e.duration) + ",\"position\":" + num(e.position) +
             (e.settings.empty() ? "" : ",\"settings\":" + settingsJson(e.settings)) + (e.audioFile.empty() ? "" : ",\"audioFile\":" + q(e.audioFile)) + "}";
        first = false;
    }
    s += "]";
    for (size_t i = 0; i < beside_.size(); ++i) s += (i ? "," : ",\"beside\":[") + q(beside_[i].second);
    if (!beside_.empty()) s += "]";
    for (size_t i = 0; i < series_.size(); ++i)
        s += (i ? "," : ",\"series\":[") + std::string("{\"title\":") + q(series_[i].title) + (series_[i].dir.empty() ? "" : ",\"dir\":" + q(series_[i].dir)) + ",\"audio\":" + voiceJson(series_[i].audio) + ",\"sub\":" + voiceJson(series_[i].sub) + "}";
    if (!series_.empty()) s += "]";
    first = true;
    for (const auto& [id, when] : watched_) { s += (first ? ",\"watched\":{" : ",") + q(id) + ":" + std::to_string(when); first = false; }
    return s + (first ? "}" : "}}");
}
std::string VideoStore::doc() const { std::lock_guard<std::mutex> lk(m_); return docLocked(); }

bool VideoStore::load(const std::string& doc) {
    json::Value v;
    if (doc.empty() || !json::parse(doc, v)) return false;
    const json::Value* arr = v.get("items");
    std::lock_guard<std::mutex> lk(m_);
    if (const json::Value* r = v.get("resume"); r && r->type == json::Value::Type::Bool) resume_ = r->b;
    night_ = boolean(v.get("night"));
    subStyle_.clear();
    if (const json::Value* s = v.get("subtitles"))
        for (const auto& k : kSubStyle)
            if (const json::Value* x = s->get(k.key))
                if (std::string j = styleJson(k.key, *x); !j.empty() && j != q(k.def)) subStyle_[k.key] = std::move(j);
    beside_.clear();
    if (const json::Value* b = v.get("beside"); b && b->type == json::Value::Type::Array)
        for (const auto& x : b->arr)
            if (const std::string p = x.stringOr(""); beside_.size() < kMaxBeside && isFilePath(p) && isVideoPath(p)) beside_.emplace_back("v_" + media::hashId(p), p);
    series_.clear();
    if (const json::Value* a = v.get("series"); a && a->type == json::Value::Type::Array)
        for (const auto& x : a->arr)
            if (Series s{ text(x.get("title"), 4096), text(x.get("dir"), 4096), voiceOf(x.get("audio")), voiceOf(x.get("sub")) }; series_.size() < kMaxSeries && !s.title.empty()) series_.push_back(std::move(s));
    watched_.clear();
    if (const json::Value* w = v.get("watched"); w && w->type == json::Value::Type::Object)
        for (const auto& [id, when] : w->obj)
            if (watched_.size() < kMaxWatched && isVideoId(id) && id.size() <= 64) watched_[id] = static_cast<int64_t>(std::max(1.0, when.numberOr(1.0)));
    items_.clear();
    if (!arr || arr->type != json::Value::Type::Array) return true;
    for (const auto& x : arr->arr) {
        if (items_.size() >= kMaxItems) break;
        Entry e;
        e.path = x.get("path") ? x.get("path")->stringOr("") : "";
        if (e.path.empty() || !validUtf8(e.path)) continue;
        e.id = "v_" + media::hashId(e.path);   // az azonosító mindig az útvonalból jön
        e.title = stem(e.path);
        e.duration = std::max(0.0, number(x.get("duration")));
        e.position = resume_ ? std::max(0.0, number(x.get("position"))) : 0.0;
        if (const json::Value* s = x.get("settings"))
            for (const auto& [k, def] : kRemembered)
                if (const json::Value* v = s->get(k))
                    if (std::string j = settingJson(k, *v); !j.empty()) e.settings[k] = std::move(j);
        if (const json::Value* a = x.get("audioFile"); a && isFilePath(a->stringOr(""))) e.audioFile = a->stringOr("");
        items_.push_back(std::move(e));
    }
    return true;
}

// ------------------------------------------------------------------ VideoController

const char* VideoController::stName(St s) {
    switch (s) {
    case St::Idle: return "idle";
    case St::Opening: return "opening";
    case St::Playing: return "playing";
    case St::Paused: return "paused";
    case St::Ended: return "ended";
    case St::Error: return "error";
    }
    return "idle";
}

VideoController::~VideoController() {
    {
        std::lock_guard<std::mutex> lk(listM_);
        listQuit_ = true;
    }
    listCv_.notify_all();
    if (listTh_.joinable()) listTh_.join();
}

void VideoController::listThreadLocked() {
    if (listTh_.joinable()) return;
    listTh_ = std::thread([this] {
        std::unique_lock<std::mutex> l(listM_);
        for (;;) {
            listCv_.wait(l, [this] { return listQuit_ || !listFor_.empty() || !pathsFor_.empty(); });
            if (listQuit_) return;
            std::vector<uint64_t> to;
            decltype(pathsFor_) paths;
            to.swap(listFor_);
            paths.swap(pathsFor_);
            l.unlock();
            if (cfg_.send && !to.empty()) {
                const std::string s = store_.listJson();
                for (uint64_t c : to) cfg_.send(c, s);
            }
            if (cfg_.send) for (const auto& [c, ids] : paths) cfg_.send(c, store_.pathsJson(ids));
            l.lock();
        }
    });
}

void VideoController::sendList(uint64_t client) {
    {
        std::lock_guard<std::mutex> lk(listM_);
        if (std::find(listFor_.begin(), listFor_.end(), client) == listFor_.end()) listFor_.push_back(client);
        listThreadLocked();
    }
    listCv_.notify_all();
}

void VideoController::nothingOpened(const QueueItem&, const std::string& error, size_t) {
    std::lock_guard<std::mutex> lk(m_);
    if (token_ != 0 || error.empty()) return;
    error_ = error;
    errorCodec_.clear();
    bumpLocked();
}

void VideoController::run(Out& o) {
    syncNight();   // előbb a lánc: a film hangja már az éjszakai móddal indul, és a megállása után ürül
    if (cfg_.send) for (const auto& [c, t] : o.msgs) cfg_.send(c, t);
    if (o.silenced && cfg_.silenced) cfg_.silenced();
    if (o.endedTok && cfg_.ended) cfg_.ended(o.endedTok);
    if (o.failedTok && cfg_.failed) cfg_.failed(o.failedTok, o.fatal);
}

void VideoController::syncNight() {
    if (!cfg_.night) return;
    std::lock_guard<std::mutex> order(nightM_);
    bool on;
    {
        std::lock_guard<std::mutex> lk(m_);
        on = filmLocked() && store_.night();
    }
    if (on != nightOn_) cfg_.night(nightOn_ = on);
    const bool limiter = on && cfg_.nightLimiter && cfg_.nightLimiter();
    std::lock_guard<std::mutex> lk(m_);
    if (limiter == nightLimiter_) return;
    nightLimiter_ = limiter;
    bumpLocked();
}

void VideoController::compressorTouched() {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (!cfg_.night || !filmLocked() || !store_.night()) return;
        store_.setNight(false);
        bumpLocked();
    }
    syncNight();
}

VideoController::Host* VideoController::hostLocked(uint64_t client) {
    for (auto& h : hosts_) if (h.client == client) return &h;
    return nullptr;
}
VideoController::Host* VideoController::bestHostLocked() {
    for (auto it = hosts_.rbegin(); it != hosts_.rend(); ++it) if (it->ready) return &*it;
    return hosts_.empty() ? nullptr : &hosts_.back();
}

void VideoController::cmdLocked(Out& o, const std::string& body) {
    if (client_ == 0 || token_ == 0) return;
    o.msgs.emplace_back(client_, "{\"type\":\"video_cmd\",\"token\":" + std::to_string(token_) + "," + body + "}");
}

double VideoController::positionLocked() const {
    double p = pos_;
    if (advancing_ && !landing_ && st_ == St::Playing) p += std::chrono::duration<double>(clock::now() - posAt_).count();
    return duration_ > 0 ? std::min(p, duration_) : p;
}

void VideoController::rememberLocked() {
    if (token_ == 0 || st_ == St::Idle || st_ == St::Opening || st_ == St::Error) return;
    if (st_ == St::Ended) store_.finished(item_.id);
    else store_.remember(item_.id, positionLocked(), duration_);
    saveSettingsLocked();
    savedAt_ = clock::now();
}

void VideoController::saveSettingsLocked() {
    settingsAt_ = {};
    if (remember_) store_.setSettings(item_.id, settings_);
}

void VideoController::keepVoiceLocked(const std::string& key) {
    const bool audio = key == "aid";
    const auto it = settings_.find(key);
    if (!remember_ || it == settings_.end() || (!audio && key != "sid")) return;
    const int id = std::atoi(it->second.c_str());
    VideoStore::Voice v;
    v.off = !audio && id < 0;
    if (id < 0 && audio) return;   // a kikapcsolt hang csak ennek a filmnek szól
    if (id > 0) {
        const auto t = std::find_if(tracks_.begin(), tracks_.end(), [&](const Track& x) { return x.id == id && x.audio == audio; });
        if (t == tracks_.end() || t->voice.empty()) return;
        v = t->voice;
    }
    store_.setSeriesVoice(item_.id, audio, v);
}

void VideoController::ackLocked() {
    stopping_ = stoppingClient_ = 0;
    cv_.notify_all();
}

/** A mostani tétel leállítása: a hely megjegyzése és a parancs; a visszajelzésig a running() igaz. */
void VideoController::stopLocked(Out& o, const char* error) {
    if (token_ == 0) return;
    rememberLocked();
    store_.filmStopped();
    if (client_ != 0 && st_ != St::Error) {
        cmdLocked(o, "\"action\":\"stop\"");
        stopping_ = token_;
        stoppingClient_ = client_;
        stoppingFilm_ = st_ != St::Ended;
    }
    st_ = St::Idle;
    error_ = error;
    errorCodec_.clear();
    token_ = client_ = uid_ = 0;
    advancing_ = wantPlay_ = landing_ = false;
    pos_ = duration_ = 0.0;
    tooLoud_ = false;
    loopA_ = loopB_ = -1.0;
    detailsJson_.clear();
    detailsGuest_.clear();
    chapters_ = 0;
    settings_.clear();
    audioFile_.clear();
    audioMissing_ = false;
    cropJson_.clear();
    viewFull_ = false;
    viewScreen_.clear();
    bumpLocked();
}

void VideoController::failLocked(Out& o, const std::string& code, const std::string& codec) {
    if (settingsAt_ != clock::time_point{}) saveSettingsLocked();
    st_ = St::Error;
    error_ = code;
    errorCodec_ = codec;
    advancing_ = wantPlay_ = false;
    o.failedTok = uid_;
    o.fatal = code == "no_decoder" || code == "no_player" || code == "read";
    bumpLocked();
}

bool VideoController::canOpen(std::string* error) const {
    if (cfg_.refuse) {   // a zár nélkül: a motor állapotát kérdezi
        if (const std::string why = cfg_.refuse(); !why.empty()) {
            if (error) *error = why;
            return false;
        }
    }
    std::lock_guard<std::mutex> lk(m_);
    const Host* h = const_cast<VideoController*>(this)->bestHostLocked();
    if (h && h->ready) return true;
    if (error) *error = h ? "no_player" : "no_host";   // nincs lejátszókönyvtár, illetve nincs nyitva a felület
    return false;
}

bool VideoController::open(const std::string& path, const QueueItem& item, uint64_t token, std::string* error) {
    if (!canOpen(error)) return false;
    if (!validUtf8(path)) { if (error) *error = "file"; return false; }
    if (cfg_.beforePlay) cfg_.beforePlay();
    const std::string device = cfg_.deviceNow ? cfg_.deviceNow() : cfg_.device;   // a zár nélkül: a rendszert is kérdezheti
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        // ahol épp megy (vagy most áll le) egy videó, ott marad; különben a legutóbb jelentkezett gazdánál nyílik
        const Host* h = hostLocked(client_ ? client_ : stoppingClient_);
        if (!h || !h->ready) h = bestHostLocked();
        if (!h || !h->ready) { if (error) *error = "no_host"; return false; }
        const uint64_t to = h->client;
        const bool remember = can(*h, "remember");
        // ugyanannál a gazdánál az új megnyitás leváltja a régit; másiknál a régit le kell állítani
        if (token_ != 0) {
            const uint64_t was = client_;
            stopLocked(o);
            if (was == to) { o.msgs.clear(); ackLocked(); }
        }
        // csak a leállítás után: ha ugyanez a film ment, a helye és a beállításai épp most mentődtek
        bool fromStart = false;
        const double saved = store_.startAt(item.id, fromStart);
        const double start = !fromStart && heldId_ == item.id ? heldPos_ : saved;   // a gazda eltűnt: onnan, ahol épp tartott
        heldId_.clear();
        st_ = St::Opening;
        client_ = to;
        // minden megnyitás új jelet kap: ha ugyanaz a film gyorsan újra indul, a korábbi leállítás visszajelzése nem lehet az övé
        token_ = ++opens_;
        uid_ = token;
        item_ = item;
        error_.clear();
        errorCodec_.clear();
        pos_ = startedAt_ = start;
        mini_ = false;   // ha a kisablak nyitva maradt, az ablak ennél a filmnél is jelzi
        duration_ = item.duration;
        wantPlay_ = true;
        lastEvent_ = posAt_ = savedAt_ = clock::now();
        remember_ = remember;
        settingsAt_ = {};
        if (remember) settings_ = store_.settings(item.id);
        if (can(*h, "audiofile")) audioFile_ = store_.audioFile(item.id);
        const auto track = [&](const char* k) { const auto it = settings_.find(k); return it == settings_.end() ? std::string("0") : it->second; };
        // sorozatnál a másik részen választott nyelv, ha ennél a filmnél nincs saját választás; a sávot az ablak keresi meg, mielőtt a film megszólal
        VideoStore::Voice audio, sub;
        if (remember && !settings_.count("aid") && audioFile_.empty()) audio = store_.seriesVoice(item.id, true);
        if (remember && !settings_.count("sid")) sub = store_.seriesVoice(item.id, false);
        o.msgs.emplace_back(to, "{\"type\":\"video_open\",\"token\":" + std::to_string(token_) + ",\"path\":" + q(path) +
                                    ",\"start\":" + num(start) + ",\"paused\":false,\"device\":" + q(device) +
                                    ",\"aid\":" + track("aid") + ",\"sid\":" + (sub.off ? "-1" : track("sid")) + ",\"screen\":" + q(screen_) +
                                    (!settings_.empty() ? ",\"settings\":" + settingsJson(settings_) : "") +
                                    (can(*h, "substyle") ? ",\"prefs\":" + settingsJson(store_.subtitleStyle()) : "") +
                                    (!audio.empty() ? ",\"likeAudio\":" + voiceJson(audio) : "") + (!sub.empty() && !sub.off ? ",\"likeSub\":" + voiceJson(sub) : "") +
                                    (!audioFile_.empty() ? ",\"audioFile\":" + q(audioFile_) : "") + "}");
        bumpLocked();
    }
    run(o);
    return true;
}

void VideoController::stop() {
    Out o;
    { std::lock_guard<std::mutex> lk(m_); stopLocked(o); }
    run(o);
}

void VideoController::seek(double seconds) {
    if (!std::isfinite(seconds)) return;
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (st_ == St::Idle || st_ == St::Error) return;
        pos_ = std::max(0.0, duration_ > 0 ? std::min(seconds, duration_) : seconds);
        posAt_ = clock::now();
        landing_ = true;
        if (st_ == St::Ended) { st_ = St::Playing; wantPlay_ = true; }   // a végéről visszatekerve újra megy
        cmdLocked(o, "\"action\":\"seek\",\"position\":" + num(pos_));
        bumpLocked();
    }
    run(o);
}

bool VideoController::setLoop(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return false;
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        const Host* h = hostLocked(client_);
        if (!h || !can(*h, "loop") || duration_ <= 0 || (st_ != St::Playing && st_ != St::Paused && st_ != St::Ended)) return false;
        if (a >= 0.0 && b >= 0.0) b = std::min(b, duration_);
        if (a >= duration_ || (a >= 0.0 && b >= 0.0 && b - a < FilePlayer::kMinLoopSeconds)) return false;
        loopA_ = a < 0.0 ? -1.0 : a;
        loopB_ = a < 0.0 || b < 0.0 ? -1.0 : b;
        cmdLocked(o, "\"action\":\"loop\",\"a\":" + (loopA_ < 0.0 ? "-1" : num(loopA_)) + (loopB_ < 0.0 ? "" : ",\"b\":" + num(loopB_)));
        if (st_ == St::Ended && loopB_ >= 0.0) {   // a film a végén áll: az A-tól újra megy, mint a tekerésnél
            st_ = St::Playing;
            wantPlay_ = true;
            pos_ = loopA_;
            posAt_ = clock::now();
            bumpLocked();
        }
    }
    run(o);
    return true;
}

bool VideoController::loopPoints(double& a, double& b) const {
    std::lock_guard<std::mutex> lk(m_);
    if (token_ == 0 || st_ == St::Error || loopA_ < 0.0) return false;
    a = loopA_;
    b = loopB_;
    return true;
}

void VideoController::command(const std::string& action, double value) {
    if (action == "stop") return stop();
    if (action == "seek") return seek(value);
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (st_ == St::Idle || st_ == St::Error) return;
        const bool play = action == "play" || (action == "toggle" && !wantPlay_);
        if (!play && action != "pause" && action != "toggle") return;
        if (play == wantPlay_ && st_ != St::Ended) return;
        wantPlay_ = play;
        if (play) {
            // Szünet után a lánc üres (vagy a maradéka kiszólt): a hang pontosan a megállás helyéről indul újra
            const double at = st_ == St::Ended ? 0.0 : positionLocked();
            if (st_ == St::Ended) { st_ = St::Playing; pos_ = 0.0; posAt_ = clock::now(); }
            cmdLocked(o, "\"action\":\"play\",\"position\":" + num(at));
        } else {
            cmdLocked(o, "\"action\":\"pause\"");
        }
        bumpLocked();
    }
    run(o);
}

uint64_t VideoController::currentToken() const {
    std::lock_guard<std::mutex> lk(m_);
    return uid_;
}
bool VideoController::hasTrack() const {
    std::lock_guard<std::mutex> lk(m_);
    return token_ != 0;
}
double VideoController::position() const {
    std::lock_guard<std::mutex> lk(m_);
    return positionLocked();
}

media::Info VideoController::info() const {
    std::lock_guard<std::mutex> lk(m_);
    media::Info m;
    if (token_ == 0) return m;
    m.available = true;
    m.video = true;
    m.app = "Aqulify";
    m.title = item_.title;
    m.artist = item_.artist;
    m.album = item_.album;
    m.duration = duration_;
    m.position = positionLocked();
    m.positionAt = clock::now();
    m.playing = st_ == St::Playing && advancing_;
    m.canPlay = m.canPause = st_ != St::Error;
    m.canSeek = st_ != St::Error && duration_ > 0;
    return m;
}

bool VideoController::running() const {
    std::lock_guard<std::mutex> lk(m_);
    return stopping_ != 0 || (token_ != 0 && st_ != St::Error);
}

bool VideoController::waitStopped(int ms) {
    std::unique_lock<std::mutex> lk(m_);
    const auto done = [&] { return stopping_ == 0; };
    if (hostThread_.load() == std::this_thread::get_id()) return done();   // itt a visszajelzés nem érkezhet meg
    if (cv_.wait_for(lk, std::chrono::milliseconds(ms), done)) {
        lk.unlock();
        syncNight();   // a hívó most zenét indíthat: annak már a felhasználó lánca szóljon
        return true;
    }
    error_ = "stop_timeout";
    bumpLocked();
    return false;
}

void VideoController::stopForOther() {
    if (hasTrack()) {
        const std::string why = cfg_.refuse ? cfg_.refuse() : std::string();   // mérőjel: az ok akkor is látszik, ha ez előzi meg a queueTick()-et
        Out o;
        { std::lock_guard<std::mutex> lk(m_); stopLocked(o, why.c_str()); }
        run(o);
    }
    if (running()) waitStopped(2500);
}

void VideoController::peakLocked() {
    if (!cfg_.inputPeak || tooLoud_) return;
    const double p = cfg_.inputPeak();   // akkor is elkérjük, ha még nem számít: a régi hang csúcsa ne maradjon benne
    if (st_ != St::Playing || !advancing_ || clock::now() < peakFrom_ || p <= 1.0) return;
    tooLoud_ = true;
    bumpLocked();
}

void VideoController::queueTick() {
    syncNight();   // az eltűnt gazda (hostGone, a híd zárja alatt) és a közben átállított Limiter
    Out o;
    if (cfg_.refuse && hasTrack()) {   // közben tiltottá vált (a motor állapotát a zár nélkül kérdezzük)
        if (const std::string why = cfg_.refuse(); !why.empty()) {
            {
                std::lock_guard<std::mutex> lk(m_);
                if (st_ != St::Error) stopLocked(o, why.c_str());
            }
            return run(o);
        }
    }
    {
        std::lock_guard<std::mutex> lk(m_);
        const auto now = clock::now();
        const auto since = [&](clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(now - t).count(); };
        if (token_ == 0) return;
        if (settingsAt_ != clock::time_point{} && since(settingsAt_) >= kSettingsMs) saveSettingsLocked();
        peakLocked();
        if (client_ == 0) {
            if (since(lostAt_) >= kHostGraceMs) {
                if (st_ == St::Playing || st_ == St::Paused) { heldId_ = item_.id; heldPos_ = pos_; }
                stopLocked(o, "host_lost");
            }
        } else if (st_ == St::Opening) {
            if (since(lastEvent_) >= kOpenTimeoutMs) {
                cmdLocked(o, "\"action\":\"stop\"");
                failLocked(o, "failed", "");
            }
        } else if (st_ == St::Playing && advancing_) {
            if (since(lastEvent_) >= kSilentMs) {   // él a kapcsolat, de nem jelent: ne számoljuk tovább a helyet
                if (!landing_) pos_ = std::max(0.0, positionLocked() - static_cast<double>(since(lastEvent_)) / 1000.0);
                advancing_ = landing_ = false;
                bumpLocked();
            } else if (since(savedAt_) >= kSaveEveryMs) {
                rememberLocked();
            }
        }
    }
    run(o);
}

void VideoController::hostGone(uint64_t client) {
    std::lock_guard<std::mutex> lk(m_);
    const size_t before = hosts_.size();
    std::erase_if(hosts_, [&](const Host& h) { return h.client == client; });
    if (hosts_.size() == before) return;
    if (stopping_ != 0 && stoppingClient_ == client) ackLocked();
    if (client_ == client) {
        pos_ = positionLocked();
        advancing_ = false;
        client_ = 0;
        lostAt_ = clock::now();
        if (st_ != St::Error) rememberLocked();
    }
    bumpLocked();
}

void VideoController::hostMessage(uint64_t client, const std::string& type, const json::Value& msg) {
    if (type == "video_paths") {
        {   // csak a bejelentkezett gazda kérheti (a híd már kiszűrte a távoli és a kulcs nélküli kapcsolatot)
            std::lock_guard<std::mutex> lk(m_);
            if (!hostLocked(client)) return;
        }
        std::vector<std::string> ids;
        if (const json::Value* a = msg.get("ids"); a && a->type == json::Value::Type::Array)
            for (const auto& v : a->arr) if (ids.size() < VideoStore::kMaxPaths) ids.push_back(v.stringOr(""));
        {
            std::lock_guard<std::mutex> lk(listM_);
            if (pathsFor_.size() >= 32) return;   // elárasztás ellen: a korábbiak még készülnek
            pathsFor_.emplace_back(client, std::move(ids));
            listThreadLocked();
        }
        listCv_.notify_all();
        return;
    }
    hostThread_.store(std::this_thread::get_id());
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (type == "video_host") hostInfoLocked(client, msg, o);
        else if (type == "video_event") eventLocked(client, msg, o);
    }
    run(o);
}

void VideoController::hostInfoLocked(uint64_t client, const json::Value& msg, Out& o) {
    Host h;
    h.client = client;
    h.ready = boolean(msg.get("ready"));
    h.mpv = text(msg.get("mpv"), 32);
    if (const json::Value* a = msg.get("decoders"); a && a->type == json::Value::Type::Array)
        for (const auto& d : a->arr)
            if (std::string s = text(&d, 32); !s.empty() && h.decoders.size() < kMaxDecoders) h.decoders.push_back(std::move(s));
    if (const json::Value* a = msg.get("features"); a && a->type == json::Value::Type::Array)
        for (const auto& f : a->arr)
            if (std::string s = text(&f, 32); !s.empty() && h.features.size() < kMaxFeatures) h.features.push_back(std::move(s));
    if (const json::Value* a = msg.get("screens"); a && a->type == json::Value::Type::Array) {
        std::string s = "[";
        for (const auto& x : a->arr) {
            const std::string id = text(x.get("id"), 128);
            if (id.empty() || h.screenIds.size() >= kMaxScreens) continue;
            s += (h.screenIds.empty() ? "{\"id\":" : ",{\"id\":") + q(id) + ",\"name\":" + q(text(x.get("name"))) +
                 ",\"width\":" + std::to_string(static_cast<int>(std::clamp(number(x.get("width")), 0.0, 100000.0))) +
                 ",\"height\":" + std::to_string(static_cast<int>(std::clamp(number(x.get("height")), 0.0, 100000.0))) +
                 ",\"primary\":" + (boolean(x.get("primary")) ? "true" : "false") +
                 ",\"hdr\":" + (boolean(x.get("hdr")) ? "true" : "false") + "}";
            h.screenIds.push_back(id);
        }
        h.screensJson = s + "]";
    }
    std::erase_if(hosts_, [&](const Host& x) { return x.client == client; });
    if (hosts_.size() >= kMaxHosts) hosts_.erase(hosts_.begin());
    hosts_.push_back(std::move(h));
    if (!screen_.empty() && std::find(hosts_.back().screenIds.begin(), hosts_.back().screenIds.end(), screen_) == hosts_.back().screenIds.end())
        screen_.clear();   // a választott kijelző már nincs meg: ablakban
    // Újracsatlakozott gazda, amely még játszik valamit: a mostani tételt visszakapja, a régit leállítja
    if (const uint64_t t = tokenOf(msg); t != 0) {
        if (t == token_ && (client_ == 0 || client_ == client)) {
            client_ = client;
            lastEvent_ = clock::now();
        } else {
            o.msgs.emplace_back(client, "{\"type\":\"video_cmd\",\"token\":" + std::to_string(t) + ",\"action\":\"stop\"}");
        }
    }
    bumpLocked();
}

void VideoController::eventLocked(uint64_t client, const json::Value& msg, Out& o) {
    const uint64_t t = tokenOf(msg);
    const std::string ev = text(msg.get("event"), 32);
    if (t == 0 || !hostLocked(client)) return;
    if (stopping_ == t && stoppingClient_ == client) {
        if (ev == "stopped" || ev == "ended" || ev == "error") {
            ackLocked();
            if (error_ == "stop_timeout") error_.clear();
            o.silenced = ev == "stopped";
            bumpLocked();
        }
        return;
    }
    if (t != token_ || client != client_ || st_ == St::Error) return;
    lastEvent_ = clock::now();
    if (ev == "loaded") {
        std::string hidden;   // a címek nélküli változat: ugyanaz, üres címekkel
        duration_ = std::max(0.0, number(msg.get("duration")));
        std::string s = ",\"width\":" + std::to_string(static_cast<int>(std::clamp(number(msg.get("width")), 0.0, 100000.0))) +
                        ",\"height\":" + std::to_string(static_cast<int>(std::clamp(number(msg.get("height")), 0.0, 100000.0))) +
                        ",\"fps\":" + num(number(msg.get("fps"))) + ",\"vcodec\":" + q(text(msg.get("vcodec"), 32)) +
                        ",\"acodec\":" + q(text(msg.get("acodec"), 32)) + ",\"hdr\":" + (boolean(msg.get("hdr")) ? "true" : "false") +
                        ",\"hwdec\":" + q(text(msg.get("hwdec"), 32)) + (msg.get("gpu") ? ",\"gpu\":" + q(text(msg.get("gpu"), 80)) : "") +
                        ",\"aid\":" + std::to_string(static_cast<int>(std::clamp(number(msg.get("aid")), 0.0, 9999.0))) +
                        ",\"sid\":" + std::to_string(static_cast<int>(std::clamp(number(msg.get("sid")), 0.0, 9999.0))) + ",\"tracks\":[";
        hidden = s;
        const auto both = [&](const std::string& t) { s += t; hidden += t; };
        size_t n = 0;
        textSubs_.clear();
        tracks_.clear();
        if (const json::Value* a = msg.get("tracks"); a && a->type == json::Value::Type::Array)
            for (const auto& x : a->arr) {
                const std::string kind = text(x.get("kind"), 16);
                if ((kind != "audio" && kind != "sub" && kind != "video") || n >= kMaxTracks) continue;
                both((n++ ? ",{" : "{") + std::string("\"id\":") + std::to_string(static_cast<int>(std::clamp(number(x.get("id")), 0.0, 9999.0))) +
                     ",\"kind\":" + q(kind) + ",\"lang\":" + q(text(x.get("lang"), 16)) + ",\"title\":\"");
                s += media::jsonEscape(text(x.get("title")));
                both("\",\"codec\":" + q(text(x.get("codec"), 32)) +
                     ",\"channels\":" + std::to_string(static_cast<int>(std::clamp(number(x.get("channels")), 0.0, 64.0))) +
                     (x.get("playable") && !boolean(x.get("playable")) ? ",\"playable\":false}" : "}"));
                if (kind != "video") tracks_.push_back({ static_cast<int>(std::clamp(number(x.get("id")), 0.0, 9999.0)), kind == "audio", voiceOf(&x) });
                if (kind == "sub" && !pictureSub(text(x.get("codec"), 32))) textSubs_.push_back(static_cast<int>(std::clamp(number(x.get("id")), 0.0, 9999.0)));
            }
        both("],\"chapters\":[");
        chapters_ = 0;
        if (const json::Value* a = msg.get("chapters"); a && a->type == json::Value::Type::Array)
            for (const auto& x : a->arr) {
                if (chapters_ >= kMaxChapters) break;
                both((chapters_++ ? ",{" : "{") + std::string("\"t\":") + num(number(x.get("t"))) + ",\"title\":\"");
                s += media::jsonEscape(text(x.get("title")));
                both("\"}");
            }
        detailsJson_ = s + "]";
        detailsGuest_ = hidden + "]";
        if (st_ == St::Opening) {
            store_.started(item_.id);
            keepVoiceLocked("aid");
            keepVoiceLocked("sid");
            store_.filmStopped();   // a legutóbb megnyitottak sorrendje is változott
            st_ = wantPlay_ ? St::Playing : St::Paused;
            restartPeakLocked();
        }
        bumpLocked();
    } else if (ev == "position") {
        const bool playing = boolean(msg.get("playing"));
        landing_ = boolean(msg.get("seeking"));
        pos_ = std::max(0.0, number(msg.get("position")));
        posAt_ = lastEvent_;
        const bool was = advancing_;
        const St before = st_;
        advancing_ = playing;
        if (playing && st_ == St::Paused && wantPlay_) st_ = St::Playing;
        else if (!playing && st_ == St::Playing && !wantPlay_) {
            st_ = St::Paused;
            o.silenced = true;   // a kép áll: a láncban maradt hang se szóljon ki
            rememberLocked();
        }
        if (playing != was || st_ != before) bumpLocked();   // a szünet akkor is látsszon, ha a hely már előtte sem haladt
    } else if (ev == "crop") {   // a csíkok keresésének eredménye; w = 0: nincs mit levágni
        std::string s;
        for (const char* k : { "x", "y", "w", "h" }) s += (s.empty() ? "{\"" : ",\"") + std::string(k) + "\":" + std::to_string(static_cast<int>(std::clamp(number(msg.get(k)), 0.0, 100000.0)));
        cropJson_ = s + "}";
        bumpLocked();
    } else if (ev == "mini") {
        const bool on = boolean(msg.get("on")), top = boolean(msg.get("top"));
        if (on) screen_.clear();   // a kép eljött a választott kijelzőről: a sor következő filmje se oda nyíljon
        if (on == mini_ && top == miniTop_) return;
        mini_ = on;
        miniTop_ = top;
        bumpLocked();
    } else if (ev == "view") {
        const bool full = boolean(msg.get("fullscreen"));
        const std::string on = text(msg.get("screen"), 128);
        if (full == viewFull_ && on == viewScreen_) return;
        viewFull_ = full;
        viewScreen_ = on;
        bumpLocked();
    } else if (ev == "audiotrack") {   // külön hangfájl: a felhasználó választotta vagy elvette ("path"), illetve megnyitáskor nem volt meg ("missing")
        if (const json::Value* p = msg.get("path")) {
            const std::string file = p->stringOr("");
            if (!file.empty() && !isFilePath(file)) return;
            audioFile_ = file;
            store_.setAudioFile(item_.id, file);
        }
        audioMissing_ = !audioFile_.empty() && boolean(msg.get("missing"));
        restartPeakLocked();   // más hang: újra kell nézni
        bumpLocked();
    } else if (ev == "ended") {
        st_ = St::Ended;
        pos_ = duration_;
        advancing_ = wantPlay_ = false;
        rememberLocked();
        o.endedTok = uid_;
        bumpLocked();
    } else if (ev == "stopped") {   // a felület maga zárta be (pl. a kép bezárása)
        stopLocked(o);
        o.msgs.clear();
        ackLocked();
        o.silenced = true;
    } else if (ev == "error") {
        static const char* const kCodes[] = { "not_found", "not_media", "no_decoder", "no_player", "network", "read", "failed" };
        const std::string code = text(msg.get("code"), 32);
        const bool known = std::any_of(std::begin(kCodes), std::end(kCodes), [&](const char* k) { return code == k; });
        if (code == "read") {   // a film közben eltűnt a meghajtó vagy a hálózat: a hely megmarad, és a sor nem lép tovább
            if (msg.get("position")) pos_ = std::max(0.0, number(msg.get("position")));
            advancing_ = false;
            rememberLocked();
            heldId_ = item_.id;
            heldPos_ = pos_;
        }
        failLocked(o, known ? code : "failed", text(msg.get("codec"), 32));
    }
}

void VideoController::set(const json::Value& msg, bool remote) {
    const std::string key = text(msg.get("key"), 32);
    const json::Value* v = msg.get("value");
    if (!v) return;
    if (key == "resume") {   // a „Folytatás” megjegyzése: a gép beállítása, csak helyben
        if (remote || v->type != json::Value::Type::Bool) return;
        store_.setResume(v->b);
        bumpLocked();
        return;
    }
    if (key == "night") {   // az egész programra szól, film nélkül is állítható
        if (!cfg_.night || v->type != json::Value::Type::Bool || store_.night() == v->b) return;
        store_.setNight(v->b);
        bumpLocked();
        syncNight();
        return;
    }
    if (bool style = false; styleJson(key, *v, &style), style) {   // a feliratok kinézete is ilyen; a megnyitott film azonnal átveszi
        const std::string val = styleJson(key, *v);
        Out o;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (val.empty() || !store_.setSubtitleStyle(key, val)) return;
            if (const Host* h = hostLocked(client_); h && can(*h, "substyle")) cmdLocked(o, "\"action\":\"set\",\"key\":\"" + key + "\",\"value\":" + val);
            bumpLocked();
        }
        run(o);
        return;
    }
    Out o;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (key == "screen") {
            const Host* h = client_ ? hostLocked(client_) : bestHostLocked();
            const std::string id = text(v, 128);
            if (v->type != json::Value::Type::String || (!id.empty() && (!h || std::find(h->screenIds.begin(), h->screenIds.end(), id) == h->screenIds.end()))) return;
            screen_ = id;
            cmdLocked(o, "\"action\":\"set\",\"key\":\"screen\",\"value\":" + q(id));
            bumpLocked();
        } else {
            if (st_ == St::Idle || st_ == St::Error || st_ == St::Opening) return;
            std::string val;
            bool keep = true;
            if (key == "fullscreen") {   // csak kérés: az állapotba a gazda "view" jelzése kerül
                if (v->type != json::Value::Type::Bool) return;
                val = v->b ? "true" : "false";
                keep = false;
            } else if (key == "mini") {   // ez is csak kérés: a tényleges állást az ablak "mini" eseménye mondja meg
                const Host* h = client_ ? hostLocked(client_) : nullptr;
                if (v->type != json::Value::Type::Bool || !(h && can(*h, "mini"))) return;
                val = v->b ? "true" : "false";
                keep = false;
            } else if (key == "snapshot") {
                cmdLocked(o, "\"action\":\"snapshot\"");
                keep = false;
            } else if (key == "step") {
                if (v->type != json::Value::Type::Number || (v->num != 1 && v->num != -1) || wantPlay_) return;   // csak szünetben
                cmdLocked(o, "\"action\":\"step\",\"value\":" + std::to_string(static_cast<int>(v->num)));
                keep = false;
            } else if (key == "chapter") {
                if (v->type != json::Value::Type::Number || !std::isfinite(v->num) || v->num < 0 || v->num >= static_cast<double>(chapters_) || v->num != std::floor(v->num)) return;
                val = std::to_string(static_cast<int>(v->num));
                keep = false;   // ugrás, nem beállítás
            } else {
                val = settingJson(key, *v);
                const Host* h = client_ ? hostLocked(client_) : nullptr;
                if (val.empty() || (*needs(key) && !(h && can(*h, needs(key))))) return;   // az ablak nem ismeri: az állapot se állítsa
                if (key == "crop") cropJson_.clear();
                if (key == "sid2" && v->num > 0 && std::find(textSubs_.begin(), textSubs_.end(), static_cast<int>(v->num)) == textSubs_.end()) return;   // képes felirat nem lehet a második
            }
            if (!val.empty()) cmdLocked(o, "\"action\":\"set\",\"key\":\"" + key + "\",\"value\":" + val);
            if (keep) {
                settings_[key] = val;
                settingsAt_ = clock::now();
                keepVoiceLocked(key);
                if (key == "aid" && !audioFile_.empty()) {   // a film egyik sávja a külön hangfájl helyett
                    audioFile_.clear();
                    audioMissing_ = false;
                    store_.setAudioFile(item_.id, "");
                }
                if (key == "aid" || key == "centerDb" || key == "lfeDb" || key == "channels") restartPeakLocked();   // más hang: újra kell nézni
                bumpLocked();
            }
        }
    }
    run(o);
}

std::string VideoController::stateJson(bool remote, bool guest) const {
    std::lock_guard<std::mutex> lk(m_);
    const Host* h = client_ ? const_cast<VideoController*>(this)->hostLocked(client_) : const_cast<VideoController*>(this)->bestHostLocked();
    std::string s = std::string("{\"type\":\"video_state\",\"host\":") + (h ? "true" : "false") + ",\"ready\":" + (h && h->ready ? "true" : "false") +
                    ",\"token\":" + std::to_string(token_) + ",\"status\":\"" + stName(st_) + "\"";
    if (!error_.empty()) s += ",\"error\":" + q(error_);
    if (!errorCodec_.empty()) s += ",\"codec\":" + q(errorCodec_);
    if (token_ != 0) {
        s += ",\"id\":" + q(item_.id) + ",\"title\":" + q(guest ? hiddenFilm(item_).title : item_.title) + ",\"duration\":" + num(duration_) + ",\"position\":" +
             num(positionLocked()) + ",\"playing\":" + (st_ == St::Playing && advancing_ ? "true" : "false") + ",\"resumedAt\":" + num(startedAt_);
        if (tooLoud_) s += ",\"tooLoud\":true";
        if (const auto it = settings_.find("crop"); !cropJson_.empty() && it != settings_.end() && it->second == "\"auto\"") s += ",\"crop\":" + cropJson_;
        s += guest ? detailsGuest_ : detailsJson_;
        s += ",\"settings\":" + settingsJson(settings_);
        if (!remote && !audioFile_.empty()) s += ",\"audioFile\":{\"name\":" + q(fileName(audioFile_)) + (audioMissing_ ? ",\"missing\":true}" : ",\"missing\":false}");
        if (h && can(*h, "mini")) s += std::string(",\"mini\":") + (mini_ ? "true" : "false") + (mini_ && !miniTop_ ? ",\"miniTop\":false" : "");
    }
    s += std::string(",\"fullscreen\":") + (viewFull_ ? "true" : "false") + ",\"screen\":" + q(viewScreen_) + ",\"screens\":" + (h ? h->screensJson : "[]") + ",\"decoders\":[";
    if (h) for (size_t i = 0; i < h->decoders.size(); ++i) s += (i ? "," : "") + q(h->decoders[i]);
    s += "]";
    // egyetlen lista: amit az ablak tud, a végén azzal, amit a motor tesz hozzá (régi ablaknál csak ez)
    std::vector<std::string> features = h ? h->features : std::vector<std::string>{};
    if (cfg_.night) features.push_back("night");
    if (!features.empty()) {
        s += ",\"features\":[";
        for (size_t i = 0; i < features.size(); ++i) s += (i ? "," : "") + q(features[i]);
        s += "]";
    }
    VideoStore::Settings prefs = h && can(*h, "substyle") ? store_.subtitleStyle() : VideoStore::Settings{};
    if (cfg_.night) prefs["night"] = store_.night() ? "true" : "false";
    if (!prefs.empty()) s += ",\"prefs\":" + settingsJson(prefs);
    if (cfg_.night && nightLimiter_) s += ",\"nightLimiter\":true";
    s += std::string(",\"resume\":") + (store_.resume() ? "true" : "false");
    return s + "}";
}

} // namespace ee_analyzer::player
