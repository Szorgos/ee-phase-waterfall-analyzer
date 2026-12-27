#pragma once
/**
 * @file streamer_bridge.hpp
 * @brief Streamer-lejátszás (2. fázis, A szakasz: az eredeti fájl), 3. lépés: a motor cél-állapotgépe. A Linuxos, a
 *        Windows-os és a macOS-es motor közös kódja (mint az upnp_bridge.hpp).
 *
 * Mit csinál:
 *  - "streamer_select" (ws-protokoll.md 5.1): a lejátszási cél a helyi gép ("") vagy egy UPnP-renderer a "streamers"
 *    listából. A kiválasztás azonnal visszatér; a kapcsolódás (a leírás, a médiakiszolgáló, a GENA-feliratkozás) a
 *    saját munkaszálon fut. Az SCPD-k és a GetProtocolInfo (a fogadott formátumok és a legnagyobb ráta) egy külön
 *    háttérszálon jönnek, a lejátszást nem tartják fel: a lejátszás ezek nélkül is elindul, az eredményük utólag
 *    érkezik. Ha a lekérdezés nem sikerül, a ráta ismeretlen, és a B szakasz felső rátája 96 kHz (effectiveMaxRate).
 *  - A lejátszási sor a streamert vezérli (play_queue.hpp, QueueOutput): a sor tételét a médiakiszolgáló közzéteszi
 *    (upnp_media_server.hpp), és a streamer SetAVTransportURI + Play-jel kapja. A következő tételt előre
 *    SetNextAVTransportURI-val adjuk meg; ha a streamer nem tudja (nincs az SCPD-ben, 401 / 602), a szám végén
 *    (STOPPED) SetAVTransportURI + Play jön, rövid szünettel. A „következő” és az „előző” a sorban lép.
 *  - A "media" parancsok és a "set_volume" (a hangerő-csúszka) streamer-célnál a streamerre mennek (a motor kimeneti
 *    hangerejéhez nem nyúlunk). Új WS-üzenet nincs: a hangerő útja a meglévő set_volume.
 *  - Állapot: GENA-események (AVTransport, RenderingControl; a NOTIFY a médiakiszolgáló /e/<token>/avt|rcs végpontjára
 *    jön) és lekérdezés (GetPositionInfo másodpercenként lejátszás közben; ha a feliratkozás nem sikerül, a
 *    GetTransportInfo is). A "streamer_target" üzenet (5.2) minden változáskor elmegy.
 *  - Hibák: a UPnPError kódja gépi hibakódként (errorForUpnp), a nem fogadott formátumú (714) tétel kimarad, és a sor
 *    továbblép; ha a streamer a Play után 10 s alatt sem kéri a fájlt: "no_fetch" (valószínűleg a tűzfal).
 *  - Újracsatlakozás: hálózati hibánál 3 próbálkozás növekvő várakozással (1, 2, 4 s), utána célzott SSDP-keresés az
 *    UDN-re (ST: uuid:…), mert DHCP után az IP változhat; 30 s után "unreachable". A sor megmarad, a helyi lejátszás
 *    magától nem indul el.
 *  - Átvétel: ha a streamer AVTransportURI-ja már nem a miénk (más vezérlő küldött zenét), az állapot "taken", és a
 *    motor nem küld újra semmit (nem harcol vele). A felhasználó lejátszás-gombja visszaveszi.
 *
 * Szálak és zárak: minden hálózati hívás a munkaszálon (és a képességszálon) fut, soha nem a sor vagy a lejátszó
 * zárja alatt, és nem a valós idejű szálon. A QueueOutput-hívások (a sorból, a híd szálán) csak a saját zárunkat veszik,
 * és parancsot tesznek a munkaszál sorába. A saját zárunk alatt soha nem hívjuk a sort.
 *
 * NINCS MEGVALÓSÍTVA (A szakasz): a feldolgozott hang ("dsp" mód, B szakasz), DoP / natív DSD a hálózaton, SACD ISO
 * a streamerre (a tétel "format" hibával kimarad), OpenHome-vezérlés, több streamer egyszerre, a kiválasztás mentése
 * újraindítás utánra (a motor a helyi géppel indul).
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio_decoder.hpp"
#include "cue_sheet.hpp"
#include "file_player.hpp"
#include "media_session.hpp"
#include "music_library.hpp"
#include "play_queue.hpp"
#include "ssdp_search.hpp"
#include "streamer_discovery.hpp"
#include "upnp_control.hpp"
#include "upnp_media_server.hpp"

namespace ee_analyzer::upnp::target {

/** A B szakasz felső rátája, ha a streamer nem mondja meg (a tulajdonos döntése, terv 13/6). */
constexpr uint32_t kDefaultMaxRate = 96000;
/** Egymás után legfeljebb ennyi nem fogadott / nem nyitható tételt ugrunk át (mint a sor kMaxSkip-je). */
constexpr int kMaxFormatSkips = 16;
/** A felderítés utáni formátum-lekérdezés: egyszerre legfeljebb ennyi renderer, kérésenként ennyi idő. */
constexpr size_t kMaxProbes = 16;
constexpr int kProbeTimeoutMs = 1500;

/** A felső ráta: a Sink-listából, ha a streamer kimondta, különben 96 kHz (hiba, időtúllépés, ismeretlen). */
inline uint32_t effectiveMaxRate(const cp::SinkInfo& s) {
    return s.known && s.maxPcmRate > 0 ? s.maxPcmRate : kDefaultMaxRate;
}

/** UPnPError -> gépi hibakód (a streamer_target "error" mezője; a felirat a kliensé). */
inline std::string errorForUpnp(int code) {
    switch (code) {
    case 701: return "transition";   // az átmenet most nem lehetséges
    case 714: return "format";       // nem fogadott MIME-típus
    case 716: return "resource";     // a streamer nem éri el a fájlt
    case 718: return "instance";
    case 401:
    case 602: return "action";       // nincs ilyen művelet
    default: return "renderer";
    }
}

/** Hálózati hiba-e (újracsatlakozás kell), vagy a streamer válaszolt, csak hibásan. */
inline bool isNetworkError(const std::string& err) {
    return err == "connect" || err == "timeout" || err == "send" || err == "socket" || err == "head" || err == "short";
}

/** A TransportState -> a streamer_target állapota; "" ismeretlen állapotnál. */
inline std::string statusForTransport(const std::string& ts) {
    if (ts == "PLAYING") return "playing";
    if (ts == "PAUSED_PLAYBACK" || ts == "PAUSED_RECORDING") return "paused";
    if (ts == "TRANSITIONING") return "connecting";
    if (ts == "STOPPED") return "stopped";
    if (ts == "NO_MEDIA_PRESENT") return "idle";
    return "";
}

/** A streamer_target "id"-je a "streamers" lista szabálya szerint (streamer_discovery.hpp, mergeFindings). */
inline std::string deviceIdFor(const std::string& udn, uint32_t ip) {
    const std::string t = v4Text(ip);
    return streamer::stableId(udn.empty() ? "ip:" + t : "udn:" + udn + "@" + t);
}

/** Az "id" alakja: s + 16 hexa jegy (streamer::stableId). */
inline bool validDeviceId(const std::string& id) {
    if (id.size() != 17 || id[0] != 's') return false;
    for (size_t i = 1; i < id.size(); ++i)
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) return false;
    return true;
}

class StreamerService final : public player::QueueOutput {
public:
    struct Config {
        int mediaPort = ms::kMediaPort;            // 0: a rendszer választ (csak tesztben)
        int requestTimeoutMs = cp::kRequestTimeoutMs;
        int pollMs = 1000;                         // lekérdezés lejátszás közben
        int idlePollMs = 5000;                     // lekérdezés, ha nem szól
        int fetchTimeoutMs = 10000;                // ennyi idő alatt sem tölt le: "no_fetch"
        int retries = 3;                           // ennyi újrapróba (retryBaseMs, 2×, 4×), utána UDN-keresés
        int retryBaseMs = 1000;
        int reconnectWindowMs = 30000;             // ennyi ideig keressük; utána "unreachable"
        int searchMs = 2500;                       // egy SSDP-keresés ideje (MX = 1: a válasz 1 s-ot késhet; 1 s-onként újraküldi)
        double endSlackSec = 5.0;                  // STOPPED ennyin belül a hossz előtt: a szám véget ért
        std::function<std::string()> selfUdn;      // a saját vevő UDN-je (a keresés kiszűri)
        std::function<void(const std::string&)> log;
        bool customIfaces = false;                 // teszt: a saját interfészlista
        std::vector<Iface> ifaces;
    };

    StreamerService(player::PlayQueue& queue, player::FilePlayer& local) : StreamerService(queue, local, Config{}) {}
    StreamerService(player::PlayQueue& queue, player::FilePlayer& local, Config c) : queue_(queue), local_(local), cfg_(std::move(c)) {
        server_.setNotifyHandler([this](const std::string& key, const cp::NotifyRequest& rq, uint32_t peer) {
            std::shared_ptr<cp::EventSubscriber> s;
            {
                std::lock_guard<std::mutex> lk(subM_);
                s = sub_;
            }
            if (!s || (key != "avt" && key != "rcs")) return 412;
            return s->onNotify(rq, peer);
        });
        worker_ = std::thread([this] { loop(); });
    }
    ~StreamerService() {
        queue_.setOutput(nullptr);
        {
            std::lock_guard<std::mutex> lk(m_);
            ++gen_;
            cmds_.clear();
            Cmd d;
            d.kind = Cmd::Disconnect;
            d.gen = gen_;
            d.value = 1.0;   // a streamert leállítjuk (best effort)
            cmds_.push_back(d);
            quitAfterCmds_ = true;
        }
        cancel_ = true;   // a folyamatban lévő keresés / leíráskérés megszakad
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        server_.stop();
    }
    StreamerService(const StreamerService&) = delete;
    StreamerService& operator=(const StreamerService&) = delete;

    // ------------------------------------------------------------------ a WebSocket-oldal

    /**
     * "streamer_select": id "" = ez a gép; mode: "" vagy "file" (a "dsp" a B szakaszé). false: elutasítva (távoli kliens,
     * ismeretlen mód, hibás vagy nem vezérelhető eszköz); ilyenkor a cél nem változik. Ha a helyi gépen a sor egy tétele
     * szól, a lejátszás a streameren folytatódik ugyanonnan (a helyi lejátszó leáll). Vissza a helyi gépre: a streamer
     * leáll, a helyi lejátszás magától nem indul el.
     */
    bool select(const std::string& id, const std::string& mode, bool remote) {
        if (remote) return false;
        if (!mode.empty() && mode != "file") return false;
        if (!id.empty() && !validDeviceId(id)) return false;
        // a szóló tétel és helye (a zárunk nélkül: a sor a kimenetet, vagyis minket is hívhat)
        const bool wasStreamer = active_.load();
        int idx = -1;
        double pos = 0.0;
        if (wasStreamer) {
            std::string st;
            {
                std::lock_guard<std::mutex> lk(m_);
                st = s_.status;
                pos = positionLocked();
            }
            if (st == "playing" || st == "connecting") idx = queue_.currentIndex();
        } else if (player::QueueItem it; local_.isPlaying() && queue_.itemFor(local_.currentToken(), it)) {
            idx = queue_.currentIndex();
            pos = local_.position();
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            if (id == s_.id) {
                if (!id.empty() && s_.status == "error") {   // ugyanaz újra: új kísérlet
                    if (s_.token != 0 && !s_.path.empty()) {
                        // Van betöltött tétel: az indul újra (az Open szükség esetén kapcsolódik is). Csak kapcsolódásnál
                        // az állapot "connecting"-ben maradna: a tétel miatt "idle" nem lehet, de semmi nem indítaná el.
                        Cmd c;
                        c.kind = Cmd::Open;
                        c.gen = gen_;
                        c.token = s_.token;
                        c.path = s_.path;
                        c.item = s_.item;
                        c.value = positionLocked();
                        cmds_.push_back(std::move(c));
                    } else {
                        pushLocked(Cmd::Connect);
                    }
                    setStatusLocked("connecting", "");
                    cv_.notify_all();
                }
                return true;
            }
            if (!id.empty()) {
                auto it = devices_.find(id);
                if (it != devices_.end() && it->second.rendererLocation.empty()) return false;   // nem vezérelhető
            }
            ++gen_;
            cmds_.clear();
            if (wasStreamer) {
                Cmd d;
                d.kind = Cmd::Disconnect;
                d.gen = gen_;
                d.value = 1.0;
                cmds_.push_back(d);
            }
            State fresh;
            fresh.id = id;
            if (!id.empty()) {
                auto it = devices_.find(id);
                fresh.name = it != devices_.end() ? it->second.name : std::string();
                fresh.status = "connecting";
                pushLocked(Cmd::Connect);
            }
            s_ = fresh;
            skip_.count = skipRun_ = 0;   // az új célnál még nem volt átugrás (a seq tovább nő)
            transferPos_ = idx >= 0 ? pos : -1.0;
            active_ = !id.empty();
            bumpLocked();
        }
        cv_.notify_all();
        logLine(id.empty() ? "Cél: ez a gép." : "Cél: streamer " + id + ".");
        if (id.empty()) {
            queue_.setOutput(nullptr);
            return true;
        }
        if (!wasStreamer && idx >= 0) local_.stop();   // a sor tétele ezentúl a streameren szól
        queue_.setOutput(this);
        if (idx >= 0) queue_.jump(static_cast<size_t>(idx));   // -> open() a transferPos_-szal
        return true;
    }

    /** A "streamer_target" üzenet (ws-protokoll.md 5.2). */
    std::string targetJson() const {
        std::lock_guard<std::mutex> lk(m_);
        auto str = [](const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; };
        char num[96];
        const double pos = positionLocked();
        std::snprintf(num, sizeof(num), ",\"posSec\":%.3f,\"durSec\":%.3f", pos, s_.dur > 0 ? s_.dur : 0.0);
        std::string j = "{\"type\":\"streamer_target\",\"id\":" + str(s_.id) + ",\"name\":" + str(s_.name) +
                        ",\"mode\":\"file\",\"status\":" + str(s_.status);
        if (!s_.error.empty()) j += ",\"error\":" + str(s_.error);
        j += std::string(",\"canSeek\":") + (s_.capsReady && s_.caps.seek && s_.dur > 0 ? "true" : "false");
        j += std::string(",\"gapless\":") + (s_.capsReady && s_.caps.next && !s_.gaplessBroken ? "true" : "false");
        if (s_.volume >= 0) {
            char v[32];
            std::snprintf(v, sizeof(v), ",\"volume\":%.2f", s_.volume / 100.0);
            j += v;
        }
        if (s_.muted >= 0) j += std::string(",\"muted\":") + (s_.muted ? "true" : "false");   // ismeretlennél nincs mező
        j += std::string(",\"fixedVolume\":") + (s_.fixedVolume ? "true" : "false");
        j += num;
        if (!s_.id.empty() && skip_.count > 0)
            j += ",\"skipped\":{\"seq\":" + std::to_string(skip_.seq) + ",\"count\":" + std::to_string(skip_.count) +
                 ",\"reason\":" + str(skip_.reason) + ",\"title\":" + str(skip_.title) + "}";
        return j + "}";
    }

    /** Minden látható változáskor nő (a híd ebből tudja, mikor küldjön streamer_target-et). */
    uint64_t version() const { return version_.load(); }
    /** Streamer a cél (a sor, a media parancsok és a hangerő a streamerre mennek). */
    bool active() const { return active_.load(); }

    /** "set_volume" streamer-célnál (level 0–1, < 0: nem változik; mute 0 / 1, < 0: nem változik). false: nem a mi dolgunk. */
    bool setVolume(double level, int mute) {
        if (!active_.load()) return false;
        std::lock_guard<std::mutex> lk(m_);
        if (s_.fixedVolume) return true;   // fix hangerejű streamer: a csúszka nem hat (a felület "fixedVolume"-ot lát)
        Cmd c;
        c.kind = Cmd::Volume;
        c.gen = gen_;
        c.value = level;
        c.mute = mute;
        cmds_.push_back(c);
        if (level >= 0) s_.volume = static_cast<int>(std::lround(std::clamp(level, 0.0, 1.0) * 100.0));
        // a némítás csak a streamer nyugtája után változik (a munkaszálon): a "muted" a megerősített állapot
        bumpLocked();
        cv_.notify_all();
        return true;
    }

    /** "media" parancs streamer-célnál (a sor dönti el: next / previous a soré). false: nem a mi dolgunk. */
    bool mediaCommand(const std::string& action, double value) {
        if (!active_.load()) return false;
        queue_.command(action, value);
        return true;
    }

    /**
     * A legutóbbi felderítés eszközei (a "discover_streamers" munkaszálán hívódik, nem a híd szálán). A még ismeretlen
     * rendererek formátumait (GetProtocolInfo, 5.3) itt kérdezzük le, párhuzamosan és rövid időkorláttal: így a
     * "streamers" lista "sink" mezője már a kiválasztás előtt megvan. Sikertelen lekérdezést 10 percig nem ismétlünk.
     */
    void devicesFound(const std::vector<streamer::Device>& devs) {
        const auto now = std::chrono::steady_clock::now();
        std::vector<streamer::Device> probe;
        {
            std::lock_guard<std::mutex> lk(m_);
            for (const auto& d : devs) {
                if (d.id.empty()) continue;
                if (devices_.size() >= 256 && !devices_.count(d.id)) continue;
                devices_[d.id] = d;
                if (d.rendererLocation.empty() || sinks_.count(d.id) || probe.size() >= kMaxProbes) continue;
                auto it = probedAt_.find(d.id);
                if (it != probedAt_.end() && now - it->second < std::chrono::minutes(10)) continue;
                if (probedAt_.size() >= 256) probedAt_.clear();
                probedAt_[d.id] = now;
                probe.push_back(d);
            }
        }
        if (probe.empty()) return;
        std::vector<cp::SinkInfo> res(probe.size());
        std::vector<std::thread> ths;
        for (size_t i = 0; i < probe.size(); ++i) {
            try {
                ths.emplace_back([this, &probe, &res, i] {
                    std::unique_ptr<cp::RendererClient> c;
                    if (!cp::connectRenderer(probe[i].rendererLocation, probe[i].ip, c, kProbeTimeoutMs, &cancel_).empty()) return;
                    cp::SinkInfo si;
                    if (c->getProtocolInfo(si).ok()) res[i] = si;
                });
            } catch (...) {
                break;   // nem indult szál: a többit a következő felderítés kérdezi
            }
        }
        for (auto& t : ths) t.join();
        std::lock_guard<std::mutex> lk(m_);
        for (size_t i = 0; i < probe.size(); ++i)
            if (res[i].known) sinks_[probe[i].id] = res[i];
    }

    /** A streamers lista "sink" mezője (ws-protokoll.md 5.3), ha az eszköz képességei már ismertek; különben "". */
    std::string sinkJson(const std::string& id) const {
        std::lock_guard<std::mutex> lk(m_);
        auto it = sinks_.find(id);
        return it == sinks_.end() ? std::string() : cp::sinkCapsJson(it->second);
    }

    /** A „most szól” streamer-célnál (a sor mediaInfo-ja ebből számol). */
    media::Info info() const override {
        std::lock_guard<std::mutex> lk(m_);
        media::Info m;
        if (s_.token == 0) return m;
        m.available = true;
        m.app = "Aqulify";   // a felület ebből tudja, hogy a sor szól (gui_player.js fromQueue); a cél a streamer_target-ben
        m.title = s_.item.title.empty() ? fileStem(s_.path) : s_.item.title;
        m.artist = s_.item.artist;
        m.album = s_.item.album;
        m.duration = s_.dur > 0 ? s_.dur : 0.0;
        m.position = positionLocked();
        m.positionAt = std::chrono::steady_clock::now();
        m.playing = s_.status == "playing";
        m.canPlay = !m.playing;
        m.canPause = m.playing;
        m.canSeek = s_.capsReady && s_.caps.seek && s_.dur > 0;
        m.path = s_.path;
        return m;
    }

    // ------------------------------------------------------------------ QueueOutput (a sorból)

    bool open(const std::string& path, const player::QueueItem& item, uint64_t token, std::string* error) override {
        auto fail = [&](const char* e) {
            if (error) *error = e;
            return false;
        };
        if (!active_.load()) return fail("inactive");
        endedToken_ = 0;
        std::string iso;
        uint32_t trk = 0;
        if (player::splitVirtualPath(path, iso, trk, false)) return fail("format");   // SACD ISO: NINCS MEGVALÓSÍTVA streamerre
        if (cue::isTrackPath(path)) return fail("cue");   // CUE-s lemez egy száma: NINCS MEGVALÓSÍTVA (a nagy fájl egyben igen)
        std::error_code ec;
        if (path.empty() || !std::filesystem::is_regular_file(u8Path(path), ec)) return fail("file");
        const std::string mime = ms::mimeForExt(ms::extOf(path));
        if (mime.empty()) return fail("format");
        std::lock_guard<std::mutex> lk(m_);
        if (s_.capsReady && !cp::sinkAccepts(s_.sink, mime)) return fail("format");   // a streamer nem fogadja
        skipRun_ = 0;   // új indítás: az átugrások új sorozata
        s_.token = token;
        s_.item = item;
        s_.path = path;
        s_.pos = std::max(0.0, transferPos_);
        s_.posAt = std::chrono::steady_clock::now();
        s_.dur = item.duration;
        setStatusLocked("connecting", "");
        Cmd c;
        c.kind = Cmd::Open;
        c.gen = gen_;
        c.token = token;
        c.path = path;
        c.item = item;
        c.value = transferPos_ > 0 ? transferPos_ : 0.0;
        transferPos_ = -1.0;
        cmds_.push_back(std::move(c));
        cv_.notify_all();
        return true;
    }
    void stop() override {
        std::lock_guard<std::mutex> lk(m_);
        if (!active_.load()) return;
        s_.token = 0;
        s_.pos = 0.0;
        setStatusLocked("stopped", "");
        pushLocked(Cmd::Stop);
        cv_.notify_all();
    }
    void seek(double sec) override {
        std::lock_guard<std::mutex> lk(m_);
        if (!active_.load() || s_.token == 0) return;
        s_.pos = std::max(0.0, sec);
        s_.posAt = std::chrono::steady_clock::now();
        Cmd c;
        c.kind = Cmd::Seek;
        c.gen = gen_;
        c.value = std::max(0.0, sec);
        cmds_.push_back(c);
        bumpLocked();
        cv_.notify_all();
    }
    void command(const std::string& action, double value) override {
        if (action == "stop") return stop();
        if (action == "seek") return seek(value);
        std::lock_guard<std::mutex> lk(m_);
        if (!active_.load() || s_.token == 0) return;
        bool play = action == "play";
        if (action == "toggle") play = s_.status != "playing";
        else if (action != "play" && action != "pause") return;
        if (!play && s_.status == "playing") {
            s_.pos = positionLocked();
            s_.posAt = std::chrono::steady_clock::now();
            setStatusLocked("paused", "");
        }
        pushLocked(play ? Cmd::Play : Cmd::Pause);
        cv_.notify_all();
    }
    uint64_t currentToken() const override {
        std::lock_guard<std::mutex> lk(m_);
        return s_.token;
    }
    bool hasTrack() const override { return currentToken() != 0; }
    /** A szám végigszólt, és a sor nem adott következőt (videó következik, vagy a sor vége). */
    bool ended() const override { const uint64_t t = endedToken_.load(); return t != 0 && t == currentToken(); }
    double position() const override {
        std::lock_guard<std::mutex> lk(m_);
        return positionLocked();
    }
    void dropPrefetched() override {
        std::lock_guard<std::mutex> lk(m_);
        if (!active_.load()) return;
        pushLocked(Cmd::Refresh);   // a sor változott: a streamernek megadott következő szám újra
        cv_.notify_all();
    }

    /** A sor ezt ugrotta át, mielőtt az open() sikerült ("format", "file", "cue"; üres: a fájl nem található). */
    void skipped(const player::QueueItem& item, const std::string& error) override {
        std::lock_guard<std::mutex> lk(m_);
        if (active_.load()) noteSkipLocked(item, "", skipReason(error));
    }

    /** Semmi nem indult: a felület az okot akkor is megkapja, ha nincs következő lejátszható szám. */
    void nothingOpened(const player::QueueItem& item, const std::string& error, size_t count) override {
        std::lock_guard<std::mutex> lk(m_);
        if (!active_.load() || error == "inactive") return;
        skipRun_ = static_cast<int>(count) - 1;
        noteSkipLocked(item, "", skipReason(error));
        skipRun_ = 0;
    }

    // ------------------------------------------------------------------ teszthez

    const ms::MediaServer& mediaServer() const { return server_; }
    std::string status() const {
        std::lock_guard<std::mutex> lk(m_);
        return s_.status;
    }
    std::string error() const {
        std::lock_guard<std::mutex> lk(m_);
        return s_.error;
    }
    std::string targetId() const {
        std::lock_guard<std::mutex> lk(m_);
        return s_.id;
    }
    bool capsReady() const {
        std::lock_guard<std::mutex> lk(m_);
        return s_.capsReady;
    }
    cp::SinkInfo sink() const {
        std::lock_guard<std::mutex> lk(m_);
        return s_.sink;
    }

private:
    struct Cmd {
        enum Kind { Connect, Open, Play, Pause, Stop, Seek, Volume, Refresh, Disconnect } kind = Connect;
        uint64_t gen = 0;
        uint64_t token = 0;
        std::string path;
        player::QueueItem item;
        double value = 0.0;
        int mute = -1;
    };

    /** A látható állapot (m_ alatt). */
    struct State {
        std::string id, name, status = "idle", error;
        uint64_t token = 0;                 // a streameren betöltött tétel (0: nincs)
        player::QueueItem item;
        std::string path;
        double pos = 0.0, dur = 0.0;
        std::chrono::steady_clock::time_point posAt{};
        bool capsReady = false;
        cp::Caps caps;
        cp::SinkInfo sink;
        bool gaplessBroken = false;         // a SetNext nem működik: a szám végén SetURI + Play
        bool fixedVolume = false;
        int volume = -1;                    // 0–100; -1: ismeretlen
        int muted = -1;                     // 0 / 1; -1: ismeretlen (nincs sikeres GetMute / SetMute)
        bool noMute = false;                // nincs GetMute: az esemény Mute mezőjét sem vesszük át (nincs mivel állítani)
    };

    /** Az utolsó átugrás (a streamer_target "skipped" mezője, m_ alatt). */
    struct Skip {
        uint64_t seq = 0;            // minden átugrott tételnél nő: a kliens ebből látja, hogy új (célváltáskor sem csökken)
        int count = 0;               // az egymás után átugrott tételek száma; 0: ennél a célnál még nem volt
        std::string reason, title;   // az utolsó átugrott tétel: "format" | "resource" | "file" | "cue", és a címe
    };

    /** A munkaszál kapcsolata (csak a munkaszál írja / olvassa, kivéve a jelzett mezőket). */
    struct Conn {
        bool connected = false;
        std::shared_ptr<cp::RendererClient> client;
        uint32_t ip = 0;
        std::string udn, location, name;
        bool eventsOk = false;
        // újracsatlakozás
        bool reconnecting = false;
        int attempt = 0;
        std::chrono::steady_clock::time_point nextTry{}, windowStart{};
        bool wasPlaying = false;
        double lastPos = 0.0;
        // a szóló tétel
        std::string curUrl, prefix;         // prefix: a mi médiacímeink eleje (/m/<token>/)
        uint64_t curToken = 0;
        int curId = 0, nextId = 0;          // a médiakiszolgálón közzétett sorszámok
        std::string transport;
        std::chrono::steady_clock::time_point quietUntil{};   // eddig a STOPPED nem a szám vége (saját Stop / új szám)
        std::chrono::steady_clock::time_point endedUntil{};   // eddig a STOPPED a szám vége, bár a pozíció már 0
        double pendingSeek = -1.0;
        bool watching = false;              // a letöltést várjuk
        bool noFetch = false;               // "no_fetch" volt, és azóta sem kérte a fájlt
        uint64_t audioAtPlay = 0;
        std::chrono::steady_clock::time_point fetchDeadline{};
        // a következő tétel
        bool nextSent = false;
        uint64_t nextToken = 0;
        std::string nextUrl, nextPath;
        player::QueueItem nextItem;
        int formatSkips = 0;
        // lekérdezés
        std::chrono::steady_clock::time_point nextPoll{};
        bool taken = false;
    };

    // ---- segédek (m_ alatt)

    void bumpLocked() { version_.fetch_add(1); }
    void setStatusLocked(const std::string& st, const std::string& err) {
        if (s_.status == st && s_.error == err) return;
        s_.status = st;
        s_.error = err;
        bumpLocked();
    }
    void pushLocked(Cmd::Kind k) {
        Cmd c;
        c.kind = k;
        c.gen = gen_;
        cmds_.push_back(std::move(c));
    }
    /** Egy tétel kimaradt, a következő szól (vagy a sor véget ért). */
    void noteSkipLocked(const player::QueueItem& item, const std::string& path, const std::string& reason) {
        ++skip_.seq;
        skip_.count = ++skipRun_;
        skip_.reason = reason;
        skip_.title = item.title.empty() ? fileStem(path) : item.title;
        logLine("Átugorva (" + reason + "): " + skip_.title);
        bumpLocked();
    }
    double positionLocked() const {
        double p = s_.pos;
        if (s_.status == "playing" && s_.posAt.time_since_epoch().count() != 0)
            p += std::chrono::duration<double>(std::chrono::steady_clock::now() - s_.posAt).count();
        if (s_.dur > 0 && p > s_.dur) p = s_.dur;
        return p < 0 ? 0.0 : p;
    }

    /** Az átugrás oka a felületnek az open() hibájából ("format", "cue", különben "file"). */
    static const char* skipReason(const std::string& error) {
        return error == "format" ? "format" : error == "cue" ? "cue" : "file";
    }
    static std::filesystem::path u8Path(const std::string& s) {
#if defined(__cpp_char8_t)
        return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
#else
        return std::filesystem::u8path(s);
#endif
    }
    static std::string fileStem(const std::string& path) {
        const size_t slash = path.find_last_of("/\\");
        std::string n = slash == std::string::npos ? path : path.substr(slash + 1);
        const size_t dot = n.rfind('.');
        return dot == std::string::npos || dot == 0 ? n : n.substr(0, dot);
    }

    void logLine(const std::string& s) const {
        if (cfg_.log) cfg_.log(s);
        else std::cout << "[Streamer] " << s << "\n";
    }

    /** A munkaszálon: az állapot írása a zár alatt (csak az aktuális generációnál). */
    template <class F>
    void update(uint64_t gen, F&& f) {
        std::lock_guard<std::mutex> lk(m_);
        if (gen != gen_) return;
        f(s_);
    }
    void setStatus(uint64_t gen, const std::string& st, const std::string& err = "") {
        update(gen, [&](State&) { setStatusLocked(st, err); });
    }
    bool current(uint64_t gen) const {
        std::lock_guard<std::mutex> lk(m_);
        return gen == gen_ && !quit_;
    }

    std::vector<Iface> ifaces() const { return cfg_.customIfaces ? cfg_.ifaces : privateIfaces(); }

    // ------------------------------------------------------------------ a munkaszál

    void loop() {
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            if (cmds_.empty()) {
                if (quitAfterCmds_) break;
                cv_.wait_for(lk, std::chrono::milliseconds(active_.load() ? 200 : 2000));
            }
            if (!cmds_.empty()) {
                Cmd c = std::move(cmds_.front());
                cmds_.pop_front();
                const bool stale = c.gen != gen_ && c.kind != Cmd::Disconnect;
                const uint64_t gen = gen_;
                lk.unlock();
                if (!stale) handle(c, gen);
                lk.lock();
                continue;
            }
            const uint64_t gen = gen_;
            lk.unlock();
            tick(gen);
            lk.lock();
        }
        quit_ = true;
        lk.unlock();
        teardown(false);
    }

    void handle(const Cmd& c, uint64_t gen) {
        switch (c.kind) {
        case Cmd::Disconnect: teardown(c.value > 0.5); break;
        case Cmd::Connect: connect(gen); break;
        case Cmd::Open:
            if (!conn_.connected && !connect(gen)) {
                update(gen, [&](State& s) { if (s.token == c.token) s.token = 0; });
                return;
            }
            doOpen(gen, c.token, c.path, c.item, c.value);
            break;
        case Cmd::Play: doSimple(gen, "play"); break;
        case Cmd::Pause: doSimple(gen, "pause"); break;
        case Cmd::Stop: doSimple(gen, "stop"); break;
        case Cmd::Seek:
            if (conn_.connected && !conn_.taken) {
                const cp::Result r = conn_.client->seek(c.value);
                if (!r.ok() && isNetworkError(r.err)) startReconnect(gen);
            }
            break;
        case Cmd::Volume:
            if (conn_.connected) {
                cp::Result r;
                if (c.value >= 0) r = conn_.client->setVolume(static_cast<int>(std::lround(std::clamp(c.value, 0.0, 1.0) * 100.0)));
                if (r.ok() && c.mute >= 0) {
                    r = conn_.client->setMute(c.mute != 0);
                    if (r.ok()) update(gen, [&](State& s) { s.muted = c.mute != 0 ? 1 : 0; bumpLocked(); });
                }
                if (r.err == "unsupported" || (r.err == "upnp" && (r.upnp == 401 || r.upnp == 602)))
                    update(gen, [&](State& s) { s.fixedVolume = true; bumpLocked(); });
                else if (!r.ok() && isNetworkError(r.err)) startReconnect(gen);
            }
            break;
        case Cmd::Refresh:
            conn_.nextSent = false;   // a következő tétel újra (a tick küldi)
            break;
        }
    }

    // ---- kapcsolódás

    /** Az eszköz megkeresése: a felderítés gyorsítótárából, különben SSDP-kereséssel (id vagy UDN szerint). */
    bool resolve(const std::string& id, const std::string& udn, streamer::Device& out) {
        if (!id.empty()) {
            std::lock_guard<std::mutex> lk(m_);
            auto it = devices_.find(id);
            if (it != devices_.end() && !it->second.rendererLocation.empty()) {
                out = it->second;
                return true;
            }
        }
        const auto ifs = ifaces();
        std::vector<std::string> sts;
        if (!udn.empty()) sts.push_back(udn);   // célzott keresés (UDA 1.1, 1.3.2: ST: uuid:…)
        sts.push_back("urn:schemas-upnp-org:device:MediaRenderer:1");
        streamer::Findings f;
        f.ssdp = streamer::fetchDescriptions(streamer::ssdpSearch(ifs, cfg_.searchMs, &cancel_, &sts));
        std::set<std::string> self;
        if (cfg_.selfUdn) self.insert(cfg_.selfUdn());
        const auto devs = streamer::mergeFindings(f, self);
        for (const auto& d : devs) {
            if (d.rendererLocation.empty()) continue;
            if ((!udn.empty() && d.udn == udn) || (udn.empty() && d.id == id)) {
                out = d;
                std::lock_guard<std::mutex> lk(m_);
                devices_[d.id] = d;
                return true;
            }
        }
        return false;
    }

    /** A teljes kapcsolódás (kiválasztás, illetve a hiba után a felhasználó lejátszás-gombja). */
    bool connect(uint64_t gen) {
        teardown(false);
        std::string id;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (gen != gen_) return false;
            id = s_.id;
            setStatusLocked("connecting", "");
        }
        if (id.empty()) return false;
        streamer::Device dev;
        if (!resolve(id, "", dev)) {
            setStatus(gen, "error", "not_found");
            logLine("A streamer nem található (" + id + ").");
            return false;
        }
        std::unique_ptr<cp::RendererClient> c;
        std::string e;
        for (int a = 0; a <= cfg_.retries; ++a) {
            if (!current(gen)) return false;
            e = cp::connectRenderer(dev.rendererLocation, dev.ip, c, cfg_.requestTimeoutMs, &cancel_);
            if (e.empty() || e.rfind("fetch:", 0) != 0) break;
            if (a < cfg_.retries) sleepFor(gen, cfg_.retryBaseMs << a);
        }
        if (!e.empty() && e.rfind("fetch:", 0) == 0 && !dev.udn.empty()) {
            // a felderítés óta a streamer máshová került (új port vagy DHCP után új cím): célzott keresés az UDN-re
            streamer::Device moved;
            if (current(gen) && resolve("", dev.udn, moved)) {
                e = cp::connectRenderer(moved.rendererLocation, moved.ip, c, cfg_.requestTimeoutMs, &cancel_);
                if (e.empty()) {
                    dev = moved;
                    update(gen, [&](State& s) {
                        s.id = moved.id;   // az új cím szerinti azonosító, mint a "streamers" listában
                        bumpLocked();
                    });
                }
            }
        }
        if (!e.empty()) {
            setStatus(gen, "error", e.rfind("fetch:", 0) == 0 ? "unreachable" : "not_renderer");
            logLine("A streamer nem vezérelhető: " + e);
            return false;
        }
        conn_ = Conn{};
        conn_.ip = dev.ip;
        conn_.udn = dev.udn;
        conn_.location = dev.rendererLocation;
        conn_.name = dev.name.empty() ? c->info().friendlyName : dev.name;
        conn_.client = std::shared_ptr<cp::RendererClient>(std::move(c));
        if (!startServer(gen)) return false;
        update(gen, [&](State& s) {
            if (s.name.empty()) s.name = conn_.name;
            bumpLocked();
        });
        startCaps(gen, id);
        subscribe(gen);
        conn_.connected = true;
        // a kezdő állapot: hangerő, és hogy más vezérli-e
        readVolume(gen);
        cp::TransportInfo ti;
        cp::PositionInfo pi;
        const cp::Result r1 = conn_.client->getTransportInfo(ti);
        if (r1.ok()) conn_.client->getPositionInfo(pi);
        // a korábbi munkamenetünk címe (más token, pl. újraindulás után) nem idegen: az csak a régi, megszűnt szám
        const bool foreign = r1.ok() && !pi.uri.empty() && !ownServerUri(pi.uri) &&
                             (ti.state == "PLAYING" || ti.state == "PAUSED_PLAYBACK");
        update(gen, [&](State& s) {
            if (s.token != 0) return;   // közben megnyitottak egy tételt
            if (foreign) {
                conn_.taken = true;
                setStatusLocked("taken", "");
            } else {
                setStatusLocked("idle", "");
            }
        });
        conn_.nextPoll = std::chrono::steady_clock::now();
        logLine("Kapcsolódva: " + conn_.name + " (" + v4Text(conn_.ip) + ")" + (conn_.eventsOk ? "" : ", események nélkül"));
        return true;
    }

    bool startServer(uint64_t gen) {
        const auto ifs = ifaces();
        const Iface* f = ifaceFor(ifs, conn_.ip);
        const uint32_t bind = f ? f->ip : 0;
        if (!bind) {
            setStatus(gen, "error", "no_route");
            return false;
        }
        if (server_.running() && server_.bindIp() == bind) {
            server_.setPeer(conn_.ip);
            return true;
        }
        ms::MediaServer::Config sc;
        sc.bindIp = bind;
        sc.peer = conn_.ip;
        sc.port = cfg_.mediaPort;
        sc.log = [this](const std::string& s) { logLine("Médiakiszolgáló: " + s); };
        std::string err;
        if (!server_.start(sc, err)) {
            setStatus(gen, "error", err == "port" ? "port_busy" : "server");
            logLine("A médiakiszolgáló nem indult (" + err + ", port " + std::to_string(cfg_.mediaPort) + ").");
            return false;
        }
        return true;
    }

    /** Az SCPD-k és a GetProtocolInfo a háttérben: a kiválasztást és a lejátszást nem tartják fel. */
    void startCaps(uint64_t gen, const std::string& id) {
        joinCaps();
        std::shared_ptr<cp::RendererClient> c = conn_.client;
        capsTh_ = std::thread([this, c, gen, id] {
            c->loadScpd();
            cp::SinkInfo si;
            const cp::Result r = c->getProtocolInfo(si);
            if (!r.ok()) si = cp::SinkInfo{};   // hiba, időtúllépés, nincs ConnectionManager: ismeretlen (96 kHz az alap)
            const cp::Caps caps = c->caps();
            const bool rcs = c->info().svc[cp::kRcs].present;
            std::lock_guard<std::mutex> lk(m_);
            if (gen != gen_) return;
            s_.capsReady = true;
            s_.caps = caps;
            s_.sink = si;
            if (!rcs || (caps.rcsKnown && !caps.volume)) s_.fixedVolume = true;
            if (si.known) {
                sinks_[id] = si;
                if (!s_.id.empty()) sinks_[s_.id] = si;
            }
            bumpLocked();
            cv_.notify_all();
        });
    }
    void joinCaps() {
        if (capsTh_.joinable()) capsTh_.join();
    }

    void subscribe(uint64_t gen) {
        auto sub = std::make_shared<cp::EventSubscriber>(
            conn_.client->info(), [this, gen](int svc, const std::map<std::string, std::string>& vars, bool resync) {
                onEvent(gen, svc, vars, resync);
            });
        {
            std::lock_guard<std::mutex> lk(subM_);
            sub_ = sub;
        }
        const cp::Result a = sub->subscribe(cp::kAvt, server_.eventUrl("avt"));
        if (conn_.client->info().svc[cp::kRcs].present) sub->subscribe(cp::kRcs, server_.eventUrl("rcs"));
        conn_.eventsOk = a.ok();
        if (!a.ok()) logLine("Az eseményekre nem sikerült feliratkozni (" + a.err + " " + std::to_string(a.upnp) + "): lekérdezés 1 s-onként.");
    }
    void unsubscribe() {
        std::shared_ptr<cp::EventSubscriber> s;
        {
            std::lock_guard<std::mutex> lk(subM_);
            s.swap(sub_);
        }
        if (s) s->stop();
    }

    void readVolume(uint64_t gen) {
        if (!conn_.client->info().svc[cp::kRcs].present) {
            update(gen, [&](State& s) { s.fixedVolume = true; bumpLocked(); });
            return;
        }
        int v = -1;
        bool mu = false, muKnown = false, noMute = false;
        const cp::Result r = conn_.client->getVolume(v);
        if (r.ok()) {
            const cp::Result rm = conn_.client->getMute(mu);
            muKnown = rm.ok();
            noMute = rm.err == "unsupported" || (rm.err == "upnp" && (rm.upnp == 401 || rm.upnp == 602));
        }
        update(gen, [&](State& s) {
            s.noMute = noMute;
            if (r.ok()) {
                s.volume = std::clamp(v, 0, 100);
                s.muted = muKnown ? (mu ? 1 : 0) : -1;
            } else if (r.err == "unsupported" || (r.err == "upnp" && (r.upnp == 401 || r.upnp == 602))) {
                s.fixedVolume = true;
            }
            bumpLocked();
        });
    }

    /** Bontás: a streamer leállítása (ha a miénket játssza), leiratkozás, a médiakiszolgáló leáll. */
    void teardown(bool stopRenderer) {
        if (conn_.client) {
            if (stopRenderer && conn_.connected && !conn_.taken && conn_.curToken != 0) conn_.client->stop();
            unsubscribe();
            conn_.client->cancel();
        } else {
            unsubscribe();
        }
        joinCaps();
        server_.stop();
        conn_ = Conn{};
    }

    /** Várakozás a munkaszálon (megszakad, ha új kiválasztás jön vagy leállunk). */
    void sleepFor(uint64_t gen, int ms) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait_for(lk, std::chrono::milliseconds(ms), [&] { return gen != gen_ || quitAfterCmds_; });
    }

    // ---- lejátszás

    /** A tétel közzététele és a DIDL-Lite; false: a fájl nem tehető közzé. */
    bool publish(const std::string& path, const player::QueueItem& item, std::string& url, std::string& didl, std::string& mime,
                 int& idOut) {
        idOut = 0;
        ms::MediaServer::Item it;
        it.path = path;
        std::string err;
        auto dec = player::openDecoder(path, &err, true);
        if (dec && !dec->tags().art.empty() && dec->tags().art.size() <= ms::kMaxCoverBytes &&
            (dec->tags().artMime == "image/jpeg" || dec->tags().artMime == "image/png")) {
            it.coverData = dec->tags().art;
            it.coverMime = dec->tags().artMime;
        } else {
            std::string cm, cb;
            if (library::folderCover(path, cm, cb) && cb.size() <= ms::kMaxCoverBytes) {
                it.coverData = std::move(cb);
                it.coverMime = cm;
            }
        }
        int id = server_.publish(it, &err);
        if (!id && err == "cover") {   // a borító hibás: nélküle
            it.coverData.clear();
            it.coverMime.clear();
            id = server_.publish(it, &err);
        }
        if (!id) {
            logLine("A fájl nem tehető közzé (" + err + ").");
            return false;
        }
        idOut = id;
        url = server_.mediaUrl(id);
        mime = server_.mimeOf(id);
        cp::DidlTrack t;
        t.id = "aq-" + std::to_string(id);
        t.title = !item.title.empty() ? item.title : (dec && !dec->tags().title.empty() ? dec->tags().title : fileStem(path));
        t.artist = !item.artist.empty() ? item.artist : (dec ? dec->tags().artist : std::string());
        t.album = !item.album.empty() ? item.album : (dec ? dec->tags().album : std::string());
        t.artUri = server_.coverUrl(id);
        t.url = url;
        t.protocolInfo = cp::protocolInfoFor(mime, ms::kDlnaAudioFeatures);
        t.duration = item.duration;
        if (dec) {
            if (t.duration <= 0 && dec->sampleRate() > 0 && dec->totalFrames() > 0)
                t.duration = static_cast<double>(dec->totalFrames()) / dec->sampleRate();
            if (dec->dsdSampleRate() == 0) {
                t.sampleRate = dec->sampleRate();
                t.bitsPerSample = dec->bitsPerSample();
            }
            t.channels = dec->channels();
        }
        std::error_code ec;
        t.size = std::filesystem::file_size(u8Path(path), ec);
        if (ec) t.size = 0;
        didl = cp::buildDidl(t);
        const size_t slash = url.rfind('/');
        conn_.prefix = slash == std::string::npos ? url : url.substr(0, slash + 1);
        return true;
    }

    /** SetAVTransportURI + Play; startPos > 0: a lejátszás indulása után oda tekerünk (átvételkor). */
    void doOpen(uint64_t gen, uint64_t token, const std::string& path, const player::QueueItem& item, double startPos) {
        if (!current(gen)) return;
        conn_.taken = false;
        conn_.nextSent = false;
        conn_.nextToken = 0;
        conn_.nextUrl.clear();
        conn_.noFetch = false;
        server_.clear();   // a régi szám és a régi következő (a kiszolgáló legfeljebb 4 tételt tart)
        conn_.curId = conn_.nextId = 0;
        std::string url, didl, mime;
        int id = 0;
        if (!publish(path, item, url, didl, mime, id)) {
            if (!skipFrom(gen, token, path, item, "file", false)) openFailed(gen, "file");
            return;
        }
        conn_.audioAtPlay = server_.stats().audio;   // a SetURI előtt: van streamer, amely már erre letölt
        cp::Result r = conn_.client->setAVTransportURI(url, didl);
        if (r.err == "upnp" && r.upnp == 701) {      // most nem lehet (pl. szól): Stop, és még egyszer
            conn_.client->stop();
            r = conn_.client->setAVTransportURI(url, didl);
        }
        if (r.ok()) r = conn_.client->play();
        if (!r.ok()) {
            if (isNetworkError(r.err)) {
                conn_.curToken = token;
                conn_.curUrl = url;
                conn_.wasPlaying = true;
                conn_.lastPos = startPos;
                startReconnect(gen);
                return;
            }
            const std::string code = r.err == "upnp" ? errorForUpnp(r.upnp) : "renderer";
            logLine("A streamer nem játssza le (" + r.err + " " + std::to_string(r.upnp) + "): " + code);
            const bool skippable = code == "format" || code == "resource";
            if (!skippable || !skipFrom(gen, token, path, item, code, false)) openFailed(gen, code);
            return;
        }
        conn_.curToken = token;
        conn_.curUrl = url;
        conn_.curId = id;
        conn_.transport.clear();
        conn_.pendingSeek = startPos > 0.5 ? startPos : -1.0;
        conn_.watching = true;
        conn_.fetchDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.fetchTimeoutMs);
        // a Play utáni átmeneti STOPPED nem a szám vége; rövid számnál (pl. 3 s) a valódi vége ne essen bele: legfeljebb
        // a hossz fele
        int quietMs = 4000;
        if (item.duration > 0) quietMs = std::min(quietMs, std::max(500, static_cast<int>(item.duration * 500.0)));
        conn_.quietUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(quietMs);
        conn_.endedUntil = {};
        conn_.nextPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        update(gen, [&](State& s) {
            if (s.token == 0 || s.token == token) {
                s.token = token;
                s.path = path;
                s.item = item;
                if (s.dur <= 0) s.dur = item.duration;
            }
        });
    }

    /** A tétel nem indult el, és nincs mire továbblépni. A streameren az előző szám még szólhat: leállítjuk, különben a
     *  „szól” jelzése eltüntetné a hibát (a fájlját a doOpen már visszavonta). */
    void openFailed(uint64_t gen, const std::string& code) {
        setStatus(gen, "error", code);
        if (conn_.curToken == 0) return;
        conn_.curToken = 0;
        conn_.watching = false;
        conn_.client->stop();
    }

    /** A médiakiszolgálónk címe (bármely tokennel): http://<bind>:<port>/m/ vagy /c/. */
    bool ownServerUri(const std::string& uri) const {
        if (!server_.running()) return false;
        const std::string base = "http://" + v4Text(server_.bindIp()) + ":" + std::to_string(server_.port()) + "/";
        return uri.rfind(base + "m/", 0) == 0 || uri.rfind(base + "c/", 0) == 0;
    }

    /**
     * A nem lejátszható tétel (token, reason: "format" | "resource" | "file" | "cue") átugrása: a következő lejátszható indul, a
     * kimaradtak a "skipped" mezőbe kerülnek. false: nincs ilyen, a streameren nem indult semmi (az állapotot a hívó
     * írja); a kimaradtakat ekkor csak noteAtEnd mellett jelezzük (különben a hívó hibája szól róluk).
     */
    bool skipFrom(uint64_t gen, uint64_t token, const std::string& skipPath, const player::QueueItem& skipItem,
                  const std::string& reason, bool noteAtEnd) {
        struct Missed {
            player::QueueItem item;
            std::string path, reason;
        };
        std::vector<Missed> missed{ { skipItem, skipPath, reason } };
        std::string path;
        uint64_t nt = 0;
        player::QueueItem item;
        bool found = false;
        if (++conn_.formatSkips <= kMaxFormatSkips) {
            for (int guard = 0; guard < kMaxFormatSkips; ++guard) {
                if (queue_.nextAfter(token, path, nt, &item) != 1 || nt == token) break;
                found = !path.empty() && preCheck(path);
                if (found) break;
                missed.push_back({ item, path, path.empty() ? "file" : cue::isTrackPath(path) ? "cue" : "format" });   // nem található / nem fogadott: tovább
                token = nt;
            }
        }
        if (found || noteAtEnd)
            update(gen, [&](State&) {
                for (const auto& x : missed) noteSkipLocked(x.item, x.path, x.reason);
            });
        if (!found) {
            update(gen, [&](State& s) { s.token = 0; bumpLocked(); });
            return false;
        }
        update(gen, [&](State& s) {
            s.token = nt;
            s.item = item;
            s.path = path;
            s.pos = 0;
            s.dur = item.duration;
            s.posAt = std::chrono::steady_clock::now();
            bumpLocked();
        });
        doOpen(gen, nt, path, item, 0.0);
        return true;
    }

    /** A fájl mehet-e a streamerre (a sor előzetes szűrője, open() szerint). */
    bool preCheck(const std::string& path) const {
        std::string iso;
        uint32_t trk = 0;
        if (player::splitVirtualPath(path, iso, trk, false) || cue::isTrackPath(path)) return false;
        const std::string mime = ms::mimeForExt(ms::extOf(path));
        if (mime.empty()) return false;
        std::lock_guard<std::mutex> lk(m_);
        return !s_.capsReady || cp::sinkAccepts(s_.sink, mime);
    }

    void doSimple(uint64_t gen, const std::string& what) {
        if (!conn_.connected) return;
        if (what != "stop" && conn_.taken) return;   // más vezérli: nem harcolunk (a "play" a sorból új tételt nyit)
        cp::Result r;
        if (what == "play") r = conn_.client->play();
        else if (what == "pause") r = conn_.client->pause();
        else {
            conn_.quietUntil = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            if (!conn_.taken) r = conn_.client->stop();
            conn_.curToken = 0;
            conn_.watching = false;
            conn_.nextSent = false;
        }
        if (!r.ok()) {
            if (isNetworkError(r.err)) startReconnect(gen);
            else if (r.err == "upnp" && r.upnp == 701 && what == "play") {
                // a Play nem lehetséges (pl. leállt, és a streamer elfelejtette az URI-t): a tétel újra
                std::string path;
                player::QueueItem item;
                uint64_t token = 0;
                {
                    std::lock_guard<std::mutex> lk(m_);
                    path = s_.path;
                    item = s_.item;
                    token = s_.token;
                }
                if (token) doOpen(gen, token, path, item, 0.0);
            }
        }
        conn_.nextPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    }

    // ---- események és lekérdezés

    void onEvent(uint64_t gen, int svc, const std::map<std::string, std::string>& vars, bool resync) {
        std::lock_guard<std::mutex> lk(m_);
        if (gen != gen_) return;
        for (const auto& kv : vars) {
            if (svc == cp::kRcs && kv.first == "Volume") {
                const std::string& v = kv.second;
                if (!v.empty() && v.size() <= 5 && v.find_first_not_of("0123456789") == std::string::npos) {
                    s_.volume = std::clamp(std::stoi(v), 0, 100);
                    bumpLocked();
                }
            } else if (svc == cp::kRcs && kv.first == "Mute" && !s_.noMute) {
                s_.muted = kv.second == "1" || kv.second == "true" ? 1 : 0;
                bumpLocked();
            } else if (svc == cp::kAvt) {
                evAvt_[kv.first] = kv.second;
            }
        }
        if (svc == cp::kAvt) evDirty_ = true;
        if (resync) evResync_ = true;
        cv_.notify_all();
    }

    void tick(uint64_t gen) {
        if (!conn_.connected && !conn_.reconnecting) return;
        const auto now = std::chrono::steady_clock::now();
        if (conn_.reconnecting) {
            if (now >= conn_.nextTry) reconnectStep(gen);
            return;
        }
        // GENA-események
        std::map<std::string, std::string> ev;
        bool resync = false;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (evDirty_) {
                ev = evAvt_;
                evDirty_ = false;
            }
            resync = evResync_;
            evResync_ = false;
        }
        if (!ev.empty()) {
            auto get = [&](const char* k) {
                auto it = ev.find(k);
                return it == ev.end() ? std::string() : it->second;
            };
            std::string uri = get("AVTransportURI");
            const std::string cur = get("CurrentTrackURI");
            if (!cur.empty() && (cur == conn_.nextUrl || uri.empty())) uri = cur;
            onTransport(gen, get("TransportState"), uri, -1.0, -1.0);
        }
        if (resync) conn_.nextPoll = now;
        // a letöltés figyelése
        if (conn_.watching) {
            if (server_.stats().audio > conn_.audioAtPlay) {
                conn_.watching = false;
            } else if (now >= conn_.fetchDeadline) {
                conn_.watching = false;
                conn_.noFetch = true;
                const auto st = server_.stats();
                logLine("A streamer " + std::to_string(cfg_.fetchTimeoutMs / 1000) + " s alatt sem kérte a fájlt (elutasított kapcsolat: " +
                        std::to_string(st.rejectedPeer) + ").");
                setStatus(gen, "error", "no_fetch");
            }
        }
        // a következő tétel előre (szünetmentes váltás)
        if (!conn_.taken && !conn_.nextSent && conn_.curToken != 0 && conn_.transport == "PLAYING") sendNext(gen);
        if (conn_.pendingSeek >= 0 && conn_.transport == "PLAYING") {
            const double p = conn_.pendingSeek;
            conn_.pendingSeek = -1.0;
            bool can = true;
            {
                std::lock_guard<std::mutex> lk(m_);
                can = !s_.capsReady || s_.caps.seek;
            }
            if (can) conn_.client->seek(p);
        }
        // lekérdezés
        if (now >= conn_.nextPoll) poll(gen);
    }

    void poll(uint64_t gen) {
        std::string st;
        {
            std::lock_guard<std::mutex> lk(m_);
            st = s_.status;
        }
        const bool busy = !conn_.taken && (st == "playing" || st == "connecting" || st == "paused");
        conn_.nextPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(busy ? cfg_.pollMs : cfg_.idlePollMs);
        cp::PositionInfo pi;
        cp::Result r = conn_.client->getPositionInfo(pi);
        if (!r.ok()) {
            if (isNetworkError(r.err)) startReconnect(gen);
            return;
        }
        std::string ts;
        // indulás közben mindig kérdezünk: ha a „PLAYING” eseménye elveszett, különben "connecting"-ben ragadna
        if (!conn_.eventsOk || conn_.transport.empty() || !busy || st == "connecting") {
            cp::TransportInfo ti;
            r = conn_.client->getTransportInfo(ti);
            if (!r.ok()) {
                if (isNetworkError(r.err)) startReconnect(gen);
                return;
            }
            ts = ti.state;
        }
        onTransport(gen, ts, pi.uri, pi.relSec, pi.durSec);
    }

    /**
     * Az állapot feldolgozása (eseményből vagy lekérdezésből): átvétel, szünetmentes továbblépés, a szám vége (a
     * tartalék út), az állapot és a pozíció. ts / uri üres: nem ismert; rel / dur < 0: nem ismert.
     */
    void onTransport(uint64_t gen, const std::string& ts, const std::string& uri, double rel, double dur) {
        if (!current(gen)) return;
        const auto now = std::chrono::steady_clock::now();
        // más küldött zenét a streamerre: nem harcolunk vele
        if (!uri.empty() && !conn_.prefix.empty() && uri.rfind(conn_.prefix, 0) != 0 && !ownServerUri(uri) && !conn_.taken &&
            conn_.curToken != 0) {
            conn_.taken = true;
            conn_.curToken = 0;
            conn_.watching = false;
            logLine("Másik alkalmazás vezérli a streamert: nem küldünk újra.");
            update(gen, [&](State& s) {
                s.token = 0;
                setStatusLocked("taken", "");
            });
            return;
        }
        if (conn_.taken) return;
        // szünetmentes továbblépés: a streamer a SetNext-tel megadott számra lépett
        if (!uri.empty() && conn_.nextToken != 0 && uri == conn_.nextUrl && uri != conn_.curUrl) {
            if (conn_.curId) server_.unpublish(conn_.curId);   // az előző szám (a streamer már a következőt tölti)
            conn_.curId = conn_.nextId;
            conn_.nextId = 0;
            conn_.curToken = conn_.nextToken;
            conn_.curUrl = conn_.nextUrl;
            conn_.nextToken = 0;
            conn_.nextUrl.clear();
            conn_.nextSent = false;
            conn_.endedUntil = {};
            const player::QueueItem it = conn_.nextItem;
            const std::string p = conn_.nextPath;
            update(gen, [&](State& s) {
                s.token = conn_.curToken;
                s.item = it;
                s.path = p;
                s.pos = 0;
                s.dur = it.duration;
                s.posAt = now;
                bumpLocked();
            });
            if (rel >= 0) rel = std::min(rel, 1.0);
        }
        if (!ts.empty()) {
            const std::string prev = conn_.transport;
            conn_.transport = ts;
            if (ts == "PLAYING") {
                conn_.formatSkips = 0;
                update(gen, [&](State&) { skipRun_ = 0; });
            }
            // a szám vége a tartalék úton (nincs vagy nem működik a SetNext): STOPPED a hossz közelében
            if ((ts == "STOPPED" || ts == "NO_MEDIA_PRESENT") && prev == "PLAYING" && conn_.curToken != 0 && now >= conn_.quietUntil) {
                double d = 0.0, lp = 0.0;
                {
                    std::lock_guard<std::mutex> lk(m_);
                    d = s_.dur;
                    lp = positionLocked();
                }
                if (d <= 0 || lp >= d - cfg_.endSlackSec || now < conn_.endedUntil) {
                    advanceAfterEnd(gen);
                    return;
                }
            }
            const std::string mapped = statusForTransport(ts);
            if (!mapped.empty() && conn_.curToken != 0) {
                // van streamer, amely fájlkérés nélkül is PLAYING-et mond: az nem törli a "no_fetch"-et
                if (conn_.noFetch && server_.stats().audio > conn_.audioAtPlay) conn_.noFetch = false;   // mégis kéri
                update(gen, [&](State& s) {
                    if (conn_.noFetch && mapped == "playing") {
                        setStatusLocked("error", "no_fetch");
                        return;
                    }
                    if (s.status == "error" && mapped != "playing") return;   // a hiba látszik, amíg nem szól
                    if (mapped == "connecting" && s.status != "connecting") return;
                    setStatusLocked(mapped, "");
                });
            } else if (!mapped.empty() && conn_.curToken == 0) {
                update(gen, [&](State& s) {
                    if (s.token == 0 && s.status != "error" && s.status != "stopped") setStatusLocked(mapped == "stopped" ? "idle" : mapped, "");
                });
            }
        }
        if (rel >= 0 || dur > 0) {
            update(gen, [&](State& s) {
                if (s.token == 0) return;
                if (rel >= 0) {
                    // a szám végén a pozíció már 0, a STOPPED viszont még úton lehet: a vége nem veszhet el
                    if (rel < 1.0 && s.dur > 0 && conn_.transport == "PLAYING" && positionLocked() >= s.dur - cfg_.endSlackSec)
                        conn_.endedUntil = now + std::chrono::seconds(3);
                    s.pos = rel;
                    s.posAt = now;
                    conn_.lastPos = rel;
                }
                if (dur > 0) s.dur = dur;
                bumpLocked();
            });
        }
    }

    /** A szám véget ért, és a streamer nem lépett tovább magától: a sor következő tétele SetURI + Play-jel. */
    void advanceAfterEnd(uint64_t gen) {
        const uint64_t tok = conn_.curToken;
        std::string path;
        uint64_t nt = 0;
        player::QueueItem item;
        const int r = queue_.nextAfter(tok, path, nt, &item);
        const auto ended = [&] {   // a sor vége
            conn_.curToken = 0;
            if (r == 0) endedToken_ = tok;
            update(gen, [&](State& s) {
                s.pos = s.dur;
                setStatusLocked("stopped", "");
            });
        };
        if (r != 1) return ended();
        if (path.empty() || !preCheck(path)) {
            if (!skipFrom(gen, nt, path, item, path.empty() ? "file" : cue::isTrackPath(path) ? "cue" : "format", true)) ended();
            return;
        }
        update(gen, [&](State& s) {
            s.token = nt;
            s.item = item;
            s.path = path;
            s.pos = 0;
            s.dur = item.duration;
            s.posAt = std::chrono::steady_clock::now();
            bumpLocked();
        });
        doOpen(gen, nt, path, item, 0.0);
    }

    /** SetNextAVTransportURI a sor következő tételével (ha a streamer tudja). */
    void sendNext(uint64_t gen) {
        conn_.nextSent = true;
        bool broken = false;
        {
            std::lock_guard<std::mutex> lk(m_);
            broken = s_.gaplessBroken || (s_.capsReady && !s_.caps.next);
        }
        if (broken) return;
        std::string path;
        uint64_t nt = 0;
        player::QueueItem item;
        const int r = queue_.nextAfter(conn_.curToken, path, nt, &item);
        if (r != 1 || path.empty() || !preCheck(path)) {
            if (conn_.nextToken != 0) conn_.client->setNextAVTransportURI("", "");   // a régi következő érvénytelen
            conn_.nextToken = 0;
            conn_.nextUrl.clear();
            return;
        }
        if (conn_.nextId) server_.unpublish(conn_.nextId);   // a régi következő (a sor változott)
        conn_.nextId = 0;
        std::string url, didl, mime;
        int id = 0;
        if (!publish(path, item, url, didl, mime, id)) return;
        const cp::Result res = conn_.client->setNextAVTransportURI(url, didl);
        if (res.ok()) {
            conn_.nextId = id;
            conn_.nextToken = nt;
            conn_.nextUrl = url;
            conn_.nextPath = path;
            conn_.nextItem = item;
            return;
        }
        if (res.err == "unsupported" || (res.err == "upnp" && (res.upnp == 401 || res.upnp == 602))) {
            logLine("A streamer nem tud SetNextAVTransportURI-t: a következő szám a mostani vége után indul.");
            update(gen, [&](State& s) {
                s.gaplessBroken = true;
                bumpLocked();
            });
        } else if (isNetworkError(res.err)) {
            startReconnect(gen);
        }
        conn_.nextToken = 0;
        conn_.nextUrl.clear();
    }

    // ---- újracsatlakozás

    void startReconnect(uint64_t gen) {
        if (conn_.reconnecting || !conn_.connected) return;
        conn_.reconnecting = true;
        conn_.attempt = 0;
        conn_.windowStart = std::chrono::steady_clock::now();
        conn_.nextTry = conn_.windowStart + std::chrono::milliseconds(cfg_.retryBaseMs);
        std::string st;
        double p = 0.0;
        {
            std::lock_guard<std::mutex> lk(m_);
            st = s_.status;
            p = positionLocked();
        }
        if (conn_.curToken != 0) {
            conn_.wasPlaying = conn_.wasPlaying || st == "playing" || st == "connecting";
            conn_.lastPos = p;
        }
        logLine("A streamer nem válaszol: újrapróbálkozás.");
        setStatus(gen, "connecting", "");
    }

    void reconnectStep(uint64_t gen) {
        const auto now = std::chrono::steady_clock::now();
        if (conn_.attempt < cfg_.retries) {
            cp::TransportInfo ti;
            if (conn_.client->getTransportInfo(ti).ok()) {
                recovered(gen, false);
                return;
            }
            ++conn_.attempt;
            conn_.nextTry = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.retryBaseMs << conn_.attempt);
            return;
        }
        // célzott keresés az UDN-re (DHCP után az IP változhat)
        streamer::Device dev;
        if (!conn_.udn.empty() && resolve("", conn_.udn, dev)) {
            std::unique_ptr<cp::RendererClient> c;
            if (cp::connectRenderer(dev.rendererLocation, dev.ip, c, cfg_.requestTimeoutMs, &cancel_).empty()) {
                const bool moved = dev.ip != conn_.ip;
                unsubscribe();
                if (conn_.client) conn_.client->cancel();
                joinCaps();
                conn_.client = std::shared_ptr<cp::RendererClient>(std::move(c));
                conn_.ip = dev.ip;
                conn_.location = dev.rendererLocation;
                logLine("A streamer újra elérhető: " + v4Text(dev.ip) + (moved ? " (új cím)" : ""));
                recovered(gen, true);
                if (moved) {
                    update(gen, [&](State& s) {
                        s.id = dev.id;   // az új cím szerinti azonosító, mint a "streamers" listában
                        bumpLocked();
                    });
                }
                return;
            }
        }
        if (std::chrono::steady_clock::now() - conn_.windowStart >= std::chrono::milliseconds(cfg_.reconnectWindowMs)) {
            logLine("A streamer nem érhető el.");
            conn_.reconnecting = false;
            conn_.connected = false;
            unsubscribe();
            if (conn_.client) conn_.client->cancel();
            joinCaps();
            server_.stop();
            update(gen, [&](State& s) {
                s.token = 0;
                setStatusLocked("error", "unreachable");
            });
            return;
        }
        conn_.nextTry = now + std::chrono::milliseconds(1000);
    }

    /** Újra elérhető: a feliratkozás és a médiakiszolgáló rendben; ha szólt, és a streamer már nem a mi számunkat
     *  játssza, ugyanonnan folytatjuk. */
    void recovered(uint64_t gen, bool fresh) {
        conn_.reconnecting = false;
        std::string id;
        {
            std::lock_guard<std::mutex> lk(m_);
            id = s_.id;
        }
        if (fresh) {
            const std::string oldPrefix = conn_.prefix;
            const uint32_t oldBind = server_.bindIp();
            if (!startServer(gen)) {
                conn_.connected = false;
                return;
            }
            if (server_.bindIp() != oldBind) conn_.prefix.clear();
            startCaps(gen, id);
            subscribe(gen);
            (void)oldPrefix;
        }
        cp::TransportInfo ti;
        cp::PositionInfo pi;
        const bool ok = conn_.client->getTransportInfo(ti).ok() && conn_.client->getPositionInfo(pi).ok();
        const bool ours = ok && !pi.uri.empty() && !conn_.prefix.empty() && pi.uri.rfind(conn_.prefix, 0) == 0 &&
                          (ti.state == "PLAYING" || ti.state == "PAUSED_PLAYBACK" || ti.state == "TRANSITIONING");
        if (ours) {
            conn_.transport = ti.state;
            const std::string st = statusForTransport(ti.state);
            update(gen, [&](State&) { setStatusLocked(st.empty() ? "playing" : st, ""); });
            return;
        }
        if (conn_.wasPlaying && conn_.curToken != 0) {
            std::string path;
            player::QueueItem item;
            {
                std::lock_guard<std::mutex> lk(m_);
                path = s_.path;
                item = s_.item;
            }
            const double p = conn_.lastPos;
            const uint64_t tok = conn_.curToken;
            conn_.wasPlaying = false;
            doOpen(gen, tok, path, item, p);
            return;
        }
        conn_.transport = ti.state;
        const std::string mapped = statusForTransport(ti.state);
        update(gen, [&](State& s) { setStatusLocked(mapped.empty() || s.token == 0 ? "idle" : mapped, ""); });
    }

    std::atomic<uint64_t> endedToken_{ 0 };
    player::PlayQueue& queue_;
    player::FilePlayer& local_;
    const Config cfg_;
    ms::MediaServer server_;

    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Cmd> cmds_;
    uint64_t gen_ = 0;
    bool quitAfterCmds_ = false;
    bool quit_ = false;
    State s_;
    Skip skip_;
    int skipRun_ = 0;   // az utolsó „szól” (vagy új indítás) óta átugrott tételek
    double transferPos_ = -1.0;
    std::map<std::string, streamer::Device> devices_;
    std::map<std::string, cp::SinkInfo> sinks_;
    std::map<std::string, std::chrono::steady_clock::time_point> probedAt_;
    std::map<std::string, std::string> evAvt_;   // az AVTransport utolsó ismert változói (eseményből)
    bool evDirty_ = false, evResync_ = false;
    std::atomic<uint64_t> version_{ 1 };
    std::atomic<bool> active_{ false };
    std::atomic<bool> cancel_{ false };

    std::mutex subM_;
    std::shared_ptr<cp::EventSubscriber> sub_;

    // csak a munkaszál
    Conn conn_;
    std::thread capsTh_;
    std::thread worker_;
};

} // namespace ee_analyzer::upnp::target
