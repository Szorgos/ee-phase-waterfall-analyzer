/**
 * @file video_film.cpp
 * @brief Egy film vezérlése a libmpv-vel (lásd video_film.hpp).
 */
#include "video_film.hpp"
#include "media_session.hpp"
#include "video_types.hpp"

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace aq_video {

namespace json = ee_analyzer::json;
namespace fs = std::filesystem;

double Film::dbl(const std::string& s) { return s.empty() ? 0.0 : std::strtod(s.c_str(), nullptr); }
std::string Film::num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.3f", std::isfinite(v) ? v : 0.0);
    return b;
}
std::string Film::quote(const std::string& s) { return "\"" + ee_analyzer::media::jsonEscape(s) + "\""; }

Film::Film(Host host, Options options, fs::path crashMark) : h_(std::move(host)), options_(std::move(options)), mark_(std::move(crashMark)) {
    std::error_code ec;
    safe_ = fs::exists(mark_, ec);
}
Film::~Film() { shutdown(); }

std::string Film::prop(const char* name) const {
    if (!mpv_) return {};
    char* s = api_.get_property_string(mpv_, name);
    std::string r = s ? s : "";
    if (s) api_.free(s);
    return r;
}
void Film::cmd(std::initializer_list<std::string> args) {
    if (!mpv_) return;
    std::vector<const char*> a;
    for (const auto& s : args) a.push_back(s.c_str());
    a.push_back(nullptr);
    api_.command_async(mpv_, 0, a.data());
}
void Film::event(uint64_t t, const std::string& body) { h_.emit("{\"token\":" + std::to_string(t) + "," + body + "}"); }

bool Film::ensure() {
    if (mpv_) return true;
    if (!haveApi_) return false;
    std::setlocale(LC_NUMERIC, "C");   // a libmpv megköveteli
    mpv_ = api_.create();
    if (!mpv_) return false;
    const auto opt = [&](const char* k, const char* v) { api_.set_option_string(mpv_, k, v); };
    opt("config", "no");
    opt("load-scripts", "no");
    // a beépített kezelőfelület sem kell: a vezérlés a lapé
    for (const char* k : { "load-console", "load-commands", "load-select", "load-positioning", "load-stats-overlay", "load-auto-profiles" }) opt(k, "no");
    opt("ytdl", "no");
    opt("terminal", "no");
    opt("input-default-bindings", "no");
    opt("osc", "no");
    opt("osd-level", "0");
    opt("access-references", "no");         // a film nem nyithat meg más fájlokat
    opt("vo", "libmpv");
    opt("video-timing-offset", "0");        // a képkocka a kitűzött időben jön, nem 50 ms-mal előbb
    opt("hwdec", safe_ ? "no" : "auto-safe");
    opt("framedrop", "decoder+vo");         // ha a gép nem bírja, a kép ritkul, de a hangtól nem marad le
    opt("audio-client-name", "Aqulify Video");
    opt("audio-channels", "stereo");        // a DSP-lánc kétcsatornás
    opt("audio-format", "float");           // egész mintás 5.1-nél a lekeverés különben már a lánc előtt levágna 1,0-nál
    if (piped()) opt("keep-open-pause", "no");   // a végén a libmpv ne állítsa meg magától: a paused_ a felhasználóé
    opt("keep-open", "yes");                // a végén az utolsó kocka marad; a sor léptetése a motoré
    opt("sub-auto", "fuzzy");               // felirat a film mellől
    opt("demuxer-mkv-subtitle-preroll", "yes");   // tekerés után az épp látszó felirat is kell
    opt("demuxer-mkv-subtitle-preroll-secs", "8");
    opt("load-unsafe-playlists", "no");
    opt("screenshot-high-bit-depth", "no");   // 4K-s, 10 bites filmnél a 16 bites PNG másodpercekig készülne
    opt("screenshot-png-compression", "3");
    opt("network-timeout", "20");
    // a szöveges felirat, ha a libmpv rajzolja (másik kijelzőn): ugyanolyan sötét dobozban, mint a lapon
    opt("sub-border-style", "background-box");
    opt("sub-back-color", "#DB0C0B0A");
    opt("force-window", "no");
    for (const auto& [k, v] : options_) opt(k.c_str(), v.c_str());
    if (api_.initialize(mpv_) < 0) {
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        return false;
    }
    api_.hook_add(mpv_, 0, "on_preloaded", 0);
    api_.observe_property(mpv_, 1, "pause", aq_mpv::kFlag);
    api_.observe_property(mpv_, 2, "eof-reached", aq_mpv::kFlag);
    api_.observe_property(mpv_, 3, "sub-text", aq_mpv::kString);
    api_.observe_property(mpv_, 4, "hwdec-current", aq_mpv::kString);
    api_.observe_property(mpv_, 5, "current-tracks/sub/id", aq_mpv::kString);
    api_.observe_property(mpv_, 6, "current-tracks/audio/id", aq_mpv::kString);
    api_.observe_property(mpv_, 7, "audio-params/channels", aq_mpv::kString);
    api_.observe_property(mpv_, 8, "secondary-sub-text", aq_mpv::kString);
    const std::string font = prop("sub-font");
    plainFont_ = fontName(font);
    if (plainFont_ != font) set("sub-font", plainFont_);
    plainEdge_ = prop("sub-border-size");
    api_.set_wakeup_callback(mpv_, [](void* p) { static_cast<Film*>(p)->h_.wake(); }, this);
    return true;
}

/**
 * Mire vár a kép: "audio" (a hosszú lánc még nem szól; a hang helye a kép mögött van), "cache" (hálózat vagy lassú lemez),
 * "" ha halad vagy fél másodpercnél rövidebb ideje áll.
 */
std::string Film::waiting(double pos, const std::string& audioPts) {
    const auto now = clock::now();
    if (still() || ended_ || std::abs(pos - stillPos_) > 0.02) { stillPos_ = pos; stillSince_ = now; stillAudio_ = false; return {}; }
    if (!audioPts.empty() && dbl(audioPts) < pos - 0.1) stillAudio_ = true;   // a szakasz végéig ez az ok, a hang beértekor is
    if (now - stillSince_ < std::chrono::milliseconds(500)) return {};
    return stillAudio_ ? "audio" : "cache";
}

/** A hely és a mérések jelentése. A lekérdezés nem vár: a válaszok a drain()-be érkeznek, az utolsónál megy ki az esemény. */
void Film::position() {
    if (token_ == 0 || !loaded_) return;
    if (asked_ > 0) { askAgain_ = true; return; }   // egy kérés már úton van: utána a legfrissebb állapot is kimegy
    askAgain_ = false;
    askedFor_ = token_;
    for (size_t i = 0; i < kAsk.size(); ++i)
        if (api_.get_property_async(mpv_, kAskReply + i, kAsk[i], aq_mpv::kString) >= 0) ++asked_;
}
void Film::answer(const aq_mpv::Event& e) {
    const size_t i = static_cast<size_t>(e.userdata - kAskReply);
    const auto* p = static_cast<aq_mpv::EventProperty*>(e.data);
    answers_[i] = e.error >= 0 && p && p->format == aq_mpv::kString && p->data ? *static_cast<char**>(p->data) : "";
    if (--asked_ > 0) return;
    if (askAgain_ || token_ != askedFor_) { position(); return; }   // közben változott valami (szünet, másik film)
    if (token_ == 0 || !loaded_) return;
    double pos = dbl(answers_[0]);
    // Amíg a tekerés úton van, a libmpv még a régi helyet mondhatja: a csúszka visszaugrana, ezért a kért hely megy ki
    const bool seeking = seekTo_ >= 0 && (jumping_ || (seekAt_ != clock::time_point{} && clock::now() - seekAt_ < std::chrono::seconds(5)));
    if (seeking) pos = seekTo_;
    else if (seekTo_ < 0 || std::abs(pos - seekTo_) < 30) { lastPos_ = pos; seekTo_ = -1; }   // a kért helytől messze: a tekerés nem sikerült
    event(token_, "\"event\":\"position\",\"position\":" + num(pos) + ",\"wait\":\"" + waiting(pos, answers_[1]) + "\",\"playing\":" +
                      (!still() && !ended_ ? "true" : "false") + (seeking ? ",\"seeking\":true" : "") + ",\"avsyncMs\":" + num(1000 * dbl(answers_[2])) +
                      ",\"dropped\":" + std::to_string(static_cast<int>(dbl(answers_[3]))) +
                      ",\"frame\":" + std::to_string(static_cast<long long>(dbl(answers_[4]))));
}

/**
 * A „vége” jöhet attól is, hogy a meghajtó vagy a hálózat film közben eltűnt: a libmpv az olvasási hibát is a fájl végének
 * veszi. Ha a film vége még messze van, megnézzük, olvasható-e a fájl vége; ha igen (csonka fájl), az tényleg a vége.
 */
bool Film::lostSource() {
    const double d = dbl(prop("duration"));
    if (d <= 0 || lastPos_ > d - std::max(10.0, d * 0.02)) return false;
    if (isUrl(path_)) return true;
    std::ifstream f(u8Path(path_), std::ios::binary);
    char c;
    return !f || !f.seekg(-1, std::ios::end) || !f.get(c);
}

bool Film::decodable(const std::string& codec) {
    if (decoders_.empty()) decoders_ = prop("decoder-list");
    return codec.empty() || decoders_.empty() || decoders_.find("\"codec\":\"" + codec + "\"") != std::string::npos;
}

std::string Film::decodersJson() {
    if (decoders_.empty()) decoders_ = prop("decoder-list");
    std::string s = "[";
    for (const char* c : { "h264", "hevc", "av1", "vp9", "vp8", "mpeg2video", "mpeg4", "vvc", "aac", "ac3", "eac3", "dts", "truehd", "opus", "flac" })
        if (decoders_.find(std::string("\"codec\":\"") + c + "\"") != std::string::npos) s += (s.size() > 1 ? ",\"" : "\"") + std::string(c) + "\"";
    return s + "]";
}

/**
 * A fájl megnyílt, de a libmpv még nem választott sávot, és ránk vár ("on_preloaded" horog): mielőtt bármi megszólalna,
 * megnézzük, van-e dekóder a képhez. Ha egy hangsávhoz nincs, az nem lehet a választott, amíg van másik lejátszható; ha egyik
 * sem az, a film hang nélkül megy, és a lap ezt kimondja.
 */
void Film::onOpened() {
    if (token_ == 0) return;
    std::string missing;
    bool picture = false, allAudio = true, soundDefault = false;
    std::string codecOfPicture;
    int sound = 0, extra = 0, width = 0, height = 0;
    double load = 0;   // a legnagyobb képsáv képpontja másodpercenként
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/", type = prop((t + "type").c_str()), codec = prop((t + "codec").c_str());
        const bool ok = decodable(codec);
        if (type == "video" && prop((t + "albumart").c_str()) != "yes") {
            if (ok && !picture) {
                codecOfPicture = codec;
                width = static_cast<int>(dbl(prop((t + "demux-w").c_str())));
                height = static_cast<int>(dbl(prop((t + "demux-h").c_str())));
            }
            if (ok) {
                picture = true;
                load = std::max(load, dbl(prop((t + "demux-w").c_str())) * dbl(prop((t + "demux-h").c_str())) * dbl(prop((t + "demux-fps").c_str())));
            } else if (missing.empty()) missing = codec;
        } else if (type == "audio") {
            if (!ok) { allAudio = false; continue; }
            if (prop((t + "external").c_str()) == "yes") { extra = static_cast<int>(dbl(prop((t + "id").c_str()))); continue; }
            const bool def = prop((t + "default").c_str()) == "yes";
            if (sound == 0 || (def && !soundDefault)) { sound = static_cast<int>(dbl(prop((t + "id").c_str()))); soundDefault = def; }
        }
    }
    if (!picture && !missing.empty()) { noPicture(missing); return; }
    if (picture && h_.pickOutput && !h_.pickOutput(codecOfPicture, width, height)) { outputLost(); return; }
    // itt dől el, a dekóder indulása előtt: film közben a váltás elnémítaná a hangot
    if (const bool cpu = h_.tooMuchForGpu && h_.tooMuchForGpu(load); cpu != cpuOnly_) {
        cpuOnly_ = cpu;
        set("hwdec", cpu || safe_ ? "no" : "auto-safe");
    }
    // megjegyzett hangsáv, ami már nincs meg (kicserélt fájl): a film különben némán menne
    // egyszer számít: egy újranyitásnál már a felhasználó azóta választott sávja az érvényes
    if (const int a = std::exchange(wantAid_, 0); a > 0 && !hasTrack("audio", std::to_string(a))) set("aid", "auto");
    if (const int a = likeTrack("audio", std::exchange(likeAudio_, {})); a && !extra && !userAid_) { userAid_ = a; set("aid", std::to_string(a)); }
    if (extra) set("aid", std::to_string(extra));   // a külön hangfájl
    else if (!allAudio && sound && prop("aid") == "auto") set("aid", std::to_string(sound));   // különben a libmpv választ
    // Amit vissza kell kérni, ha a kimenet már most sem nyílik meg: a libmpv ilyenkor a sávot be sem jelenti
    if (userAid_ < 0 || (!extra && !sound)) soundId_.clear();
    else if (extra) soundId_ = std::to_string(extra);
    else if (userAid_ > 0 && hasTrack("audio", std::to_string(userAid_))) soundId_ = std::to_string(userAid_);
    else soundId_ = allAudio ? "auto" : std::to_string(sound);
}

/** Van-e a filmben ilyen sáv, és lejátszható-e. A külön hangfájl nem a filmé. */
bool Film::hasTrack(const char* type, const std::string& id) {
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        if (prop((t + "type").c_str()) == type && prop((t + "id").c_str()) == id && (*type == 's' || prop((t + "external").c_str()) != "yes"))
            return *type == 's' || decodable(prop((t + "codec").c_str()));   // a feliratok dekóderei nincsenek a listában
    }
    return false;
}

/** A film ilyen nyelvű sávja (több közül az azonos nevű, különben az első); nyelv híján az azonos nevű. 0: nincs. */
int Film::likeTrack(const char* type, const Like& like) {
    if (like.lang.empty() && like.title.empty()) return 0;
    const auto same = [](std::string a, std::string b) {   // hu, hun, hu-HU
        for (auto* s : { &a, &b }) {
            *s = s->substr(0, s->find_first_of("-_"));
            for (char& ch : *s) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32);
        }
        return !a.empty() && (a == b || (a.size() != b.size() && std::min(a.size(), b.size()) == 2 && a.compare(0, 2, b, 0, 2) == 0));
    };
    int byLang = 0, byTitle = 0;
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/", id = prop((t + "id").c_str());
        if (prop((t + "type").c_str()) != type || !hasTrack(type, id)) continue;
        const bool lang = same(prop((t + "lang").c_str()), like.lang), title = !like.title.empty() && prop((t + "title").c_str()) == like.title;
        const int k = static_cast<int>(dbl(id));
        if (lang && title) return k;
        if (lang && !byLang) byLang = k;
        if (title && !byTitle) byTitle = k;
    }
    return byLang ? byLang : byTitle;
}

/** Nincs mit mutatni: a film megáll, mielőtt a hangja elindulna. */
void Film::noPicture(const std::string& missing) {
    const uint64_t t = token_;
    token_ = 0;
    cmd({ "stop" });
    idle();
    h_.finished();
    event(t, missing.empty() ? "\"event\":\"error\",\"code\":\"not_media\""
                             : "\"event\":\"error\",\"code\":\"no_decoder\",\"codec\":" + quote(missing));
}

/** A loadfile válaszából a betöltött film azonosítója (0: nincs benne). */
static int64_t entryOf(const aq_mpv::Event& e) {
    const aq_mpv::Node* r = e.data ? &static_cast<aq_mpv::EventCommand*>(e.data)->result : nullptr;
    if (e.error < 0 || !r || r->format != aq_mpv::kNodeMap || !r->u.list) return 0;
    for (int i = 0; i < r->u.list->num; ++i)
        if (r->u.list->values[i].format == aq_mpv::kInt64 && std::string(r->u.list->keys[i]) == "playlist_entry_id") return r->u.list->values[i].u.int64;
    return 0;
}

/** A path_ betöltése. A válasz a libmpv sorában megelőzi az új film eseményeit, így egy korábbi film vége nem téveszthető össze az övével. */
void Film::load() {
    entry_ = kLoading;
    const char* a[] = { "loadfile", path_.c_str(), "replace", nullptr };
    if (api_.command_async(mpv_, ++loadReply_, a) < 0) entry_ = 0;
}

void Film::drain() {
    while (mpv_) {
        const aq_mpv::Event* e = api_.wait_event(mpv_, 0);
        if (e->id == aq_mpv::kNone) return;
        if (e->id == aq_mpv::kPropertyChange) onProperty(*static_cast<aq_mpv::EventProperty*>(e->data));
        else if (e->id == aq_mpv::kHook) {
            const uint64_t id = static_cast<aq_mpv::EventHook*>(e->data)->id;   // az esemény a következő hívásig érvényes
            if (ours()) onOpened();
            api_.hook_continue(mpv_, id);
        }
        else if (e->id == aq_mpv::kStartFile) started_ = static_cast<aq_mpv::EventStartFile*>(e->data)->entryId;
        else if (e->id == aq_mpv::kPlaybackRestart) { if (ours()) onRestart(); }
        else if (e->id == aq_mpv::kGetPropertyReply && e->userdata >= kAskReply && e->userdata < kAskReply + kAsk.size()) answer(*e);
        else if (e->id == aq_mpv::kCommandReply && e->userdata == kShotReply) shotDone(e->error >= 0);
        else if (e->id == aq_mpv::kCommandReply && e->userdata == kAudioReply) audioAdded(e->error >= 0);
        else if (e->id == aq_mpv::kCommandReply && e->userdata == loadReply_) entry_ = entryOf(*e);
        else if (e->id == aq_mpv::kEndFile) onEnd(*static_cast<aq_mpv::EventEndFile*>(e->data));
    }
}

/** A libmpv a film végén áll. */
void Film::atEnd() {
    endCheck_ = {};
    if (lostSource()) {
        const uint64_t t = token_;
        token_ = 0;
        quiet();
        cmd({ "stop" });
        idle();
        h_.finished();
        event(t, "\"event\":\"error\",\"code\":\"read\",\"position\":" + num(lastPos_));
        return;
    }
    if (loopB_ >= 0 && loopIn_) {   // a részlet a film végéig tart
        if (!jumping_) jump(num(loopA_), "absolute+exact", !still());
        return;
    }
    ended_ = true;
    rouse();
    if (!piped()) {
        event(token_, "\"event\":\"ended\"");
        return;
    }
    // a libmpv mindent átadott, de a vége még a csőben és a láncban van
    h_.audio.finish();
    endWaits_ = true;
    jumpBy_ = clock::now() + std::chrono::milliseconds(static_cast<int>(1000 * chain_) + 1000);
}

void Film::tick() {
    const auto now = clock::now();
    if (loadBy_ != clock::time_point{} && now >= loadBy_) {
        loadBy_ = {};
        if (token_ && !loaded_) finishLoad();
    }
    if (startBy_ != clock::time_point{} && now >= startBy_) startNow();   // a tekerés vége nem jött meg
    if (soundBy_ != clock::time_point{} && now >= soundBy_) soundAgain();
    if (piped() && token_ && loaded_) {
        if (jumping_ && now >= jumpBy_) landed();   // a libmpv nem jelezte az ugrás végét: a film nem ragadhat állva
        loopTick();
        if (endCheck_ != clock::time_point{} && !jumping_ && !paused_) {
            if (prop("eof-reached") == "yes") atEnd();
            else if (now >= endCheck_) endCheck_ = {};
        }
        if (endWaits_ && !paused_ && (h_.audio.done() || now >= jumpBy_)) {
            endWaits_ = false;
            quiet();
            event(token_, "\"event\":\"ended\"");
        }
        if (!jumping_ && !paused_ && !ended_ && now >= retryAt_ && h_.audio.lost()) {
            retryAt_ = now + std::chrono::milliseconds(kRetryMs);
            resync();
        }
    }
    if (pagesAt_ != clock::time_point{} && now >= pagesAt_) {
        pagesAt_ = {};
        const bool both = std::exchange(pagesBoth_, false);
        if (comparing_) {
            bool ok = true;
            if (both) { applyColors(false); ok = h_.grab(0); applyColors(true); }
            ok = ok && h_.grab(1);
            if (ok) h_.split(compareX_);
            else compareEnd();
        } else if (token_ && loaded_ && still() && !ended_) {
            sameFrame();   // settleColors
        }
    }
    if (posNext_ != clock::time_point{} && now >= posNext_) {
        posNext_ = now + std::chrono::milliseconds(250);
        position();
    }
}

void Film::onProperty(const aq_mpv::EventProperty& p) {
    const std::string name = p.name;
    const bool flag = p.format == aq_mpv::kFlag && p.data && *static_cast<int*>(p.data);
    const std::string text = p.format == aq_mpv::kString && p.data ? *static_cast<char**>(p.data) : "";
    if (name == "pause") {
        const bool was = paused_;
        paused_ = flag;
        if (was && !flag && endWaits_)
            jumpBy_ = clock::now() + std::chrono::milliseconds(static_cast<int>(1000 * chain_) + 1000);
        rouse();
        if (!flag) compareEnd();   // bárki indította el: a vonal csak álló képen él
        position();
    } else if (name == "eof-reached") {
        // Csövön menő hangnál a végén folytatva egy elavult „nem” is jöhet: a mostani állapot számít
        const bool flag = piped() ? prop("eof-reached") == "yes" : p.format == aq_mpv::kFlag && p.data && *static_cast<int*>(p.data);
        if (flag) {
            if (token_ && loaded_ && !ended_) atEnd();
        } else if (ended_) {   // visszatekerés a végéről
            ended_ = false;
            rouse();
            if (!piped()) set("pause", "no");   // csövön menő hangnál az ugrás vége indítja
            position();
        }
    } else if (name == "sub-text" || name == "secondary-sub-text") {
        sendSubtitle();
    } else if (name == "audio-params/channels") {
        applyMix();
    } else if (name == "hwdec-current") {
        if (text != hwdec_) { hwdec_ = text; if (loaded_) sendLoaded(); }
    } else if (name == "current-tracks/sub/id" || name == "current-tracks/audio/id") {
        if (name[15] == 'a') {
            if (!text.empty()) { if (ours()) soundId_ = text; }   // megnyitáskor még az előző film sávja is megjöhet
            else if (loaded_ && !soundId_.empty() && !piped() && soundBy_ == clock::time_point{}) soundBy_ = clock::now() + std::chrono::milliseconds(kSoundWaitMs);
        }
        if (!loaded_) return;
        chooseSubRenderer();
        sendLoaded();   // a felület a tényleges sávot mutatja
    }
}

/**
 * A film hangja eltűnt, mert a kimenetét elvették (a „Minden hang” híd vagy más program kizárólagosan megnyitotta, vagy kihúzták):
 * a libmpv ilyenkor kb. 1 s után végleg hang nélkül játszik tovább. Újra kérjük a hangsávot a kért eszközön; ha az alapértelmezett
 * eszköz a híd kábele, felváltva azon is. Más hangszóróra soha nem váltunk: a film ott magától, akár hangosabban szólalna meg.
 * Kihúzott eszköznél a kábelre sem. Sávváltáskor a sáv közben magától megjön.
 */
void Film::soundAgain() {
    soundBy_ = {};
    if (!token_ || !loaded_ || soundId_.empty()) return;
    if (!prop("current-tracks/audio/id").empty()) { soundTries_ = 0; return; }
    if (soundTries_ >= kSoundTries) return;   // a következő tekerés vagy indítás újra próbálja (command)
    if (soundTries_ == 0 && h_.log) h_.log("[Videó] A film hangkimenete megszűnt; újranyitás.");
    // nem vár a libmpv-re: egy sikertelen nyitás neki egy másodperc
    const bool there = prop("audio-device-list").find("\"" + device_ + "\"") != std::string::npos;
    const bool cable = soundTries_ % 2 == 0 && there && h_.defaultIsCable && h_.defaultIsCable();
    cmd({ "set", "audio-device", cable ? "auto" : device_ });
    cmd({ "set", "aid", soundId_ });
    ++soundTries_;
    soundBy_ = clock::now() + std::chrono::milliseconds(kSoundRetryMs);
}

/** A sima szöveges feliratot a lap rajzolja (a gombok fölé tud csúszni); a formázottat és a képest a libmpv a képre. */
void Film::chooseSubRenderer() {
    applySecondSub();
    const std::string c = prop("current-tracks/sub/codec");
    webSubs_ = !h_.onOtherScreen() && (c == "subrip" || c == "webvtt" || c == "mov_text" || c == "text");   // a másik kijelzőn nincs lap
    set("sub-visibility", webSubs_ ? "no" : "yes");
    set("secondary-sub-visibility", h_.onOtherScreen() ? "yes" : "no");   // az ablakban a másodikat mindig a lap írja ki
    sendSubtitle();
}

/** A lap által kiírt feliratok; a "text2" a másodiké, és csak bekapcsolt második feliratnál szerepel. */
void Film::sendSubtitle() {
    if (!token_) return;
    event(token_, "\"event\":\"subtitle\",\"text\":" + quote(webSubs_ ? prop("sub-text") : "") +
                      (second_ && !h_.onOtherScreen() ? ",\"text2\":" + quote(prop("secondary-sub-text")) : ""));
}

/**
 * Második felirat: csak bekapcsolt első mellett, másik sávból, és csak szöveges. Ha az első közben erre a sávra vált, a
 * második szünetel, és később magától visszajön.
 */
void Film::applySecondSub() {
    const std::string first = prop("current-tracks/sub/id"), want = std::to_string(sid2_);
    second_ = false;
    for (int i = 0, n = sid2_ > 0 && !first.empty() && first != want ? static_cast<int>(dbl(prop("track-list/count"))) : 0; i < n && !second_; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        if (prop((t + "type").c_str()) != "sub" || prop((t + "id").c_str()) != want) continue;
        const std::string c = prop((t + "codec").c_str());
        if (c == "hdmv_pgs_subtitle" || c == "dvd_subtitle" || c == "dvb_subtitle" || c == "xsub") return set("secondary-sid", "no");
        second_ = true;
    }
    set("secondary-sid", second_ ? want : "no");
}

/**
 * A szöveges feliratok kinézete, ha a libmpv rajzolja őket (másik kijelzőn): ugyanaz a négy stílus, mint a lapon (video.css, subLook).
 * A formázott (ASS) felirat a sajátját tartja meg. Az alapstílusnál minden a libmpv alapértéke, a doboz az ensure()-ban beállított.
 */
void Film::applySubStyle() {
    SubLook l = look_;
    if (l.style != "custom") l = l.style == "outline" ? SubLook{ "outline", "sans", "#FFFFFF", "thick", "none" }
                               : l.style == "yellow" ? SubLook{ "yellow", "sans", "#FFC44D", "thick", "none" } : SubLook{};
    if (l.style == "box" && !looked_) return;
    looked_ = true;
#if defined(_WIN32)
    const char *serif = "Georgia", *mono = "Consolas";
#elif defined(__APPLE__)
    const char *serif = "Georgia", *mono = "Menlo";
#else
    const char *serif = "serif", *mono = "monospace";
#endif
    set("sub-font", l.font == "serif" ? fontName(serif) : l.font == "mono" ? fontName(mono) : plainFont_);
    set("sub-color", l.color);
    const double size = dbl(prop("sub-font-size"));   // a körvonal a betű méretéhez igazodik: a lapon 24 képpontos betűnél 1, illetve 2
    set("sub-border-size", l.style == "box" ? plainEdge_ : num(l.edge == "thick" ? size / 12 : l.edge == "thin" ? size / 24 : 0));
    set("sub-border-color", "#FF000000");
    set("sub-border-style", l.box == "none" ? "outline-and-shadow" : "background-box");
    set("sub-back-color", l.box == "none" ? "#00000000" : l.style == "box" ? "#DB0C0B0A" : l.box == "half" ? "#800C0B0A" : "#FF0C0B0A");
}

/**
 * Az általános névre (sans-serif) a libass Linuxon mást is elővehet, mint a rendszer: sok telepített készletnél előbb egy arab
 * betűt, amelynek a számjegyei kisebbek. A készlet valódi nevével ez nem fordul elő.
 */
std::string Film::fontName(const std::string& generic) const {
    const std::string real = h_.font ? h_.font(generic) : "";
    return real.empty() ? generic : real;
}

/** A libmpv által rajzolt felirat (ASS, PGS) is a gombok fölé kerül, amíg azok látszanak. */
void Film::applySubPos() {
    const double up = !h_.onOtherScreen() && height_ > 0 ? 100.0 * lift_ / height_ : 0;
    set("sub-pos", num(std::max(0.0, subPos_ - up)));
    set("secondary-sub-pos", subPos_ < 50 ? "100" : "0");   // a libmpv a másodikat felülre írja; ha ott az első van, akkor alulra
}

void Film::onRestart() {
    if (token_ == 0) return;
    // Ha ennél a filmnél két egymás utáni tekerés is nagyon lassú volt (nagy kulcskocka-köz, gyenge gép), utána a kulcskockáig
    // ugrunk. Egyetlen lassú tekerés még nem elég: a kulcskocka akár 10 másodperccel a kért hely előtt lehet.
    if (seekAt_ != clock::time_point{}) {
        slowSeeks_ = clock::now() - seekAt_ > std::chrono::milliseconds(slowSeekMs) ? slowSeeks_ + 1 : 0;
        if (slowSeeks_ >= 2) slowSeek_ = true;
    }
    seekAt_ = {};
    if (loaded_ && jumping_) landed();
    if (loaded_ && startBy_ != clock::time_point{}) startNow();
    if (loaded_) {
        if (still() && redraws_ > 0) {
            // a libmpv az utoljára dekódolt kocka állását mondja, a látható még az előző lehet: a jó állás után még egyszer kérjük
            redraws_ = geometryShown() ? std::min(redraws_ - 1, 1) : redraws_ - 1;
            if (redraws_ > 0) sameFrame();
        }
        if (comparing_) comparePages(true);   // másik kocka, vagy ugyanaz újrarajzolva
        position();
        return;
    }
    if (!prop("video-params/w").empty()) { finishLoad(); return; }
    // még nincs kép: vagy rögtön jön, vagy nincs hozzá dekóder
    if (loadBy_ == clock::time_point{}) loadBy_ = clock::now() + std::chrono::milliseconds(400);
}

void Film::finishLoad() {
    const int n = static_cast<int>(dbl(prop("track-list/count")));
    std::string missing;
    bool picture = false;
    for (int i = 0; i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        if (prop((t + "type").c_str()) != "video" || prop((t + "albumart").c_str()) == "yes") continue;
        if (prop((t + "selected").c_str()) == "yes") picture = true;
        else if (missing.empty()) missing = prop((t + "codec").c_str());
    }
    if (!picture) { noPicture(missing); return; }   // a libmpv ilyenkor csak a hangot játszaná, hiba nélkül
    loadBy_ = {};
    loaded_ = true;
    // a hangsáv már a betöltés alatt elveszett, mert a kimenet épp foglalt volt
    if (!piped() && !soundId_.empty() && prop("current-tracks/audio/id").empty()) soundBy_ = clock::now() + std::chrono::milliseconds(kSoundWaitMs);
    rotateShown_ = static_cast<int>(dbl(prop("video-out-params/rotate")));
    if (cropWanted_ && h_.findCrop) h_.findCrop(token_);   // a kis képek példánya keresi, a lejátszást nem lassítja
    // a feliratnál csak itt: a film mellett lévő fájlok később kerülhetnek a listára
    if (const int s = std::exchange(wantSid_, 0); s > 0 && !hasTrack("sub", std::to_string(s))) set("sid", "auto");
    if (const int s = likeTrack("sub", std::exchange(likeSub_, {}))) set("sid", std::to_string(s));   // egyszer: utána a felhasználó választása él
    if (!startPaused_) startSound();
    chooseSubRenderer();
    sendLoaded();
    if (!audioFile_.empty()) event(token_, std::string("\"event\":\"audiotrack\",\"missing\":") + (audioTrack(audioFile_).empty() ? "true" : "false"));
    position();
}

/** A film H.264-es, a processzor dekódolja, és a könyvtár csak a szűkített, egy magot használó dekódert ismeri. */
bool Film::slowH264() {
    if (!(hwdec_.empty() || hwdec_ == "no") || prop("current-tracks/video/codec") != "h264") return false;
    if (decoders_.empty()) decoders_ = prop("decoder-list");
    json::Value v;
    if (!json::parse(decoders_, v) || v.type != json::Value::Type::Array) return false;
    bool narrow = false;
    for (const auto& d : v.arr) {
        const std::string codec = d.get("codec") ? d.get("codec")->stringOr("") : "", driver = d.get("driver") ? d.get("driver")->stringOr("") : "";
        if (codec != "h264") continue;
        if (driver == "h264") return false;   // a teljes, többszálú dekóder is megvan
        if (driver == "libopenh264") narrow = true;
    }
    return narrow;
}

void Film::sendLoaded() {
    const auto whole = [&](const std::string& v) { return std::to_string(static_cast<long long>(dbl(v))); };
    const std::string gamma = prop("video-params/gamma");
    std::string s = "\"event\":\"loaded\",\"duration\":" + num(dbl(prop("duration"))) + ",\"width\":" + whole(prop("width")) + ",\"height\":" +
                    whole(prop("height")) + ",\"fps\":" + num(dbl(prop("container-fps"))) + ",\"vcodec\":" + quote(prop("current-tracks/video/codec")) +
                    ",\"acodec\":" + quote(prop("current-tracks/audio/codec")) + ",\"hdr\":" + (gamma == "pq" || gamma == "hlg" ? "true" : "false") +
                    ",\"hwdec\":" + quote(hwdec_ == "no" ? "" : hwdec_) +
                    (hwdec_ == "d3d11va" && h_.gpu ? ",\"gpu\":" + quote(h_.gpu()) : "") + (slowH264() ? ",\"slowDecoder\":true" : "") + ",\"container\":" +
                    quote(prop("file-format")) + ",\"bytes\":" + whole(prop("file-size")) + ",\"aid\":" + whole(prop("current-tracks/audio/id")) +
                    ",\"sid\":" + whole(prop("current-tracks/sub/id")) + ",\"tracks\":[";
    bool first = true;
    for (int i = 0, n = std::min(64, static_cast<int>(dbl(prop("track-list/count")))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        const auto get = [&](const char* k) { return prop((t + k).c_str()); };
        if (get("albumart") == "yes" || (get("type") == "audio" && get("external") == "yes")) continue;   // a külön hangfájlt a motor mondja meg
        s += (first ? "{" : ",{") + std::string("\"id\":") + whole(get("id")) + ",\"kind\":" + quote(get("type")) + ",\"lang\":" + quote(get("lang")) +
             ",\"title\":" + quote(get("title")) + ",\"codec\":" + quote(get("codec")) + ",\"channels\":" + whole(get("demux-channel-count")) +
             (decodable(get("codec")) ? "}" : ",\"playable\":false}");
        first = false;
    }
    s += "],\"chapters\":[";
    for (int i = 0, c = std::min(500, static_cast<int>(dbl(prop("chapters")))); i < c; ++i) {
        const std::string t = "chapter-list/" + std::to_string(i) + "/";
        s += (i ? ",{" : "{") + std::string("\"t\":") + num(dbl(prop((t + "time").c_str()))) + ",\"title\":" + quote(prop((t + "title").c_str())) + "}";
    }
    event(token_, s + "]");
}

void Film::onEnd(const aq_mpv::EventEndFile& e) {
    if (stopping_) {
        const uint64_t t = stopping_;
        stopping_ = 0;
        idle();
        event(t, "\"event\":\"stopped\"");
        return;
    }
    if (token_ == 0 || e.reason != aq_mpv::kError) return;   // egy új megnyitás váltotta le
    if (entry_ == kLoading || (entry_ && e.entryId != entry_)) return;   // egy korábbi betöltésé
    if (h_.outputAlive && !h_.outputAlive() && reopen()) return;   // nem a film hibás: a rajzoló eszköz szűnt meg alatta
    std::error_code ec;
    const char* code = isUrl(path_) ? "network" : !fs::is_regular_file(u8Path(path_), ec) ? "not_found"
                     : e.error == aq_mpv::kUnknownFormat || e.error == aq_mpv::kNothingToPlay ? "not_media" : "failed";
    const uint64_t t = token_;
    token_ = 0;
    idle();
    h_.finished();
    event(t, std::string("\"event\":\"error\",\"code\":\"") + code + "\"");
}

/** Nincs betöltött film: a mérés és az összeomlás-jel is megszűnik. */
void Film::idle() {
    compareEnd();
    redraws_ = 0;
    loaded_ = ended_ = false;
    jumping_ = endWaits_ = false;
    endCheck_ = {};
    nextHow_.clear();
    quiet();
    posNext_ = loadBy_ = startBy_ = {};
    h_.thumbs(0, "");
    std::error_code ec;
    fs::remove(mark_, ec);
}

// ------------------------------------------------------------------ parancsok a laptól

namespace {
std::string track(const json::Value* v) {
    const double d = v ? v->numberOr(0) : 0;
    return d < 0 ? "no" : d < 1 ? "auto" : std::to_string(static_cast<int>(d));
}
uint64_t tokenOf(const json::Value& r) { return static_cast<uint64_t>(std::max(0.0, r.get("token") ? r.get("token")->numberOr(0) : 0)); }
} // namespace

void Film::open(const json::Value& r) {
    const auto str = [&](const char* k) { const json::Value* v = r.get(k); return v ? v->stringOr("") : std::string(); };
    const uint64_t t = tokenOf(r);
    if (t == 0) return;
    if (!ensure() || !h_.ensureOutput()) {
        event(t, "\"event\":\"error\",\"code\":\"no_player\"");
        return;
    }
    path_ = str("path");
    const bool url = isUrl(path_);
    if (url ? !ee_analyzer::player::isVideoUrl(path_) : !u8Path(path_).is_absolute()) {   // mást a motor sem küld
        event(t, "\"event\":\"error\",\"code\":\"not_found\"");
        return;
    }
    // hálózati film csak a hálózatról hivatkozhat tovább (pl. élő adás darabjai); helyi film semmire
    const char* lavf = url ? "protocol_whitelist=%30%http,https,tcp,tls,crypto,data" : "";
    set("access-references", url ? "yes" : "no");
    set("demuxer-lavf-o", lavf);
    set("stream-lavf-o", lavf);
    quiet();   // az előző film hangja
    token_ = t;
    stopping_ = 0;
    jumping_ = endWaits_ = false;
    endCheck_ = {};
    nextHow_.clear();
    retryAt_ = startBy_ = {};
    title_ = url ? "video" : u8Text(u8Path(path_).stem());
    loaded_ = ended_ = false;
    loadBy_ = {};
    stillPos_ = -1;
    h_.thumbs(url ? 0 : t, path_);
    subPos_ = 100;
    hwdec_.clear();
    centerDb_ = 0;
    lfeDb_ = kLfeOff;
    channels_ = "stereo";
    userDelay_ = 0;
    // az előző film beállításai nem öröklődnek
    for (const auto& [k, v] : { std::pair{ "speed", "1" }, { "sub-delay", "0" }, { "sub-pos", "100" }, { "sub-scale", "1" }, { "panscan", "0" },
                                { "secondary-sid", "no" }, { "secondary-sub-delay", "0" }, { "secondary-sub-pos", "0" },
                                { "keepaspect", "yes" }, { "video-rotate", "0" }, { "af", "" } })
        set(k, v);
    applyMirror(false);
    compareEnd();
    colors_ = { 0, 0, 0, 1 };
    applyColors(true);
    cropWanted_ = cropKnown_ = false;
    applyCrop({});
    rotate_ = redraws_ = 0;
    applyLoop(-1, -1);
    sid2_ = -1;
    second_ = false;
    applyDelay();
    device_ = h_.audioDevice(str("device"));
    set("audio-device", device_);
    soundId_.clear();
    soundTries_ = 0;
    soundBy_ = {};
    set("aid", track(r.get("aid")));
    set("sid", track(r.get("sid")));
    wantAid_ = r.get("aid") ? static_cast<int>(r.get("aid")->numberOr(0)) : 0;
    userAid_ = wantAid_;
    audioFile_ = !str("audioFile").empty() && u8Path(str("audioFile")).is_absolute() ? str("audioFile") : "";
    dropAudioFiles(audioFile_);
    wantSid_ = r.get("sid") ? static_cast<int>(r.get("sid")->numberOr(0)) : 0;
    const auto like = [&](const char* k) {
        const json::Value* v = r.get(k);
        const auto s = [&](const char* n) { return v && v->get(n) ? v->get(n)->stringOr("") : std::string(); };
        return Like{ s("lang"), s("title") };
    };
    likeAudio_ = like("likeAudio");
    likeSub_ = like("likeSub");
    if (const json::Value* s = r.get("settings"); s && s->type == json::Value::Type::Object)   // ahogy a felhasználó ezt a filmet legutóbb nézte
        for (const auto& [k, v] : s->obj)
            if (k != "aid" && k != "sid") setKey(k, v);
    if (const json::Value* p = r.get("prefs"); p && p->type == json::Value::Type::Object)   // az egész programra szóló beállítások
        for (const auto& [k, v] : p->obj) setKey(k, v);
    lastPos_ = std::max(0.0, r.get("start") ? r.get("start")->numberOr(0) : 0);
    set("start", num(lastPos_));
    slowSeek_ = false;
    slowSeeks_ = 0;
    seekTo_ = -1;
    seekAt_ = {};
    startPaused_ = r.get("paused") && r.get("paused")->b;
    reopened_ = 0;
    set("pause", "yes");   // állva töltődik be: a hang nem indulhat el kép nélkül (onOpened, finishLoad)
    if (!str("screen").empty()) mini(false);
    h_.setScreen(str("screen"));
    if (mini_ != Mini::Off) miniEvent();   // a sor következő filmje is a kisablakban megy
    std::ofstream(mark_) << "1";
    load();
    posNext_ = clock::now() + std::chrono::milliseconds(250);
    rouse();
    h_.changed();
}

void Film::stop(uint64_t t) {
    if (token_ == 0 || t != token_) {   // nincs betöltve (pl. hibás volt): azonnal áll
        if (t && t != stopping_) event(t, "\"event\":\"stopped\"");
        return;
    }
    compareEnd();
    stopping_ = token_;
    token_ = 0;
    quiet();           // a sor a visszajelzés után zenét indíthat: addigra csend van
    cmd({ "stop" });   // a visszajelzés a libmpv END_FILE eseményénél megy ki
    h_.finished();
    h_.changed();
}

void Film::command(const json::Value& r) {
    const uint64_t t = tokenOf(r);
    const std::string a = r.get("action") ? r.get("action")->stringOr("") : "";
    const json::Value* v = r.get("value");
    const json::Value* at = r.get("position");
    if (a == "stop") return stop(t);
    if (t == 0 || t != token_) return;
    rouse();
    if (!loaded_ && (a == "play" || a == "pause")) startPaused_ = a == "pause";   // betöltés közben érkezett
    if (!loaded_ && a == "play") return;
    if ((a == "play" || a == "seek") && soundTries_ >= kSoundTries) { soundTries_ = 0; soundBy_ = clock::now(); }   // a korábbi próbák nem hozták vissza a hangot
    if (piped() && loaded_ && (a == "play" || a == "pause" || a == "seek")) {
        if (a == "pause") {
            jumpPlay_ = false;
            paused_ = true;   // a libmpv visszajelzése még úton van, de tick() addig se küldjön ended-et
            set("pause", "yes");
            quiet();
        } else if (a == "play") {
            // a szünetben kiürült hang helyére: a kért vagy a mostani helytől újra
            if (at || still() || ended_) jump(num(at ? at->numberOr(0) : 0), at ? "absolute+exact" : "relative+exact", true);
        } else if (at) {
            jump(num(at->numberOr(0)), slowSeek_ ? "absolute+keyframes" : "absolute+exact", (ended_ && !endWaits_) || !still());
            seekAt_ = clock::now();
            lastPos_ = seekTo_ = at->numberOr(0);
        }
        return;
    }
    if (a == "play" || a == "pause") startBy_ = {};   // a felhasználó már döntött
    if (a == "play") {
        if (at) cmd({ "seek", num(at->numberOr(0)), "absolute+exact" });
        set("pause", "no");
    } else if (a == "pause") {
        set("pause", "yes");
    } else if (a == "seek") {
        if (at) {
            cmd({ "seek", num(at->numberOr(0)), slowSeek_ ? "absolute+keyframes" : "absolute+exact" });
            seekAt_ = clock::now();
            lastPos_ = seekTo_ = at->numberOr(0);
        }
    } else if (a == "step") {
        quiet();
        compareEnd();
        cmd({ v && v->numberOr(1) < 0 ? "frame-back-step" : "frame-step" });
    } else if (a == "snapshot") {
        snapshot();
    } else if (a == "loop") {
        const json::Value* from = r.get("a");
        const json::Value* to = r.get("b");
        applyLoop(from ? from->numberOr(-1) : -1, to ? to->numberOr(-1) : -1);
    } else if (a == "set" && v) {
        setKey(r.get("key") ? r.get("key")->stringOr("") : "", *v);
    }
}

void Film::setKey(const std::string& k, const json::Value& v) {
    const double d = v.numberOr(0);
    if (k == "aid") {
        userAid_ = static_cast<int>(d);
        if (d < 0) soundId_.clear();   // a felhasználó kapcsolta ki: ez nem elveszett hang
        set("aid", track(&v));
        if (!audioFile_.empty()) { audioFile_.clear(); dropAudioFiles(""); }   // a film sávja a külön hangfájl helyett
        if (piped()) resync();   // a régi hangsáv maradéka ne szóljon
    }
    else if (k == "sid") {
        if (second_ && track(&v) == std::to_string(sid2_)) set("secondary-sid", "no");   // a már kiválasztott sávot a libmpv nem veszi át
        set("sid", track(&v));
    }
    else if (k == "chapter") {
        const std::string n = std::to_string(static_cast<int>(d));
        // csövön menő hangnál ez is ugrás: álló filmmel, a hang útja közben ürül
        if (piped() && loaded_) jump(num(dbl(prop(("chapter-list/" + n + "/time").c_str()))), "absolute+exact", (ended_ && !endWaits_) || !still());
        else set("chapter", n);
    }
    else if (k == "speed") set("speed", num(d));
    else if (k == "audioDelayMs") { userDelay_ = d / 1000; applyDelay(); }
    else if (k == "sid2") {
        sid2_ = d >= 1 ? static_cast<int>(d) : -1;
        if (loaded_) chooseSubRenderer();
    }
    else if (k == "subDelayMs") {
        set("sub-delay", num(d / 1000));
        set("secondary-sub-delay", num(d / 1000));
    }
    else if (k == "subStyle") { look_.style = v.str; applySubStyle(); }
    else if (k == "subFont") { look_.font = v.str; applySubStyle(); }
    else if (k == "subColor") { look_.color = v.str; applySubStyle(); }
    else if (k == "subOutline") { look_.edge = v.str; applySubStyle(); }
    else if (k == "subBox") { look_.box = v.str; applySubStyle(); }
    else if (k == "subPos") { subPos_ = d; applySubPos(); }
    else if (k == "subScale") set("sub-scale", num(d));
    else if (k == "rotate") applyRotation(static_cast<int>(d));
    else if (k == "brightness" || k == "contrast" || k == "saturation" || k == "gamma") {
        colors_[k[0] == 'b' ? 0 : k[0] == 'c' ? 1 : k[0] == 's' ? 2 : 3] = d;
        applyColors(true);
        if (comparing_) comparePages(false);
        else settleColors();
    }
    else if (k == "crop") {
        cropWanted_ = v.str == "auto";
        if (!cropWanted_ || cropKnown_) applyCrop(cropWanted_ ? found_ : Crop{});
        if (cropWanted_ && cropKnown_) cropFound(token_, found_);
        else if (cropWanted_ && loaded_ && h_.findCrop) h_.findCrop(token_);   // betöltés közben a finishLoad kéri
    }
    else if (k == "mirror") applyMirror(v.b);
    else if (k == "aspect") {
        set("keepaspect", v.str == "stretch" ? "no" : "yes");
        set("panscan", v.str == "fill" ? "1" : "0");
    }
    else if (k == "screen") {
        if (!v.str.empty()) mini(false);
        compareEnd();
        h_.setScreen(v.str);
    }
    else if (k == "mini") mini(v.b);
    else if (k == "centerDb" || k == "lfeDb") { (k == "lfeDb" ? lfeDb_ : centerDb_) = d; applyMix(); }
    else if (k == "channels") { channels_ = v.str; applyMix(); }
    // "fullscreen" a lapé
}

void Film::mini(bool on) {
    if (h_.setMini && on != (mini_ != Mini::Off)) {
        compareEnd();
        mini_ = h_.setMini(on);
        screenChanged();
        h_.changed();
    }
    if (token_) miniEvent();   // ha nem sikerült, a lap akkor is a tényleges állást mutassa
}

void Film::miniEvent() {
    event(token_, std::string("\"event\":\"mini\",\"on\":") + (mini_ != Mini::Off ? "true" : "false") + ",\"top\":" + (mini_ == Mini::OnTop ? "true" : "false"));
}

double Film::pictureRatio() const {
    const double w = dbl(prop("video-params/w")), h = dbl(prop("video-params/h")), dw = dbl(prop("video-params/dw")), dh = dbl(prop("video-params/dh"));
    if (w <= 0 || h <= 0) return 16.0 / 9;
    double r = dw > 0 && dh > 0 ? dw / dh : w / h;
    if (crop_.w > 0 && crop_.h > 0) r *= (static_cast<double>(crop_.w) / crop_.h) / (w / h);
    return static_cast<int>(dbl(prop("video-out-params/rotate"))) % 180 == 90 ? 1 / r : r;
}

/** A színek a libmpv saját beállításai: videókártyás dekódolásnál is hatnak, és nem lassítanak. on = false: a film eredeti színei. */
void Film::applyColors(bool on) {
    applyPeak();
    on = on && colorsUsable_;
    const char* const keys[] = { "brightness", "contrast", "saturation" };
    for (size_t i = 0; i < 3; ++i) set(keys[i], std::to_string(static_cast<int>(on ? colors_[i] : 0)));
    // a libmpv skálája: 100 a nyolcszoros gamma
    set("gamma", num(on && colors_[3] > 0 ? 100 * std::log(colors_[3]) / std::log(8.0) : 0));
}

/**
 * A libmpv a HDR-film legfényesebb pontját kockáról kockára követi. Álló képen ez megjegyezné az állított színekkel mért csúcsot,
 * és az eredeti kép sötét maradna; ezért csak akkor kapcsol ki, amikor a színek vagy a vonal használatban van.
 */
void Film::applyPeak() {
    const bool off = colorsUsable_ && (comparing_ || colors_ != std::array<double, 4>{ 0, 0, 0, 1 });
    if (off == peakOff_) return;
    peakOff_ = off;
    set("hdr-compute-peak", off ? "no" : "auto");
}

/**
 * A libmpv elveszíthet egy színváltozást, ha épp futó rajzolás közben érkezik: álló képnél a régi kép maradna. Az utolsó
 * változás után ugyanazt a kockát újra kérjük; menő filmnél a következő kocka úgyis friss.
 */
void Film::settleColors() {
    if (!token_ || !loaded_ || !still() || ended_ || startBy_ != clock::time_point{}) return;
    pagesAt_ = clock::now() + std::chrono::milliseconds(150);
    pagesBoth_ = false;
    rouse();
}

void Film::setColorsUsable(bool on) {
    if (on == colorsUsable_) return;
    if (!on) compareEnd();
    colorsUsable_ = on;
    applyColors(true);
    settleColors();
}

/** A lapok nem azonnal készülnek: a gyors csúszkamozgást és az ablak méretezését összevárjuk (tick). */
void Film::comparePages(bool both) {
    const auto at = clock::now() + std::chrono::milliseconds(both ? 200 : 0);
    if (both || pagesAt_ == clock::time_point{}) pagesAt_ = at;
    pagesBoth_ |= both;
    rouse();
}

void Film::compare(bool on, double x) {
    if (!on) {
        compareEnd();
        return;
    }
    if (!(h_.grab && h_.split) || !colorsUsable_ || !loaded_ || !still() || ended_ || h_.onOtherScreen()) {
        if (token_) event(token_, "\"event\":\"compare\",\"on\":false");
        return;
    }
    compareX_ = std::clamp(std::isfinite(x) ? x : 0.5, 0.0, 1.0);
    if (!comparing_) {
        comparing_ = true;   // a két lap már csúcskeresés nélkül készül (applyPeak)
        applyColors(false);
        const bool before = h_.grab(0);
        applyColors(true);
        if (!before || !h_.grab(1)) {
            comparing_ = false;
            applyPeak();
            event(token_, "\"event\":\"compare\",\"on\":false");
            return;
        }
        pagesAt_ = {};       // a színek épp várt újrarajzolása itt már megtörtént
        event(token_, "\"event\":\"compare\",\"on\":true");
    }
    h_.split(compareX_);
}

void Film::compareEnd() {
    pagesAt_ = {};
    pagesBoth_ = false;
    if (!std::exchange(comparing_, false)) return;
    applyPeak();
    settleColors();
    h_.split(-1);
    if (token_) event(token_, "\"event\":\"compare\",\"on\":false");
}

void Film::cropFound(uint64_t token, const Crop& c) {
    if (token == 0 || token != token_) return;
    found_ = c;
    cropKnown_ = true;
    if (!cropWanted_) return;   // közben kikapcsolták
    applyCrop(c);
    event(token_, "\"event\":\"crop\",\"x\":" + std::to_string(c.x) + ",\"y\":" + std::to_string(c.y) + ",\"w\":" + std::to_string(c.w) + ",\"h\":" + std::to_string(c.h));
}

void Film::applyCrop(const Crop& c) {
    const bool same = c.w == crop_.w && (c.w == 0 || (c.x == crop_.x && c.y == crop_.y && c.h == crop_.h));
    crop_ = c;
    set("video-crop", c.w > 0 ? std::to_string(c.w) + "x" + std::to_string(c.h) + "+" + std::to_string(c.x) + "+" + std::to_string(c.y) : "");
    if (!same) redrawPaused();
}

void Film::applyRotation(int degrees) {
    rotateShown_ = ((rotateShown_ + degrees - rotate_) % 360 + 360) % 360;
    rotate_ = degrees;
    set("video-rotate", std::to_string(degrees));
    redrawPaused();
}

/**
 * Álló képnél a levágás és a forgatás csak a következő kockán látszana: ugyanazt a kockát újra kérjük. A libmpv előbb a már
 * kész, régi állású kockát is visszaadhatja, ezért az onRestart ismét kéri, amíg kell.
 */
void Film::redrawPaused() {
    if (!loaded_ || !still() || ended_) return;
    redraws_ = 6;
    sameFrame();
}
/** Ugyanaz a kocka újra. Csövön menő hangnál a szokásos ugrással, különben a csőben lévő hang elcsúszna a képtől. */
void Film::sameFrame() {
    if (piped()) resync();
    else cmd({ "seek", "0", "relative+exact" });
}
bool Film::geometryShown() const {
    const auto whole = [this](const char* k) { return static_cast<int>(dbl(prop(k))); };
    const int w = whole("video-out-params/crop-w"), h = whole("video-out-params/crop-h");
    return whole("video-out-params/rotate") == rotateShown_ &&
           (crop_.w > 0 ? w == crop_.w && h == crop_.h : w == 0 || (w == whole("video-out-params/w") && h == whole("video-out-params/h")));
}

/**
 * Tükrözés a kirajzolás végén, a videókártyán. A libmpv saját tükröző szűrője (vf=hflip) videókártyás dekódolásnál nem
 * indul el: a kép változatlan maradna. A feliratot a libmpv ez után rajzolja, az tehát olvasható marad.
 */
void Film::applyMirror(bool on) {
    // a törlés is a parancsok sorában megy: a set() megelőzné a még sorban álló hozzáadást, és a tükör beragadna
    cmd({ "change-list", "glsl-shaders", "clr", "" });
    cmd({ "set", "vf", "" });
    if (!on) return;
    const fs::path file = mark_.parent_path() / "aqulify-tukor.glsl";
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << "//!HOOK OUTPUT\n//!BIND HOOKED\n//!DESC aqulify-tukor\nvec4 hook() { return HOOKED_tex(vec2(1.0 - HOOKED_pos.x, HOOKED_pos.y)); }\n";
    f.close();
    if (!f) {   // tele a lemez, vagy nem írható a mappa: a régi út, amely legalább processzoros dekódolásnál tükröz
        if (h_.log) h_.log("[Videó] A tükrözés szűrője nem írható ki; a libmpv saját szűrője tükröz, videókártyás dekódolásnál hatástalan lehet.");
        cmd({ "set", "vf", "hflip" });
        return;
    }
    cmd({ "change-list", "glsl-shaders", "append", u8Text(file) });   // így az útvonalban lévő elválasztójel nem számít
}

/** Ugyanaz a fájl-e; a libmpv az útvonalat más írásmóddal is visszaadhatja (Windowson a fordított perjel). */
static bool sameFile(const std::string& a, const std::string& b) { return !a.empty() && !b.empty() && u8Path(a).lexically_normal() == u8Path(b).lexically_normal(); }

/** A libmpv listája a külön hangfájlról: a következő betöltés (újranyitás is) ezt nyitja meg; a többi ilyen sáv megszűnik. */
void Film::dropAudioFiles(const std::string& keep) {
    cmd({ "change-list", "audio-files", "clr", "" });
    if (!keep.empty()) cmd({ "change-list", "audio-files", "append", keep });
    if (!loaded_) return;
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        if (prop((t + "type").c_str()) == "audio" && prop((t + "external").c_str()) == "yes" && !sameFile(prop((t + "external-filename").c_str()), keep))
            cmd({ "audio-remove", prop((t + "id").c_str()) });
    }
}

std::string Film::audioTrack(const std::string& file) {
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        if (prop((t + "type").c_str()) == "audio" && sameFile(prop((t + "external-filename").c_str()), file) && decodable(prop((t + "codec").c_str())))
            return prop((t + "id").c_str());
    }
    return {};
}

/** A film saját hangja: amit a felhasználó választott, különben az alapértelmezett vagy az első lejátszható sáv. */
std::string Film::ownAudio() {
    if (userAid_ > 0 && hasTrack("audio", std::to_string(userAid_))) return std::to_string(userAid_);
    std::string first;
    for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
        const std::string t = "track-list/" + std::to_string(i) + "/", id = prop((t + "id").c_str());
        if (prop((t + "type").c_str()) != "audio" || !hasTrack("audio", id)) continue;
        if (prop((t + "default").c_str()) == "yes") return id;
        if (first.empty()) first = id;
    }
    return first.empty() ? "no" : first;
}

void Film::addAudioFile(const std::string& file) {
    if (!token_ || !loaded_) return;
    audioAsked_ = file;
    audioAskedFor_ = token_;
    const char* a[] = { "audio-add", file.c_str(), "select", nullptr };
    if (api_.command_async(mpv_, kAudioReply, a) < 0) audioAdded(false);   // lassú meghajtó: a megnyitás nem tartja fel az ablakot
}
void Film::audioAdded(bool ok) {
    const std::string file = std::exchange(audioAsked_, {});
    if (!token_ || !loaded_ || audioAskedFor_ != token_ || file.empty()) return;   // közben másik film nyílt
    if (audioTrack(file).empty()) {   // nem hang, vagy nincs hozzá dekóder: marad, ami eddig szólt
        if (ok) {
            const std::string before = audioFile_.empty() ? "" : audioTrack(audioFile_);
            set("aid", before.empty() ? ownAudio() : before);
            dropAudioFiles(before.empty() ? "" : audioFile_);
            if (piped()) resync();
        }
        event(token_, "\"event\":\"audiofile\",\"ok\":false");
        return;
    }
    audioFile_ = file;
    dropAudioFiles(file);
    if (piped()) resync();
    event(token_, "\"event\":\"audiofile\",\"ok\":true");
    event(token_, "\"event\":\"audiotrack\",\"path\":" + quote(file));
}

void Film::clearAudioFile() {
    if (!token_ || !loaded_) return;
    set("aid", ownAudio());
    audioFile_.clear();
    dropAudioFiles("");
    if (piped()) resync();
    event(token_, "\"event\":\"audiofile\",\"ok\":true");
    event(token_, "\"event\":\"audiotrack\",\"path\":\"\"");
}

fs::path Film::audioFolder() const {
    return !audioFile_.empty() ? u8Path(audioFile_).parent_path() : isUrl(path_) ? fs::path() : u8Path(path_).parent_path();
}

/**
 * Részlet ismétlése (másodperc): a B-nél a libmpv a hang megszakítása nélkül az A-ra ugrik. Csak a B előttről: ha a film már a
 * B-n túl van, azonnal az A-ra ugrunk, a B mögé tekerve viszont ismétlés nélkül megy tovább (mint a zenénél, FilePlayer::setLoop).
 * b < 0: csak az A van meg, még nincs ismétlés; a < 0: vége. Csövön menő hangnál (macOS) a jump() ugrik, a loopTick() szavára:
 * a libmpv saját ugrása kihagyná a cső ürítését.
 */
void Film::applyLoop(double a, double b) {
    const bool on = a >= 0 && b > a;
    if (piped()) {
        loopA_ = on ? a : -1;
        loopB_ = on ? b : -1;
        loopIn_ = on;
    } else {
        set("ab-loop-b", "no");   // előbb ki: a régi és az új pont párosa ne ugorjon
        set("ab-loop-a", on ? num(a) : "no");
        if (on) set("ab-loop-b", num(b));
    }
    // a felület a B-t a látott helyre teszi, a film addigra egy kicsit továbbment
    if (!on || !loaded_ || (!ended_ && timePos() < b - 0.05)) return;
    if (piped()) jump(num(a), "absolute+exact", (ended_ && !endWaits_) || !still());
    else cmd({ "seek", num(a), "absolute+exact" });
    lastPos_ = seekTo_ = a;
}

/** Csövön menő hangnál, kb. 50 ms-onként: a B-t elérve ugrás az A-ra. A már úton lévő hang elvész, így a B utáni rész nem szól meg. */
void Film::loopTick() {
    if (loopB_ < 0 || jumping_ || ended_ || paused_) return;
    if (timePos() < loopB_) loopIn_ = true;
    else if (loopIn_) jump(num(loopA_), "absolute+exact", true);
}

void Film::setDrawDelay(double seconds) {
    if (!std::isfinite(seconds) || seconds == draw_) return;
    draw_ = seconds;
    cmd({ "set", "audio-delay", delay() });   // nem vár a libmpv-re, amely közben a rajzolásra várhat
}

void Film::setChainDelay(double seconds) {
    if (!std::isfinite(seconds)) return;
    const double was = chain_;
    chain_ = std::clamp(seconds, 0.0, 15.0);
    if (chain_ == was) return;
    applyDelay();
    // nagy ugrásnál a libmpv sokáig simítana (álló vagy rohanó kép): a mostani helyről újra összehangol
    if (token_ && loaded_ && !paused_ && !ended_ && seekTo_ < 0 && std::abs(chain_ - was) >= kResyncSeconds) {
        if (piped()) resync();
        else cmd({ "seek", "0", "relative+exact" });
    }
}

/** Ugrás csövön menő hangnál. A libmpv szünetben nem ír a csőbe, így az arm() után az első minta biztosan már az új helyé. */
void Film::jump(const std::string& to, const std::string& how, bool play) {
    jumpPlay_ = play;
    endWaits_ = false;
    endCheck_ = {};
    if (jumping_) {   // egy ugrás már úton van: a végén a legutóbb kért hely következik
        if (how.rfind("absolute", 0) == 0) {
            nextTo_ = to;
            nextHow_ = how;
        }
        return;
    }
    jumping_ = true;
    rouse();
    if (how.rfind("absolute", 0) == 0) loopIn_ = dbl(to) < loopB_;
    jumpBy_ = clock::now() + std::chrono::milliseconds(kJumpMs);
    set("pause", "yes");
    quiet();
    cmd({ "seek", to, how });
}

/** Az ugrás megérkezett, a film áll. */
void Film::landed() {
    jumping_ = false;
    if (!nextHow_.empty()) {
        const std::string how = std::exchange(nextHow_, {});
        jump(nextTo_, how, jumpPlay_);
        return;
    }
    if (!jumpPlay_) return;
    h_.audio.arm();
    paused_ = false;   // a libmpv visszajelzése még úton van
    set("pause", "no");
    // A film végén folytatva, vagy közvetlenül a vége elé ugorva a libmpv nem küld új „vége” üzenetet: egy ideig mi kérdezzük (tick)
    ended_ = false;
    if (prop("eof-reached") == "yes") atEnd();
    else endCheck_ = clock::now() + std::chrono::seconds(2);
}

/**
 * Csatornamód kétcsatornás hangnál (pl. kétnyelvű film: balra az egyik, jobbra a másik nyelv). A DSP-lánc előtt választ,
 * hogy a Kompresszor a nem hallott oldalra ne figyeljen. "stereo": üres, nincs szűrő. A mono fele-fele keverés: nem lesz
 * hangosabb, és nem vág.
 */
std::string Film::channelFilter() const {
    const char* pan = channels_ == "mono" ? "c0=0.5*c0+0.5*c1|c1=0.5*c0+0.5*c1" : channels_ == "swap" ? "c0=c1|c1=c0"
                    : channels_ == "left" ? "c0=c0|c1=c0" : channels_ == "right" ? "c0=c1|c1=c1" : nullptr;
    if (!pan || prop("audio-params/channel-count") != "2") return {};
    return std::string("lavfi=[aformat=sample_fmts=fltp,pan=stereo|") + pan + "]";
}

/**
 * A betöltött film elindítása. A libmpv állva is tesz félre hangot (0,2 s), még a hangszűrő (csatornamód, beszéd) nélkül:
 * ilyenkor a tekerés eldobja. Szűrő nélkül a film egyszerűen elindul.
 */
void Film::startSound() {
    const bool refill = !mixFilter().empty();
    if (refill) applyMix();   // a hangsáv adatainak eseménye még úton lehet
    if (piped() && refill) return jump("0", "relative+exact", true);   // a vége indítja a hangot és a filmet
    if (refill) {   // a tekerés végén indul (onRestart): előbb a régi hang eleje még kiszólhatna
        startBy_ = clock::now() + std::chrono::milliseconds(kJumpMs);
        rouse();
        cmd({ "seek", "0", "relative+exact" });
        return;
    }
    if (piped()) h_.audio.arm();
    set("pause", "no");
}
void Film::startNow() {
    startBy_ = {};
    paused_ = false;   // a libmpv visszajelzése még úton van
    rouse();
    set("pause", "no");
}

/**
 * Beszéd (középcsatorna) és mélysugárzó-csatorna a sztereó lekeverésben. Alapállásban nincs szűrő, a lekeverés a libmpv-é,
 * bitre ugyanaz, mint nélküle. A szűrő lebegőpontos: emelésnél sem vág a DSP-lánc előtt. A mélysugárzó-csatorna 0 dB-en a
 * mozis szinten szól (+10 dB), a két csatornára felezve.
 */
void Film::applyMix() {
    if (const std::string f = mixFilter(); !f.empty() || !prop("af").empty()) set("af", f);
}
std::string Film::mixFilter() const {
    const std::string lay = prop("audio-params/channels");
    const bool lfe = lfeDb_ > kLfeOff;
    if ((centerDb_ == 0 && !lfe) || (lay != "5.1" && lay != "5.1(side)" && lay != "7.1")) return channelFilter();
    const std::string g = num(std::pow(10.0, centerDb_ / 20)), k = lfe ? "+" + num(0.5 * std::pow(10.0, (lfeDb_ + 10) / 20)) + "*c3" : "";
    return "lavfi=[aformat=sample_fmts=fltp,pan=" + lay + "|c0=c0" + k + "|c1=c1" + k + "|c2=" + g + "*c2|c3=c3|c4=c4|c5=c5" + (lay == "7.1" ? "|c6=c6|c7=c7" : "") + "]";
}

void Film::snapshot() {
    const auto [dir, pictures] = h_.shotDir();
    const int sec = static_cast<int>(timePos());
    char when[40];
    std::snprintf(when, sizeof when, " %d-%02d-%02d", sec / 3600, sec / 60 % 60, sec % 60);
    std::error_code ec;
    shotInPictures_ = pictures;
    bool fresh = false;
    for (int i = 1; i < 1000 && !fresh; ++i) {   // meglévő fájlt nem írunk felül; ha mind foglalt, nem mentünk
        shotFile_ = dir / u8Path(title_ + when + (i > 1 ? " (" + std::to_string(i) + ")" : "") + ".png");
        fresh = !fs::exists(shotFile_, ec) && !ec;
    }
    if (!fresh) {
        shotFile_.clear();
        return shotDone(false);
    }
    const std::string file = u8Text(shotFile_);
    const char* a[] = { "screenshot-to-file", file.c_str(), "video", nullptr };
    if (!mpv_ || api_.command_async(mpv_, kShotReply, a) < 0) shotDone(false);   // a mentés nem tartja fel az ablakot
}
void Film::shotDone(bool ok) {
    std::error_code ec;
    ok = ok && fs::exists(shotFile_, ec);
    event(token_, std::string("\"event\":\"snapshot\",\"ok\":") + (ok ? "true" : "false") + ",\"where\":" + (shotInPictures_ ? "\"pictures\"" : "\"home\""));
    if (ok) h_.shotSaved(shotFile_);
}

bool Film::reopen() {
    if (!token_ || ended_ || ++reopened_ > 2 || !h_.ensureOutput()) return false;
    if (loaded_) startPaused_ = still() && startBy_ == clock::time_point{};
    startBy_ = {};
    quiet();
    jumping_ = false;
    nextHow_.clear();
    compareEnd();
    redraws_ = 0;
    loaded_ = false;
    loadBy_ = {};
    hwdec_.clear();
    seekTo_ = -1;
    seekAt_ = {};
    set("start", num(lastPos_));
    set("pause", "yes");
    load();
    posNext_ = clock::now() + std::chrono::milliseconds(250);
    rouse();
    return true;
}

void Film::outputLost() {
    if (!token_) return;
    const uint64_t t = token_;
    token_ = 0;
    quiet();
    cmd({ "stop" });
    idle();
    h_.finished();
    h_.changed();
    event(t, "\"event\":\"error\",\"code\":\"failed\"");
}

void Film::abandon() {
    if (!token_ && !stopping_) return;
    token_ = stopping_ = 0;
    quiet();
    cmd({ "stop" });
    idle();
}

void Film::shutdown() {
    if (!mpv_) return;
    mini_ = Mini::Off;
    api_.set_wakeup_callback(mpv_, nullptr, nullptr);
    token_ = stopping_ = 0;
    idle();
    api_.terminate_destroy(mpv_);
    mpv_ = nullptr;
}

} // namespace aq_video
