#pragma once
/**
 * @file ws_bridge.hpp
 * @brief Könnyűsúlyú, platformfüggetlen C++ WebSocket híd (RFC 6455) a hangmotor és a webes GUI között.
 *
 * - Alapból csak a 127.0.0.1 címen figyel. A hálózati elérés (távirányító) külön kapcsolható be: ekkor a helyi
 *   hálózatról csak párosított eszköz csatlakozhat (rövid kóddal kapott, hosszú véletlen tokennel).
 * - Egyszerre több kliens (felület, távirányító); az egyik változtatását a többi is megkapja ("sync").
 * - A motor hangjából valódi FFT-spektrumot számol és ~60 FPS-sel küldi ("spectrum" üzenet).
 * - A GUI vezérlőüzeneteit (preamp, modulkapcsolók, EQ sávok) ParamData-vá alakítja.
 *
 * Ugyanez a kód fut Linuxon (PipeWire csomópont) és Windowson (Aqulify.exe).
 */
#include <array>
#include <condition_variable>
#include <map>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <cstring>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "aq_i18n.hpp"
#include "net_compat.hpp"
#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif
#include "sha1_base64.hpp"
#include "spectrum.hpp"
#include "param_block.hpp"
#include "mini_json.hpp"
#include "ir_data.hpp"
#include "ir_curve.hpp"
#include "ee_dsp.hpp"
#include "live_quality.hpp"
#include "change_view.hpp"
#include "compressor_json.hpp"
#include "harmonics_json.hpp"
#include "self_path.hpp"
#include "media_session.hpp"
#include "room/measurement_manager.hpp"
#include "mdns_announcer.hpp"
#include "mdns_browser.hpp"
#include "streamer_discovery.hpp"
#include "remote_relay.hpp"
#include "version_check.hpp"
#include "multi_output_config.hpp"
#include "room/bass_joint_json.hpp"
#include "room/detailed_json.hpp"
#include "room/measurement_session.hpp"
#include "room/mic_cal_store.hpp"
#include "room/room_analysis.hpp"
#include "room/sub_align_json.hpp"
#include "media_url.hpp"
#include "bt_link.hpp"
#include "watchdog.hpp"
#include "claim_audio.hpp"
#include "headless_reset.hpp"
#include "bridge_key.hpp"
#include "auto_profile.hpp"
#include <fstream>

#include "load_advisor_result.hpp"   // LoadAdvisorResult

namespace ee_analyzer {

struct BridgeCallbacks {
    /** Interleaved sztereó minták lehúzása a motorból (nem blokkolhat). */
    std::function<size_t(float* lr, size_t maxFrames)> pullAudio;
    /** A forrásjel aktuális mintavételi frekvenciája. */
    std::function<double()> sampleRate;
    /** A „Mit változtat?” képhez a most szóló lánc, vagy az ok, amiért nem mérhető (opcionális, spectrum.diff). */
    std::function<change::ChangeSource()> changeSource;
    /** Aktuális DSP beállítások. */
    std::function<ParamData()> getParams;
    /** Új DSP beállítások a GUI-ból. */
    std::function<void(const ParamData&)> setParams;
    /**
     * Szobamérés: a lánc mérési módja (room/measure_bypass.hpp, ParamGate::setMode). Full: korrekció nélküli mérés;
     * Verify: ellenőrző mérés, a korrekció bent marad; Off: a felhasználó mostani beállítása szól. Csak az élő láncot
     * érinti: a getParams közben is a felhasználó beállítását adja, és az mentődik (K1, K6). Nélküle nincs mérés.
     */
    std::function<void(aqulify::room::MeasureBypass mode)> setMeasureMode;
    /** Extra állapotmezők JSON-töredékként, pl. "\"source\":\"WASAPI\"" (opcionális). */
    std::function<std::string()> statusFields;
    /** Aktuális limiter csillapítás dB-ben (opcionális, a spektrum üzenethez). */
    std::function<double()> gainReduction;
    /** A Bass Enhancer felharmonikus-szintje dB-ben (opcionális, a spektrum üzenethez). */
    std::function<double()> bassHarmonics;
    /** A Felharmonikusok végfok-modelljének élő értékei, in = -1: nem fut (opcionális, spectrum.hx). */
    std::function<HarmonicsLive()> harmonicsInput;
    /** A Kompresszor élő értékei, bands = 0: nem fut (opcionális, spectrum.cx). */
    std::function<CompressorLive()> compressorLive;
    // A mono-keverés és a mélyvágás futásidejű állapota a kért kimenet láncából (state.monoBass); known = false vagy
    // nincs beállítva: a futásidejű mezők elmaradnak
    std::function<MonoRuntime(int zone, const ParamData& wanted)> monoRuntime;
    /** Új konvolver impulzusválasz a GUI-ból (üres IrData = törlés). */
    std::function<void(IrData&&)> setIr;
    /** A betöltött IR adatai (név, mintavétel, előnézet) az állapotüzenethez. */
    std::function<IrData()> getIr;
    /** Igaz, ha a betöltött szűrőből nem készült konvolver (state.ir.failed); opcionális, a fő láncé. */
    std::function<bool()> irFailed;
    /**
     * IR-tár (az IR-profilok impulzusválaszai azonosítóval, az ir.bin formátumában) olvasása / mentése / törlése
     * (opcionális). Az azonosítót a híd ellenőrzi (isValidIrId), így fájlnévként használható.
     */
    std::function<std::string(const std::string& id)> loadLibraryIr;
    std::function<bool(const std::string& id, const std::string& bytes)> saveLibraryIr;
    std::function<bool(const std::string& id)> removeLibraryIr;
    /** Kimeneti hangeszköz váltása (pl. Speaker / USB Audio). */
    std::function<void(const std::string&)> setOutputSink;
    /** EQ profilok (a felület által kezelt JSON dokumentum) olvasása / mentése (opcionális). */
    std::function<std::string()> getPresets;
    std::function<void(const std::string&)> setPresets;
    /**
     * Automatikus profilváltás (auto_profile.hpp): a beállítás fájlja (auto-profile.json) olvasása / mentése, és a
     * ténylegesen szóló kimeneti eszköz („Alapértelmezett” választásnál is a valódi eszköz; üres kulcs: nem ismert).
     * A híd a saját szálán, bekapcsolt váltásnál kb. másodpercenként kérdezi, és kimenetváltáskor maga tölti be a
     * hozzárendelt profilt (opcionális; nélküle csak a set_output_sink indít váltást).
     */
    std::function<std::string()> loadAutoProfile;
    std::function<bool(const std::string&)> saveAutoProfile;
    std::function<autoprofile::OutputDevice()> currentOutputDevice;
    /** A felületen választott nyelv (pl. "de"; üres: még nem választott) – a tálcamenü és a rendszerüzenetek is ezt használják. */
    std::function<std::string()> getLanguage;
    std::function<void(const std::string&)> setLanguage;
    /** A Magic Touch mérései JSON objektumként (magic::diagToJson); üres, ha nincs adat (opcionális). */
    std::function<std::string()> magicDiagJson;
    /** A hálózati elérés beállításai és a párosított eszközök JSON-ban (opcionális; nélküle a beállítás nem marad meg). */
    std::function<std::string()> loadRemote;
    std::function<bool(const std::string&)> saveRemote;
    /** A fájlból betöltött felülettől kért helyi kulcs (bridge_key.hpp); üres vagy hiányzó: ilyen felület nem csatlakozhat. */
    std::function<std::string()> localKey;
    /** A mentett távoli célgépek (remote-targets.json) olvasása / mentése (opcionális). */
    std::function<std::string()> loadTargets;
    std::function<bool(const std::string&)> saveTargets;
    /** A gépen szóló lejátszó ("most szól") JSON objektumként (media::toJson); üres: nincs ilyen szolgáltatás (opcionális). */
    std::function<std::string()> mediaJson;
    /** Lejátszásvezérlés: play / pause / toggle / next / previous / seek (value: pozíció másodpercben). */
    std::function<void(const std::string& action, double value)> mediaCommand;
    /** A borító: bájtok és típus, vagy egy https cím; false: nincs (vagy már más szól). */
    std::function<bool(const std::string& id, std::string& mime, std::string& bytes, std::string& url)> mediaArt;
    /** A dalszöveg a status.media.lyrics azonosítójához: a kész "media_lyrics" üzenet (ismeretlen azonosítónál sorok nélkül). */
    std::function<std::string(const std::string& id)> mediaLyrics;
    /** Beépített lejátszó (2.x): fájl megnyitása és lejátszása (csak a saját gépről); false: hiba (error). */
    std::function<bool(const std::string& path, std::string& error)> playerOpen;
    /** Mérőjel megnyitása felmintavételezés nélkül (K15: megkerülő út). */
    std::function<bool(const std::string& path, std::string& error)> playerOpenBypass;
    /** A beépített lejátszó leállítása (a „most szól” utána ismét a gépen futó lejátszót mutatja). */
    std::function<void()> playerStop;
    /**
     * Zenetár (2.x): a "library" és "library_*" üzenetek; a válasz JSON szöveg (üres: nincs válasz). remote: a
     * hálózatról jött (ilyenkor a mappák nem állíthatók, és útvonal nem adható ki). Ha be van kötve, a "state" üzenet
     * "caps" mezőjében "library" áll.
     */
    std::function<std::string(const std::string& type, const json::Value& msg, bool remote)> libraryRequest;
    /** Zenetár-borító album, mappa vagy szám azonosítójához. */
    std::function<bool(const std::string& id, std::string& mime, std::string& bytes)> libraryArt;
    /**
     * Lejátszási sor és listák (2.x, 3b / 3c): a "queue_*" és "playlist_*" üzenetek; a válasz JSON szöveg (üres:
     * nincs válasz). Ha be van kötve, a "caps" mezőben "queue", "playlists" és "playlist_edit" is áll; az állapotüzenet "queue" és
     * "playlists" mezője a queueStatus, illetve a playlistsStatus (üres: kimarad).
     */
    std::function<std::string(const std::string& type, const json::Value& msg, bool remote)> queueRequest;
    std::function<std::string()> queueStatus;
    std::function<std::string()> playlistsStatus;
    /**
     * Részlet ismétlése, időzített megállás és jelölések: "loop_set", "stop_after", "marks_get", "mark_*". A válasz a "marks" üzenet
     * (a többinél üres: a hatást az állapotüzenet mutatja, amely ilyenkor azonnal kimegy); egy módosítás utáni listát a többi helyi
     * felület is megkapja. guest: távoli és nem rendszergazda. Ha be van kötve, a "caps" mezőben "loop", "stop_after" és "marks" áll.
     */
    std::function<std::string(const std::string& type, const json::Value& msg, bool guest)> playbackRequest;
    /** Az állapotüzenet "loop" és "stopAfter" mezője, vesszővel kezdve (üres: egyik sincs beállítva). */
    std::function<std::string()> playbackStatus;
    /** 2.x zenetár összefoglaló állapota a status üzenethez (útvonalak nélkül). */
    std::function<std::string()> libraryStatus;
    /** Internetrádió (radio_bridge.hpp): a "radio_*" üzenetek és az állapotüzenet "radio" mezője. */
    std::function<std::string(const std::string& type, const json::Value& msg, bool remote)> radioRequest;
    std::function<std::string()> radioStatus;
    /** Telefonos zeneátvitel (4b): "phone_track_*" üzenetek és bináris AEPF hangfolyam-keretek. */
    std::function<std::string(const std::string& type, const json::Value& msg, bool remote)> phoneTrackRequest;
    std::function<std::string(const std::string& data)> phoneTrackBinary;
    /** Üzenet szórása a csatlakozott klienseknek; a híd saját másolatában a start() tölti ki, a platform a send()-et hívja. */
    std::function<void(const std::string& text)> broadcast;
    /**
     * Üzenet mindenkinek a platform kódjából, bármely szálról (rádiókereső találatai, phone_track_demand). A start() a
     * visszahívások MÁSOLATÁT kapja, ezért a platformnál maradt példány „broadcast” mezője üres marad; a közös relay viszont
     * a másolattal együtt ugyanaz, így ez a példány is a futó hídhoz ér el. Futó híd nélkül az üzenet elvész.
     */
    struct Relay {
        void bind(std::function<void(const std::string&)> f) { std::lock_guard<std::mutex> lk(m); fn = std::move(f); }
        void send(const std::string& text) { std::lock_guard<std::mutex> lk(m); if (fn) fn(text); }
        /** Üzenet egyetlen kapcsolatnak (a sorszáma szerint); ha már nincs meg, az üzenet elvész. */
        void bindTo(std::function<void(uint64_t, const std::string&)> f) { std::lock_guard<std::mutex> lk(m); fnTo = std::move(f); }
        void sendTo(uint64_t client, const std::string& text) { std::lock_guard<std::mutex> lk(m); if (fnTo) fnTo(client, text); }
    private:
        std::mutex m;
        std::function<void(const std::string&)> fn;
        std::function<void(uint64_t, const std::string&)> fnTo;
    };
    std::shared_ptr<Relay> relay = std::make_shared<Relay>();
    void send(const std::string& text) const { if (broadcast) broadcast(text); else relay->send(text); }
    /** Van-e csatlakozott távoli (telefonos) kliens (4d). */
    std::shared_ptr<std::atomic<bool>> hasRemoteClient = std::make_shared<std::atomic<bool>>(false);
    /**
     * A most kiszolgált queueRequest küldője a saját gép vagy rendszergazda jogú párosított eszköz-e. A híd írja a hívás előtt;
     * megosztott, mert a híd a visszahívások másolatával dolgozik, a zenetár pedig az eredetit látja.
     */
    std::shared_ptr<std::atomic<bool>> senderIsAdmin = std::make_shared<std::atomic<bool>>(false);
    /**
     * A saját gép UPnP-vevőjének UDN-je ("uuid:…"), hogy a streamer-felderítés ("discover_streamers") ne mutassa
     * önmagát (opcionális; ahol nincs vevő, nincs mit kiszűrni). A híd szálán hívódik.
     */
    std::function<std::string()> selfUpnpUdn;
    /**
     * Streamer-cél (streamer_bridge.hpp, ws-protokoll.md 5.): "streamer_select" (false: elutasítva, a cél nem változott),
     * a "streamer_target" üzenet, és a változásszámláló (a híd a helyi klienseknek küldi, ha nőtt). A felderítés
     * eredménye (a felderítés szálán; a streamer itt kérdezi le a renderer formátumait), és a "streamers" lista
     * "sink" mezője (5.3; üres: ismeretlen, a mező kimarad). Mind opcionális.
     */
    std::function<bool(const std::string& id, const std::string& mode, bool remote)> streamerSelect;
    std::function<std::string()> streamerTargetJson;
    std::function<uint64_t()> streamerVersion;
    std::function<void(const std::vector<streamer::Device>& devices)> streamersFound;
    std::function<std::string(const std::string& id)> streamerSinkJson;
    /**
     * Videó (video_controller.hpp; ha be van kötve, a "caps" mezőben "video" áll). videoHost: "video_host",
     * "video_event" és "video_paths", csak helyi, a helyi kulccsal azonosított klienstől (client: a kapcsolat sorszáma); videoHostGone: egy
     * kapcsolat megszűnt; videoSet: "video_set" bármely klienstől; videoStateJson: a "video_state" üzenet, amit
     * csatlakozáskor és a videoVersion növekedésekor mindenki megkap (Bluetooth-kliens nem). Az útvonal csak a relay
     * sendTo()-ján, a gazdának megy ki.
     */
    std::function<void(uint64_t client, const std::string& type, const json::Value& msg)> videoHost;
    std::function<void(uint64_t client)> videoHostGone;
    std::function<void(const json::Value& msg, bool remote)> videoSet;
    /** "video_list" a saját gépről vagy rendszergazda jogú eszközről; a válasz a relay sendTo()-ján jön, amikor kész. */
    std::function<void(uint64_t client)> videoList;
    std::function<std::string(bool remote, bool guest)> videoStateJson;   // remote: távoli eszköznek megy; guest: nem rendszergazdának, címek nélkül
    std::function<uint64_t()> videoVersion;
    /** A felhasználó a Kompresszorhoz nyúl (be/ki, beállítás, A/B; bármely kimeneten): a setParams előtt hívódik. */
    std::function<void()> compressorTouched;
    /**
     * A motor leállítása a felület kérésére (ablak bezárása „Bezárás” választással). Csak a saját gépről érkező
     * kérésre hívódik; a motor a szokásos leállási úton áll le (a lánc alapra áll, a hang nem változik).
     */
    std::function<void()> quitEngine;
    /**
     * Több kimenet (2–4 hangkártya; csak ahol a platform támogatja, most Linuxon). setMultiOut: üzemmód, sávok,
     * kimenetenkénti erősítés / késleltetés / polaritás és a 2–4. kimenet céleszköze (sinks[k]: a (k+2). kimenet).
     * multiOutStatus: a beállítás és az állapot JSON-objektumként. A 2–4. kimenet saját lánca a "zone" mezős
     * beállító üzenetekkel állítható (getZoneParams / setZoneParams; a 0. zóna a fő lánc).
     */
    std::function<void(const multiout::MultiConfig& cfg, const std::array<std::string, 3>& sinks)> setMultiOut;
    std::function<std::string()> multiOutStatus;
    std::function<multiout::MultiConfig()> getMultiOut;
    std::function<void(int output, const multiout::WayEq& way)> setWayEq;
    std::function<ParamData(int zone)> getZoneParams;
    std::function<void(int zone, const ParamData&)> setZoneParams;
    /** A 2–4. kimenet impulzusválasza (konvolver; pl. szobakorrekció a második hangkártyához). */
    std::function<void(int zone, IrData&&)> setZoneIr;
    std::function<IrData(int zone)> getZoneIr;
    /**
     * Haladó hangkimenet (audio_options.hpp; csak ahol a platform tudja: Linux, macOS). audioOptionsJson: a beállítás
     * és a platform képességei ({"opts":{...},"caps":{...}}); setAudioOptions: a kliens által küldött mezők.
     * Csak a saját gépről állítható (a távirányító olvashatja).
     */
    std::function<std::string()> audioOptionsJson;
    std::function<void(const json::Value& opts)> setAudioOptions;
    /**
     * Terhelés-tanácsadó, beavatkozás (a `load_advisor_apply` / `_undo` / `_snooze` és a `live_upsample_retry`
     * üzenetek; ahol a platform tudja: Linux). command: "apply" | "undo" | "snooze" | "live_retry" (a védőháló
     * tiltásának feloldása); id és to: az `apply` lépése (a `to` szám, a `tier` lépésnél szöveg; nullptr, ha az
     * üzenetben nincs). A motor maga írja be a beállítást és nyitja újra a szóló számot; a híd csak szétküldi az
     * eredményt. Ha nincs megadva, a híd `not_offered` hibát válaszol.
     */
    std::function<LoadAdvisorResult(const std::string& command, const std::string& id, const json::Value* to)> loadAdvisorCommand;
    /**
     * A tanácsadó utólagos eseménye (a híd szála kérdezi, 500 ms-onként): Code::Failed, ha egy elfogadott lépést a
     * futó adatfolyam nem vett át, és a motor a beállítást már visszaírta; különben Code::Ok (nincs teendő).
     */
    std::function<LoadAdvisorResult()> loadAdvisorPoll;
    /**
     * Hangminőség (live_quality.hpp): fut-e a platformon az élő út késési korlátja (ParamData::liveCapMs; Linux,
     * macOS), és alacsony teljesítményű gép-e (Raspberry Pi). Kikapcsolva a state.quality "notImplemented" listájában
     * "live_cap" áll, és az eq_response a mentett módot adja.
     */
    bool liveCap = false;
    bool liveLowPower = false;
    /**
     * Hangminőség M2: a lejátszó saját lánca (kizárólagos mód) a ParamData::playerEqRank hosszú EQ-szűrőjével fut
     * (ChainPlayerDsp: Linux, macOS). Hamis (Windows, M4): a state.quality "notImplemented" listájában
     * "player_long_filter" áll, és a lejátszó késésbecslése az automatikus ranggal számol.
     */
    bool playerLongFilter = false;
    /**
     * Hangminőség M1b (live_source.hpp): a hangforrás szerinti döntés a platformtól. liveCapActive: fut-e most a
     * korlát; liveCapStatus: JSON-objektum {"active","reason","detection":true,"sources":[{"app","name","kind",
     * "override","active"}]} (live_source_cap.hpp; Windowson és macOS-en a kind "browser" is lehet). Ha nincs megadva,
     * a híd a hangopciók üzemmódjából dönt (felismerés nélkül csak a Mindig rövid korlátoz, livesrc::capWithoutDetection).
     */
    std::function<bool()> liveCapActive;
    /** A betöltött impulzusválasz saját késése ezzel a beállítással (ms; AetherChain::irDelaySeconds). Ha nincs, 0. */
    std::function<double(const ParamData&)> irDelayMs;
    std::function<std::string()> liveCapStatus;
    /**
     * Az élő út láncának tényleges késése (ms; AetherChain::audibleDelayMs), ugyanaz, amit a videó és a böngészőbővítmény
     * kap. nullopt: most nem megy hang a láncon, vagy nem ismert; olyankor a state.quality.live.ms becslés.
     */
    std::function<std::optional<double>()> liveChainDelayMs;

    /** Indításkori visszaállítás (startup_restore.hpp): a helyi felületnek küldött állapot (üres: nincs), és a
     *  felület válasza ("restore_choice" a kérdésre, "restore_mode" a beállításra). Távoli kliensnek nem megy. */
    std::function<std::string()> restoreStatus;
    std::function<void(const std::string& type, const json::Value& msg)> restoreRequest;
    /**
     * A kimeneti hangkártya hangereje (a „most szól” sáv csúszkája; a telefonról is): level 0–1 (< 0: nem változik),
     * mute 0 / 1 (< 0: nem változik). A pillanatnyi értéket a platform az állapotüzenet "volume" mezőjében küldi.
     */
    std::function<void(double level, int mute)> setVolume;
    /** A kimeneti hangerő lekérdezése (0–1, mute 0/1): a headless első beállítás hangerő-visszaállításához. */
    std::function<bool(double& level, int& muted)> getVolume;
    /** Headless első beállítás: a 4 jegyű kód felmondása a DAC-on (soha nem naplózza a kódot). */
    std::function<bool(const std::string& code, const std::string& lang)> speakClaimCode;
    /** Opcionális boot-könyvtár lista (tesztekhez; alapból headless::defaultBootDirs()). */
    std::function<std::vector<std::string>()> bootDirs;
    /**
     * Egykattintásos frissítés (Windows): a megadott kiadás telepítőjének letöltése, ellenőrzése és indítása. false:
     * nem indult (error: "version", "busy"). A haladást a platform az állapotüzenet "update" mezőjében küldi. Csak a
     * saját gépről indítható; ha be van kötve, a "caps" mezőben "update" áll.
     */
    std::function<bool(const std::string& version, std::string& error)> updateInstall;
    /**
     * Média-hivatkozás (URL) megnyitása a gépen a böngészőben vagy asztali appban. false: nem sikerült elindítani.
     * Ha be van kötve, az állapotüzenet "caps" mezőjében "open_url" áll.
     */
    std::function<bool(const std::string& url)> openUrl;
    /**
     * Van-e a gépen alkalmazás az adott protokollhoz (pl. "tidal"): ha igen, a szolgáltatás hivatkozása abban nyílik
     * meg, különben a webes lejátszóban (media_url.hpp, mediaOpenTarget). Opcionális; nélküle mindig a web.
     */
    std::function<bool(const std::string& scheme)> hasUrlHandler;
    /**
     * A legújabb kiadás ellenőrzésének eredménye (version_check.hpp, Checker::statusJson): vesszővel kezdődő JSON-rész
     * ("latest", és ha van frissebb: "update_available"), üres, ha még nincs adat. Az állapot- és a "remote" üzenetbe
     * kerül, így a vezérlő eszközök a gép saját ellenőrzését is látják.
     */
    std::function<std::string()> versionStatus;
    /**
     * Szobamérés: a platform mikrofonfelvevője (room::createMicCapture; nullptr / nincs megadva: a mérés ezen a gépen
     * nem érhető el). A mérőjelet a playerOpen / playerStop játssza le, a lánc mérési módját a setMeasureMode állítja
     * (room/measurement_session.hpp).
     */
    std::function<std::unique_ptr<aqulify::room::MicCapture>()> makeMicCapture;
    /**
     * K2: a mikrofon-kalibrációtár könyvtára (UTF-8, room/mic_cal_store.hpp; pl. `<config>/aqulify/mic-cal`). Nélküle
     * (vagy üres útvonalnál, vagy mérés nélkül) nincs "mic_cal_store" képesség, és a mic_cal_* üzenetekre
     * "unavailable" hibát kap a kliens.
     */
    std::function<std::string()> micCalDir;
    /**
     * N8: a szobamérések megőrzésének könyvtára (UTF-8, room/measurement_store.hpp; pl. `<config>/aqulify/measurements`).
     * Nélküle (vagy üres útvonalnál) a mérés csak a motor futásáig él, és nincs "measurement_persist" képesség.
     */
    std::function<std::string()> measurementsDir;
    /** Mérések tára (M1): opcionális beállítások (határok, teszt-illesztések). */
    aqulify::room::ArchiveOptions archiveOptions;
    /**
     * Hibajelentés állapota (report_sender.hpp, Service::statusJson): vesszővel kezdődő JSON-rész
     * ("error_report":{"configured":…,"has_previous":…}), üres, ha nincs bekötve.
     */
    std::function<std::string()> errorReportStatus;
    /** Hibajelentés előnézetének összeállítása (kind: "manual" | "previous"). */
    std::function<void(const std::string& kind, const std::string& symptom, const std::string& note,
                       std::string& preview, size_t& bytes, bool& configured)> errorReportPreview;
    /** Hibajelentés aszinkron küldése külön szálon (egyszeri kézi hozzájárulás). */
    std::function<void(const std::string& kind, const std::string& symptom, const std::string& note,
                       std::function<void(bool ok, long long id, const std::string& error)> onDone)> errorReportSend;
    /** Hibajelentés mentése a diag/ mappába új néven (csak fájlnév, teljes útvonal nélkül). */
    std::function<bool(const std::string& kind, const std::string& symptom, const std::string& note,
                       std::string& outFilename, std::string& outError)> errorReportSave;
    /** Az előző rendellenes futás helyi jelentésének elutasítása (törlése). */
    std::function<void()> errorReportDismissPrevious;
    /**
     * A motor naplójának utolsó sorai tisztítva (Service::readLog): a távirányító így a fej nélküli gép naplóját is
     * olvashatja. lines: kért sorszám (0: alapérték); outLines: a visszaadott sorok száma.
     */
    std::function<std::string(int lines, int& outLines)> errorLogRead;
};

/**
 * Az EQ profil-dokumentum maximális mérete (bájt). Egy 10 sávos AutoEq-profil kb. 830 bájt, így ez kb. 15 000 profil
 * (egy teljes AutoEq-mappa importja); 2 MB-nál (kb. 2500 profil) a nagyobb dokumentumot a motor nem mentette el.
 * A felület (PRESET_DOC_MAX_BYTES) ugyanezt a határt tartja. A JSON-ba ágyazott szöveg a kódolással kb. 1,2-szeres:
 * így is belefér a 20 MB-os WebSocket-keretbe.
 */
constexpr size_t kBridgeMaxPresetBytes = 12u << 20;

/** A borító legnagyobb mérete, amit a híd továbbad (bájt). */
constexpr size_t kBridgeMaxArtBytes = 2u << 20;

/** A GUI által küldött IR maximális hossza (frame). */
constexpr uint32_t kBridgeMaxIrFrames = 262144;

/** Egyszerre ennyi kliens (felület, távirányító) csatlakozhat. */
constexpr size_t kBridgeMaxClients = 8;

/** A vezérlési protokoll verziója (a "state" üzenet "protocol" mezője). 2: több kliens, "sync", távoli elérés. */
constexpr int kBridgeProtocol = 2;

/** A legrégebbi kliensprotokoll, amellyel a motor minden funkciója működik ("state": "min_client_protocol"). */
constexpr int kBridgeMinClientProtocol = 2;

/** Hálózati (LAN) elérés: alapból kikapcsolva; bekapcsolva ezen a porton (foglaltság esetén a következőkön) figyel. */
constexpr int kRemotePortFirst = 47820;
constexpr int kRemotePortCount = 5;

/** A párosító kód ennyi ideig használható a megjelenítése (a hálózati elérés bekapcsolása vagy új kód kérése) után. */
constexpr int kPairWindowSeconds = 300;

/** Egy kliens küldési sora legfeljebb ekkora lehet; ha nem olvas, a kapcsolat bomlik (a többi kliens nem vár rá). */
constexpr size_t kBridgeMaxQueuedBytes = 16u << 20;

/** A híd egy körében a hanglehúzás legfeljebb ennyi ideig tarthat (utána a parancsok és a leállítás jönnek). */
constexpr std::chrono::milliseconds kBridgePullBudget{ 20 };

namespace bridge_detail {

inline std::string toHex(const uint8_t* p, size_t n) {
    static const char* hx = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s += hx[p[i] >> 4];
        s += hx[p[i] & 15];
    }
    return s;
}

/** Kriptográfiailag erős véletlen bájtok hexadecimálisan (std::random_device: /dev/urandom, arc4random, rand_s). */
inline std::string randomHex(size_t bytes) {
    std::random_device rd;
    std::vector<uint8_t> b(bytes);
    for (size_t i = 0; i < bytes; i += 4) {
        uint32_t v = rd();
        for (size_t k = 0; k < 4 && i + k < bytes; ++k, v >>= 8) b[i + k] = static_cast<uint8_t>(v & 0xFF);
    }
    return toHex(b.data(), b.size());
}

inline std::string randomDigits(int n) {
    std::random_device rd;
    // Elutasításos mintavétel: nincs modulo-torzítás a 0–9 számjegyek között
    constexpr uint32_t kLimit = (UINT32_MAX / 10u) * 10u;
    std::string s;
    s.reserve(static_cast<size_t>(std::max(0, n)));
    for (int i = 0; i < n; ++i) {
        uint32_t v = 0;
        do { v = rd(); } while (v >= kLimit);
        s += static_cast<char>('0' + (v % 10u));
    }
    return s;
}

inline std::string sha1Hex(const std::string& s) {
    const std::vector<uint8_t> d = Sha1::hash(s);
    return toHex(d.data(), d.size());
}

/** Időzítéstől független összehasonlítás (token-kivonatokhoz). */
inline bool sameSecret(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

inline bool isHex(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

inline std::string urlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') out += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                 std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else out += s[i];
    }
    return out;
}

/** A kérés sorából (GET /?a=1&b=2 HTTP/1.1) egy lekérdezési paraméter. */
inline std::string queryParam(const std::string& request, const char* name) {
    const size_t eol = request.find("\r\n");
    const std::string line = request.substr(0, eol);
    const size_t q = line.find('?');
    if (q == std::string::npos) return {};
    const size_t end = line.find(' ', q);
    const std::string query = line.substr(q + 1, end == std::string::npos ? std::string::npos : end - q - 1);
    const std::string key = std::string(name) + "=";
    size_t pos = 0;
    while (pos <= query.size()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string::npos) amp = query.size();
        const std::string part = query.substr(pos, amp - pos);
        if (part.rfind(key, 0) == 0) return urlDecode(part.substr(key.size()));
        pos = amp + 1;
    }
    return {};
}

/** A kérés sorából a HTTP metódus (pl. "GET", "POST"). */
inline std::string requestMethod(const std::string& request) {
    const size_t sp1 = request.find(' ');
    if (sp1 == std::string::npos || sp1 > 16) return {};
    return request.substr(0, sp1);
}

/** A kérés sorából a kért útvonal (pl. GET /relay?target=... -> "/relay"). */
inline std::string requestPath(const std::string& request) {
    const size_t sp1 = request.find(' ');
    if (sp1 == std::string::npos) return {};
    const size_t sp2 = request.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return {};
    std::string pathAndQuery = request.substr(sp1 + 1, sp2 - sp1 - 1);
    const size_t q = pathAndQuery.find('?');
    return q == std::string::npos ? pathAndQuery : pathAndQuery.substr(0, q);
}

/** Eszköznév a felületnek: vezérlőkarakterek nélkül, legfeljebb 40 bájt, egész UTF-8 karakterekkel. */
inline std::string cleanName(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > in.size()) break;
        if (len == 1 && c < 0x20) { ++i; continue; }
        if (out.size() + len > 40) break;
        out.append(in, i, len);
        i += len;
    }
    return out;
}

struct InterfaceAddr {
    std::string name;
    std::string ip;
};

inline bool startsWith(const std::string& s, const char* prefix) {
    const size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

inline bool isLinkLocalIpv4(const std::string& ip) {
    return startsWith(ip, "169.254.");
}

inline bool isLoopbackIpv4(const std::string& ip) {
    return startsWith(ip, "127.");
}

inline bool isPrivateIpv4(const std::string& ip) {
    if (startsWith(ip, "192.168.") || startsWith(ip, "10.")) return true;
    if (startsWith(ip, "172.")) {
        int second = 0;
        size_t i = 4;
        if (i >= ip.size() || ip[i] < '0' || ip[i] > '9') return false;
        while (i < ip.size() && ip[i] >= '0' && ip[i] <= '9') {
            second = second * 10 + (ip[i] - '0');
            ++i;
        }
        return i < ip.size() && ip[i] == '.' && second >= 16 && second <= 31;
    }
    return false;
}

/** Virtuális / konténer / híd / VPN interfész felismerése név alapján (hátrasoroláshoz). */
inline bool isVirtualInterface(const std::string& name) {
    if (name.empty()) return false;
    static const char* const kPrefixes[] = {
        "docker", "virbr", "veth", "br-", "podman", "cni", "flannel",
        "lxc", "lxd", "tun", "tap", "wg", "tailscale", "zt", "vmnet", "vboxnet", "lo"
    };
    for (const char* p : kPrefixes) {
        if (startsWith(name, p)) return true;
    }
    return false;
}

/**
 * Helyi IPv4-címek szűrése és rangsorolása:
 * - kiszűri a loopback (127.*) és link-local (169.254.*) címeket, valamint a duplikátumokat;
 * - előre sorolja a valódi fizikai LAN/Wi-Fi privát címeket (pl. wlp*, enp*, wlan*, eth*);
 * - hátra sorolja a virtuális/konténer/bridge interfészeket (docker0, virbr0, veth*, br-*).
 */
inline std::vector<std::string> rankLocalAddresses(const std::vector<InterfaceAddr>& in) {
    struct Entry {
        int rank;
        size_t index;
        std::string ip;
    };
    std::vector<Entry> ranked;
    ranked.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        const auto& a = in[i];
        if (a.ip.empty() || isLoopbackIpv4(a.ip) || isLinkLocalIpv4(a.ip)) continue;
        const bool virt = isVirtualInterface(a.name);
        int r = 1;
        if (virt) {
            r = 2;
        } else if (isPrivateIpv4(a.ip)) {
            r = 0;
        }
        ranked.push_back({ r, i, a.ip });
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const Entry& a, const Entry& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.index < b.index;
    });
    std::vector<std::string> out;
    out.reserve(ranked.size());
    for (const auto& e : ranked) {
        if (std::find(out.begin(), out.end(), e.ip) == out.end()) out.push_back(e.ip);
    }
    return out;
}

/** A gép IPv4 címei a helyi hálózaton (a párosításhoz: ezen érhető el a motor). */
inline std::vector<std::string> localAddresses() {
    std::vector<InterfaceAddr> raw;
#ifdef _WIN32
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf(size);
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG r = GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size);
    if (r == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        r = GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size);
    }
    if (r != NO_ERROR) return {};
    for (auto* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            char ip[INET_ADDRSTRLEN] = {};
            if (sin->sin_family == AF_INET && inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip)))
                raw.push_back({ a->AdapterName ? std::string(a->AdapterName) : std::string(), ip });
        }
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return {};
    for (ifaddrs* a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
        char ip[INET_ADDRSTRLEN] = {};
        const auto* sin = reinterpret_cast<const sockaddr_in*>(a->ifa_addr);
        if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip)))
            raw.push_back({ a->ifa_name ? std::string(a->ifa_name) : std::string(), ip });
    }
    freeifaddrs(list);
#endif
    return rankLocalAddresses(raw);
}

/**
 * A "streamers" üzenet (a "discover_streamers" válasza). error: nem üres esetén a lista mellé kerül ("remote",
 * "failed"). Minden eszköztől jött szöveg hosszkorlátot és JSON-escape-et kap.
 */
inline std::string streamersJson(const std::vector<streamer::Device>& devices, const std::string& error = "",
                                 const std::function<std::string(const std::string& id)>& sinkOf = nullptr) {
    constexpr size_t kMaxDevices = 256;
    auto text = [](const std::string& s) { return media::jsonEscape(radio::cleanText(s, streamer::kMaxTextBytes)); };
    std::string j = "{\"type\":\"streamers\",\"devices\":[";
    for (size_t i = 0; i < devices.size() && i < kMaxDevices; ++i) {
        const auto& d = devices[i];
        if (i) j += ",";
        j += "{\"id\":\"" + text(d.id) + "\",\"name\":\"" + text(d.name) + "\",\"manufacturer\":\"" +
             text(d.manufacturer) + "\",\"model\":\"" + text(d.model) + "\",\"addrs\":[";
        for (size_t a = 0; a < d.addrs.size(); ++a) {
            if (a) j += ",";
            j += "\"" + text(d.addrs[a]) + "\"";
        }
        j += "],\"protocols\":[";
        // 5.3: a renderer formátumai (a sinkCapsJson maga escape-el; üres: ismeretlen, a mező kimarad)
        const std::string sink = sinkOf ? sinkOf(d.id) : std::string();
        for (size_t p = 0; p < d.protocols.size(); ++p) {
            if (p) j += ",";
            const std::string& kind = d.protocols[p].kind;
            j += "{\"kind\":\"" + text(kind) + "\",\"port\":" + std::to_string(d.protocols[p].port) +
                 ",\"controllable\":" + (d.protocols[p].controllable ? "true" : "false");
            if (!sink.empty() && (kind == "upnp-renderer" || kind == "openhome")) j += ",\"sink\":" + sink;
            j += "}";
        }
        j += "]}";
    }
    j += "]";
    if (!error.empty()) j += ",\"error\":\"" + media::jsonEscape(error) + "\"";
    return j + "}";
}

} // namespace bridge_detail

/**
 * Automatikus profilváltás: kell-e profilt tölteni az észlelt kimenethez. A bekapcsolás (vagy az indulás) utáni első
 * észlelés csak rögzít; ha a felület kérte a kimenetet (manual), az is vált. Mérés alatt a lánc nem változhat: az új
 * kimenetet ilyenkor nem jegyezzük fel, így a mérés utáni észlelés vált rá (K11), ha a kimenet addig nem tért vissza.
 */
struct OutputWatch {
    std::string lastKey;   // a legutóbb figyelembe vett kimenet
    bool seen = false;

    bool observe(const std::string& key, bool manual, bool measuring) {
        if (key.empty()) return false;
        if (!seen) {
            seen = true;
            lastKey = manual && measuring ? std::string() : key;
            return manual && !measuring;
        }
        if (key == lastKey || measuring) return false;
        lastKey = key;
        return true;
    }
};

class WebSocketBridge {
public:
    explicit WebSocketBridge(int port = 8080) : port_(port) {}
    ~WebSocketBridge() {
        stop();
        if (discoveryWorker_.joinable()) discoveryWorker_.join();
        stopStreamerDiscovery();
    }

    WebSocketBridge(const WebSocketBridge&) = delete;
    WebSocketBridge& operator=(const WebSocketBridge&) = delete;

    /** Mi legyen a hálózati eléréssel a start() alatt, a mentett beállításon felül. */
    enum class RemoteAtStart {
        AsSaved,       // csak ami mentve van
        On,            // mindenképp be (--listen lan); képernyős gépen párosító kóddal
        OnIfNew        // csak ha még nincs mentett beállítás (képernyő nélküli gép első indítása), párosító kód nélkül
    };
    /**
     * A start() előtt hívandó: a bekapcsolást a start() végzi el, a híd szálának indulása előtt. Futó hídnál kívülről nem kapcsolható
     * be: a figyelő foglalat, a Bluetooth-csatorna és a kliensek listája onnantól csak a híd szálán változhat, zár nélkül.
     */
    void setRemoteAtStart(RemoteAtStart mode) { remoteAtStart_ = mode; }
    /** A start() kapcsolta-e be a hálózati elérést az OnIfNew kérésre. */
    bool remoteStartedAsNew() const { return remoteStartedAsNew_; }

    bool start(BridgeCallbacks cb) {
        cb_ = std::move(cb);
        if (!cb_.broadcast) cb_.broadcast = [this](const std::string& text) { broadcast(text); };
        if (!net::startup()) {
            std::cerr << "[WS Bridge] Socket alrendszer indítása sikertelen!\n";
            return false;
        }
        listener_ = openListener(INADDR_LOOPBACK, port_);
        if (listener_ == net::kInvalidSocket) {
            std::cerr << "[WS Bridge] A 127.0.0.1:" << port_ << " port foglalt (fut már egy példány?)\n";
            net::cleanup();
            return false;
        }
        std::cout << "[WS Bridge] Élő WebSocket híd: ws://127.0.0.1:" << port_ << "\n";
        if (lineTestPort_ > 0) lineTestListener_ = openListener(INADDR_LOOPBACK, lineTestPort_);
        applyRemoteAtStart(loadRemoteConfig());   // a szál még nem fut: a Bluetooth-csatornát két szál nem nyithatja egyszerre
        if (cb_.loadAutoProfile) autoProfile_ = autoprofile::parseConfig(cb_.loadAutoProfile());
        relayManager_.setStorage(
            [this]() { return cb_.loadTargets ? cb_.loadTargets() : std::string(); },
            [this](const std::string& j) { return cb_.saveTargets ? cb_.saveTargets(j) : false; }
        );
        if (cb_.makeMicCapture && cb_.playerOpen && cb_.getParams && cb_.setParams && cb_.setMeasureMode) {
            aqulify::room::SessionDeps d;
            d.bypassChain = cb_.setMeasureMode;
            d.chainPreampDb = [this]() -> float { return cb_.getParams().preampDb; };
            // U2: a finomítás a lánc mostani EQ-jából indul (a felhasználó a javaslatot átállíthatta)
            // Bekapcsolt Convolvernél a korrekció a szűrőfájlban van (az EQ ilyenkor ki van kapcsolva): nincs mit finomítani
            d.chainEq = [this]() -> std::optional<aqulify::room::ChainEq> {
                const ParamData p = cb_.getParams();
                if (p.has(kFlagConvolver)) return std::nullopt;
                return aqulify::room::chainEqFromParams(p);
            };
            d.playFile = [this](const std::string& path, std::string& err) {
                return cb_.playerOpenBypass ? cb_.playerOpenBypass(path, err) : cb_.playerOpen(path, err);
            };
            d.stopPlayback = [this] { if (cb_.playerStop) cb_.playerStop(); };
            d.pauseMedia = [this] { if (cb_.mediaCommand) cb_.mediaCommand("pause", 0.0); };
            d.makeMic = cb_.makeMicCapture;
            d.post = [this](const std::string& s) { postBroadcast(s); };
            const std::string calDir = cb_.micCalDir ? cb_.micCalDir() : std::string();
            // K2 (2. lépés): telefonos mérőmikrofon. Az útvonal-próbák eredménye a kalibrációtár mellett tartós.
            remoteMic_ = std::make_shared<aqulify::room::RemoteMicHub>();
            if (!calDir.empty()) remoteMic_->setStorageFile(calDir + "/remote-mic-path.json");
            d.remoteHub = remoteMic_;
            d.calIdOf = [this](const std::string& micKey) {
                if (!micCal_) return std::string();
                aqulify::room::MicCalResolved r;
                return micCal_->resolve(micKey, r) == aqulify::room::MicCalStore::Lookup::Found ? r.id : std::string();
            };
            // N8: a mérések megőrzése; a mentett mérés itt, az első kliens előtt töltődik vissza
            if (cb_.measurementsDir) d.storeDir = cb_.measurementsDir();
            d.archiveOptions = cb_.archiveOptions;
#ifdef AQULIFY_VERSION
            d.storeOptions.app = AQULIFY_VERSION;
#endif
            d.outputName = [this] { return cb_.currentOutputDevice ? cb_.currentOutputDevice().desc : std::string(); };
            d.sampleRate = [this] { return cb_.sampleRate ? cb_.sampleRate() : 48000.0; };
            measure_ = std::make_unique<aqulify::room::MeasurementSession>(std::move(d));
            (void)measure_->restoredConfig(lastMeasureConfig_);   // a kalibráció nélkül az elemzések csendben mást adnának
            if (!calDir.empty()) micCal_ = std::make_unique<aqulify::room::MicCalStore>(calDir);   // K2: kalibrációtár
        }
        identifyStoredIr(true);
        streamerCancel_ = false;
        cb_.relay->bind([this](const std::string& text) { postBroadcast(text); });
        cb_.relay->bindTo([this](uint64_t client, const std::string& text) {
            {
                std::lock_guard<std::mutex> lk(outboxMu_);
                outboxTo_.emplace_back(client, text);
            }
            waker_.wake();
        });
        waker_.open();
        running_ = true;
        thread_ = std::thread(&WebSocketBridge::run, this);
        return true;
    }

    /** Szálbiztos üzenet mindenkinek: a híd szála küldi ki (pl. a mérés munkaszálából). */
    void postBroadcast(const std::string& text) {
        {
            std::lock_guard<std::mutex> lk(outboxMu_);
            outbox_.push_back(text);
        }
        waker_.wake();
    }

    void stop() {
        if (cb_.relay) { cb_.relay->bind(nullptr); cb_.relay->bindTo(nullptr); }   // előbb a platform szálai felé zárul a csatorna
        if (!running_.exchange(false)) return;
        waker_.wake();
        if (thread_.joinable()) thread_.join();
        stopEqRespWorker();
        measure_.reset();   // egy futó mérés leáll, a lánc visszaáll
        if (discoveryWorker_.joinable()) discoveryWorker_.join();
        stopStreamerDiscovery();
        joinAsync();
        relayManager_.closeAll();
        for (auto& c : clients_) net::closeSocket(c->sock);
        clients_.clear();
        // A függő állapotküldés címzettje is megszűnt: újraindítás után nem mutathat rá
        qualitySyncPending_ = syncPending_ = syncPresets_ = false;
        qualitySyncClient_ = nullptr;
        syncSource_ = nullptr;
        for (auto& p : pending_) net::closeSocket(p.sock);
        pending_.clear();
        closeRemoteListener(true);
        net::closeSocket(lineTestListener_);
        lineTestListener_ = net::kInvalidSocket;
        net::closeSocket(listener_);
        listener_ = net::kInvalidSocket;
        net::cleanup();
    }

    bool hasClient() const { return clientCount_.load() > 0; }
    bool hasRemoteClient() const { return remoteClientCount_.load() > 0; }

    bool remoteEnabled() const { return remoteEnabled_; }
    /** Teszteknek: a mentetlen beállítás portja (a start() előtt), hogy a próba ne a program saját portját nyissa meg. */
    void setRemotePortForTest(int port) { remotePort_ = port; }
    std::string currentPairCode() const { return pairCode_; }
    bool pairingOpen() const { return remoteListener_ != net::kInvalidSocket && !pairCode_.empty() && clock::now() < pairUntil_; }
    /** Headless (kijelző nélküli Pi) mód bekapcsolása. Alapértelmezett: false (asztali gépen nincs claimable mód). */
    void setHeadlessMode(bool on) {
        if (headlessMode_ == on) return;
        headlessMode_ = on;
        if (remoteListener_ != net::kInvalidSocket) updateMdnsClaimable();
    }
    bool headlessMode() const { return headlessMode_; }
    /** Igaz, ha a motor headless módban hálózaton figyel és még nincs párosított tulajdonosa (gazdátlan mód). */
    bool isClaimable() const { return headlessMode_ && remoteListener_ != net::kInvalidSocket && devices_.empty(); }
    /** Igaz, ha a hibás claim-próbák miatt globális zárolás aktív. */
    bool isClaimLocked() const { return clock::now() < claimLockUntil_; }
    /** Igaz, ha a boot-partíciós `aqulify-claim-no-audio` tartalék aktív (gazdátlan + <10 perc + fájl létezik). */
    bool isNoAudioFallbackActive() const {
        if (!devices_.empty()) return false;
        if ((clock::now() - startedAt_) >= std::chrono::seconds(kClaimNoAudioWindowSeconds)) return false;
        return headless::hasNoAudioClaimFlag(getBootDirs());
    }
    /** CSAK TESZTHEZ: a /claim/start közötti várakozási idő felülírása (élesben mindig 30 mp). */
    void setClaimStartCooldownForTest(int seconds) { claimStartCooldownSec_ = std::max(0, seconds); }
    /** CSAK TESZTHEZ: a motor indulási idejének visszatolása a 10 perces ablak ellenőrzéséhez. */
    void setStartedAtOffsetSecondsForTest(int secondsAgo) {
        startedAt_ = clock::now() - std::chrono::seconds(std::max(0, secondsAgo));
    }
    /** CSAK TESZTHEZ: mDNS csomag ellenőrzése a claimable mezőhöz. */
    bool mdnsClaimable() const { return mdnsAnnouncer_.isClaimable(); }

    /** CSAK TESZTHEZ: hányszor számolt a híd külön bal/jobb spektrumot. */
    uint64_t testStereoSpectrumCount() const { return testStereoSpectrumCount_.load(); }

    /**
     * CSAK TESZTHEZ (a motor nem hívja): a start() a 127.0.0.1:port TCP-porton is fogad soros (Bluetooth-protokollú)
     * kapcsolatot. Ezeket pontosan ugyanaz a kód kezeli, mint a Bluetoothról érkezőket (első soros token, soronkénti
     * üzenetek), így a protokoll Bluetooth-rádió nélkül is ellenőrizhető. A start() előtt hívandó.
     */
    void setLineTestPort(int port) { lineTestPort_ = port; }

private:
    using clock = std::chrono::steady_clock;

    /** Kliensenként egyedi sorszám (a mutató újra kiosztható, a sorszám nem). */
    static uint64_t nextClientSerial() {
        static std::atomic<uint64_t> n{0};
        return ++n;
    }

    struct Client {
        uint64_t serial = nextClientSerial();   // utólagos válasz címzéséhez (pl. sikertelen könnyítés)
        net::socket_t sock = net::kInvalidSocket;
        bool remote = false;            // a helyi hálózatról, párosított eszköz tokenjével
        bool keyed = false;             // helyi, és a kapcsolódáskor megadta a helyi kulcsot (a saját felület)
        std::string deviceId, deviceName;
        std::string rx, frag;           // beérkező bájtok, töredezett üzenet
        uint8_t fragOpcode = 0;
        std::string out;                // küldésre váró bájtok (nem blokkoló küldés)
        size_t outPos = 0;
        int editZone = 0;               // több kimenetnél: ezt a kimenetet szerkeszti (0 = a fő lánc)
        bool piDisplay = false;         // ez a kapcsolat a Pi kis kijelzőjeként (PiShell) jelentkezett be
        bool spectrum = true;           // kér-e spektrumot, és milyen gyakran
        bool spectrumStereo = false;    // kér-e külön bal/jobb spektrumot (levels_l, levels_r)
        bool spectrumFine = false;      // 160 helyett 320 sávot kér (Fényjáték)
        bool diff = false;              // kéri-e a „Mit változtat?” képet (spectrum.diff)
        uint64_t diffSeq = 0;
        int spectrumMs = 16;
        clock::time_point lastSpectrum{};
        clock::time_point lastOpenUrl{};
        uint64_t spectrumSeq = 0;
        std::shared_ptr<const aqulify::room::DetailedIrs> detailedIrs;   // a kliensnek utoljára elküldött Részletes korrekció szűrői
        bool dead = false;
        const char* why = "";
        // A túloldal bontott (vagy a kapcsolat megszakadt): küldeni már nem lehet, de a megérkezett üzenetei még
        // feldolgozandók; a pumpIncoming / pumpLines ezután zárja le (finishGone). A `dead` ezzel szemben azonnali eldobás.
        bool gone = false;
        const char* goneWhy = "";
        // Soros (Bluetooth) kliens: WebSocket-keretek helyett soronként egy JSON-üzenet (bt_link.hpp)
        bool line = false;
        btlink::LineSplitter lines;
        // Első beállítás (claim) alatt álló, még nem hitelesített WebSocket kliens (a kódot az 1. üzenetben küldi)
        bool claimPending = false;
        clock::time_point claimDeadline{};
        std::string pendingName, pendingApp;
    };

    /** Soros (Bluetooth) kapcsolat, amely még nem küldte el a hitelesítő első sort. */
    struct LinePending {
        net::socket_t sock = net::kInvalidSocket;
        btlink::LineSplitter lines;
        clock::time_point deadline;
    };

    /** Kézfogásra váró kapcsolat (a fejléc nem blokkolva, legfeljebb néhány másodpercig érkezik). */
    struct Pending {
        net::socket_t sock = net::kInvalidSocket;
        bool remote = false;
        std::string buf;
        clock::time_point deadline;
        std::string clientIp;
    };

    /** Jóváhagyásra váró párosítási kérelem a telefonról (push prompt). */
    struct PendingPairRequest {
        std::string requestId;
        std::string deviceName;
        std::string clientIp;
        std::string clientType;
        std::string tier;
        std::string app;   // a telefonos alkalmazás telepítésenkénti azonosítója (lásd RemoteDevice::app)
        net::socket_t sock = net::kInvalidSocket;
        std::string secWebSocketKey;
        clock::time_point deadline;
    };

    struct RemoteDevice {
        std::string id, name, hash;     // a tokennek csak a kivonatát tároljuk
        // A telefonos alkalmazás telepítésenkénti véletlen azonosítója (nem hardverazonosító): ha ugyanaz a
        // telepítés újra párosodik (pl. megváltozott a gép címe), a régi bejegyzés helyére kerül, nem gyűlnek.
        std::string app;
        long long created = 0, last = 0;
        bool admin = false;
        bool owner = false;             // tulajdonos: új telefont hagyhat jóvá és kezelheti a párosított eszközöket
        std::string ver, platform;      // a kliens legutóbb közölt verziója (X.Y.Z) és platformja (android / desktop)
    };

    bool nextPairAdmin_ = false;
    bool videoAgain_ = false;                // egy eszköz joga változott: a film állapota (a címekkel vagy nélkülük) újra megy

    bool isClientAdmin(const Client& c) const {
        if (!c.remote) return true;
        if (c.claimPending || c.deviceId.empty()) return false;
        for (const auto& d : devices_) if (d.id == c.deviceId) return d.admin || d.owner;
        return false;
    }
    bool curIsAdmin() const { return !cur_ || isClientAdmin(*cur_); }

    bool isClientOwner(const Client& c) const {
        if (!c.remote) return true;
        if (c.claimPending || c.deviceId.empty()) return false;
        for (const auto& d : devices_) if (d.id == c.deviceId) return d.owner;
        return false;
    }
    bool curIsOwner() const { return !cur_ || isClientOwner(*cur_); }

    std::vector<std::string> getBootDirs() const {
        return cb_.bootDirs ? cb_.bootDirs() : headless::defaultBootDirs();
    }

    void updateMdnsClaimable() {
        mdnsAnnouncer_.setClaimable(isClaimable());
    }


    /**
     * A gép állandó, véletlen azonosítója (a távoli elérés beállításaiban tárolva, nem hardverazonosító): a telefon
     * ebből ismeri fel, hogy két mentett bejegyzés ugyanaz a gép (pl. megváltozott a gép címe).
     */
    const std::string& machineId() {
        if (machineId_.empty()) machineId_ = bridge_detail::randomHex(8);
        return machineId_;
    }

    /** A párosítási kérésben küldött alkalmazás-azonosító: 16–64 hexadecimális jegy (kisbetűsítve), különben üres. */
    static std::string cleanAppId(const std::string& raw) {
        std::string s;
        for (char ch : raw) s += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return (s.size() >= 16 && s.size() <= 64 && bridge_detail::isHex(s)) ? s : std::string();
    }

    /**
     * Új párosított eszköz felvétele. Ugyanannak az alkalmazás-telepítésnek a korábbi párosítása kikerül, és a
     * régebbi alkalmazásverziók azonosító nélküli, ugyanilyen nevű, éppen nem kapcsolódó bejegyzései is (ezek
     * ugyanannak a telefonnak a korábbi párosításai). Így a lista nem gyűlik egy telefon újrapárosításaitól.
     */
    void addDevice(const RemoteDevice& d) {
        if (!d.app.empty()) {
            auto online = [&](const RemoteDevice& x) {
                return std::any_of(clients_.begin(), clients_.end(),
                                   [&](const auto& c) { return !c->dead && c->remote && c->deviceId == x.id; });
            };
            std::vector<std::string> gone;
            for (const auto& x : devices_)
                if (x.app == d.app || (x.app.empty() && x.name == d.name && !online(x))) gone.push_back(x.id);
            for (const auto& id : gone) {
                devices_.erase(std::remove_if(devices_.begin(), devices_.end(), [&](const RemoteDevice& x) { return x.id == id; }),
                               devices_.end());
                for (auto& c : clients_)
                    if (c->remote && c->deviceId == id) kill(*c, "ugyanez az eszköz újra párosodott");
            }
            if (!gone.empty()) std::cout << "[WS Bridge] " << gone.size() << " korábbi párosítás lecserélve: " << d.name << "\n";
        }
        devices_.push_back(d);
        if (devices_.size() > 32) devices_.erase(devices_.begin());
        updateMdnsClaimable();
        saveRemoteConfig();
    }

    // ------------------------------------------------------------------ hálózat
    static net::socket_t openListener(uint32_t hostAddr, int port) {
        net::socket_t s = net::openSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == net::kInvalidSocket) return s;
#ifndef _WIN32
        int opt = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#else
        BOOL excl = TRUE; // Windowson ne lehessen "ellopni" a portot
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&excl), sizeof(excl));
#endif
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(hostAddr);
        addr.sin_port = htons(static_cast<uint16_t>(port));
        if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(s, 8) != 0) {
            net::closeSocket(s);
            return net::kInvalidSocket;
        }
        net::setNonBlocking(s, true);
        return s;
    }

    void run() {
        SpectrumAnalyzer analyzer(4096, 160);
        SpectrumAnalyzer fineAnalyzer(4096, kFineSpectrumBands);   // csak akkor dolgozik, ha van kérő kliens
        bool fineActive = false, analyzing = true;
        net::PollSet waitSet;
        std::vector<float> chunk(8192 * 2);
        auto lastSpectrum = clock::now();
        auto lastStatus = clock::now();
        auto lastStreamer = clock::now();
        uint64_t streamerSent = cb_.streamerVersion ? cb_.streamerVersion() : 0;
        auto lastPull = clock::now();
        auto lastVideo = clock::now();
        uint64_t videoSent = cb_.videoVersion ? cb_.videoVersion() : 0;
        bool freshAudio = false;
        std::string spectrumMsg;
        std::string spectrumStereoMsg, fineMsg, fineStereoMsg;
        uint64_t spectrumSeq = 0;
        ChangeView changeView;
        // Őrszem (beépített hibajelentés): a híd szála minden körben jelez; ha valamelyik lépésnél beragad (pl. a hang
        // lehúzásából nem jön ki), az őrszál az utolsó címkével jelzi
        aq::wd::Heartbeat hb("bridge");

        while (running_) {
            waker_.begin();   // előbb a jelzés átvétele, és csak utána a munka megnézése
            const auto roundStart = clock::now();
            hb.beat("bridge: loop");
            acceptNew(listener_, false);
            if (remoteListener_ != net::kInvalidSocket) acceptNew(remoteListener_, true);
            progressPending();
            progressPendingPairRequests();
            maintainBt();
            acceptLineConnections();
            progressLinePending();
            relayManager_.pumpRelays(kBridgeMaxQueuedBytes);
            progressAsyncDiscovery();
            progressStreamerDiscovery();
            progressAsyncPairing();
            progressAsyncRelayConnect();
            reapAsync();
            drainOutbox();
            drainRemoteMic();
            deliverIrCurves();
            deliverEqResponses();
            hb.beat("bridge: autoProfile");
            pollAutoProfile();

            // 1. Hang lehúzása a motorból (akkor is, ha nincs kliens, hogy ne torlódjon fel).
            // Körönként legfeljebb a valós időben keletkezett hang kétszerese, és legfeljebb kBridgePullBudget ideig:
            // egy mindig adatot adó forrás sem tudja kiéheztetni a parancsfeldolgozást és a leállítást
            // (hibajelentés 2026-11-19: DSD alatt a végtelen „csend” miatt a híd nem válaszolt, és nem állt le).
            // A lemaradást a lehallgatógyűrű maga kezeli (túl nagy lemaradásnál a friss adatra ugrik).
            if (cb_.pullAudio) {
                hb.beat("bridge: pullAudio");
                const double inSr = cb_.sampleRate ? cb_.sampleRate() : 48000.0;
                const double sr = inSr > 0 ? inSr : 48000.0;
                // Spektrumkérő nélkül a hang elemzés nélkül ürül; a következő kérő üres elemzővel kezd, nem egy régi hanggal
                const bool analyze = std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum; });
                if (analyze && !analyzing) {
                    analyzer = SpectrumAnalyzer(4096, 160);
                    fineAnalyzer = SpectrumAnalyzer(4096, kFineSpectrumBands);
                }
                analyzing = analyze;
                analyzer.setSampleRate(sr);   // a mély sávok decimálásához
                fineActive = std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum && c->spectrumFine; });
                if (fineActive) fineAnalyzer.setSampleRate(sr);
                const auto pullStart = clock::now();
                const double elapsed = std::min(0.25, std::chrono::duration<double>(pullStart - lastPull).count());
                lastPull = pullStart;
                size_t budget = static_cast<size_t>(elapsed * sr * 2.0) + 1;
                size_t got;
                while (budget > 0 && (got = cb_.pullAudio(chunk.data(), std::min(chunk.size() / 2, budget))) > 0) {
                    if (analyzing) analyzer.push(chunk.data(), got);
                    if (fineActive) fineAnalyzer.push(chunk.data(), got);
                    freshAudio = freshAudio || analyzing;
                    budget -= std::min(budget, got);
                    if (clock::now() - pullStart >= kBridgePullBudget) break;
                }
            }
            if (cb_.changeSource) {
                hb.beat("bridge: changeView");
                changeView.update(std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum && c->diff && !c->dead; }), cb_);
            }

            if (!clients_.empty()) {
                const auto now = clock::now();
                const bool wanted = std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum; });
                const bool wantedStereo = std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum && c->spectrumStereo && !c->spectrumFine; });
                if (wanted && freshAudio && now - lastSpectrum >= std::chrono::milliseconds(16)) {
                    const double sr = cb_.sampleRate ? cb_.sampleRate() : 48000.0;
                    analyzer.compute(sr > 0 ? sr : 48000.0, wantedStereo);
                    if (wantedStereo) ++testStereoSpectrumCount_;
                    spectrumMsg = buildSpectrumMessage(analyzer, sr, false);
                    spectrumStereoMsg = wantedStereo ? buildSpectrumMessage(analyzer, sr, true) : std::string();
                    fineMsg.clear();
                    fineStereoMsg.clear();
                    if (fineActive) {
                        const bool st = std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum && c->spectrumFine && c->spectrumStereo; });
                        fineAnalyzer.compute(sr > 0 ? sr : 48000.0, st);
                        fineMsg = buildSpectrumMessage(fineAnalyzer, sr, false);
                        if (st) fineStereoMsg = buildSpectrumMessage(fineAnalyzer, sr, true);
                    }
                    ++spectrumSeq;
                    lastSpectrum = now;
                    freshAudio = false;
                }
                // Mindenki a saját ütemében kapja (pl. a telefon ritkábban): ha még az előzőt sem olvasta, kimarad
                for (auto& c : clients_) {
                    if (c->claimPending) continue;
                    if (!c->spectrum || c->spectrumSeq == spectrumSeq || spectrumMsg.empty() ||
                        now - c->lastSpectrum < std::chrono::milliseconds(c->spectrumMs))
                        continue;
                    const std::string* msgToSend = (c->spectrumStereo && !spectrumStereoMsg.empty()) ? &spectrumStereoMsg : &spectrumMsg;
                    if (c->spectrumFine && !fineMsg.empty()) msgToSend = (c->spectrumStereo && !fineStereoMsg.empty()) ? &fineStereoMsg : &fineMsg;
                    if (c->diff && c->diffSeq != changeView.seq() && !changeView.json().empty()) {
                        std::string withDiff(*msgToSend, 0, msgToSend->size() - 1);   // a záró kapcsos zárójel elé
                        withDiff += ",\"diff\":" + changeView.json() + "}";
                        queueText(*c, withDiff, true);
                        c->diffSeq = changeView.seq();
                    } else {
                        queueText(*c, *msgToSend, true);
                    }
                    c->spectrumSeq = spectrumSeq;
                    c->lastSpectrum = now;
                }
                if (statusNow_ || now - lastStatus >= std::chrono::milliseconds(500)) {
                    statusNow_ = false;
                    hb.beat("bridge: status");
                    // Az élő korlát hangforrás szerinti döntése (M1b) a motorban változott (forrás indult / leállt):
                    // mindenki friss state-et kap (a futó modulmódok és a késés is változhat)
                    if (cb_.liveCap && cb_.liveCapStatus) {
                        std::string sig = cb_.liveCapStatus();
                        // (az első ütemben is: a kliens a híd indulása és az első ütem között is csatlakozhatott)
                        if (sig != lastLiveCapSig_) {
                            lastLiveCapSig_ = std::move(sig);
                            if (!clients_.empty()) broadcast(buildStateMessage("sync"));
                        }
                    }
                    // A lánc késése a váltás után pár tizedmásodperccel éri el az új értéket: a kiírt szám kövesse
                    if (cb_.liveChainDelayMs) {
                        const double ms = cb_.liveChainDelayMs().value_or(-1.0);
                        if (std::abs(ms - lastLiveDelayMs_) > 2.0) {
                            lastLiveDelayMs_ = ms;
                            if (!clients_.empty()) broadcast(buildStateMessage("sync"));
                        }
                    }
                    // A szűrő a háttérben készül: ha nem sikerül, az csak a betöltés utáni állapot után derül ki
                    if (const bool failed = cb_.irFailed && cb_.irFailed(); failed != lastIrFailed_) {
                        lastIrFailed_ = failed;
                        broadcast(buildStateMessage("ir"));
                    }
                    pollLoadAdvisor();
                    std::string media;
                    const std::string status = buildStatusMessage(&media);
                    std::string away = status;   // a nem rendszergazda távoli eszközöké: a szóló film címe nélkül
                    if (const std::string hidden = media::hideFilm(media); hidden != media) away.replace(away.find(media), media.size(), hidden);
                    for (auto& c : clients_)
                        if (!c->claimPending) queueText(*c, isClientAdmin(*c) ? status : away, true);
                    lastStatus = now;
                }
                // a lejátszási cél változott: a helyi kliensek megkapják (legfeljebb 4-szer másodpercenként)
                if (cb_.streamerVersion && cb_.streamerTargetJson && now - lastStreamer >= std::chrono::milliseconds(250)) {
                    lastStreamer = now;
                    const uint64_t v = cb_.streamerVersion();
                    if (v != streamerSent) {
                        streamerSent = v;
                        const std::string t = cb_.streamerTargetJson();
                        for (auto& c : clients_)
                            if (!c->claimPending && !c->remote) queueText(*c, t);   // nem eldobható: az állapotváltás nem veszhet el
                    }
                }
                if (cb_.videoVersion && cb_.videoStateJson && now - lastVideo >= std::chrono::milliseconds(100)) {
                    lastVideo = now;
                    if (const uint64_t v = cb_.videoVersion(); v != videoSent || videoAgain_) {
                        videoSent = v;
                        videoAgain_ = false;
                        const std::string here = cb_.videoStateJson(false, false), away = cb_.videoStateJson(true, false), guest = cb_.videoStateJson(true, true);
                        for (auto& c : clients_)
                            if (!c->claimPending && !c->line) queueText(*c, !c->remote ? here : isClientAdmin(*c) ? away : guest);
                    }
                }
                hb.beat("bridge: commands");
                for (size_t i = 0; i < clients_.size(); ++i) {
                    Client* cp = clients_[i].get();
                    if (cp->dead) continue;
                    if (cp->claimPending && now > cp->claimDeadline) {
                        kill(*cp, "claim időtúllépés");
                        continue;
                    }
                    pumpIncoming(*cp);
                    flush(*cp);
                }
                flushSync();
                removeDead();
            }

            hb.beat("bridge: wait");
            waitForWork(waitSet, roundStart);
        }
        changeView.stop();
    }

    /**
     * A „Mit változtat?” kép a híd szálán: amíg egy kliens sem kéri, a láncon nincs mérőpont, és itt sincs lefoglalt puffer.
     * Legfeljebb 30 kép másodpercenként.
     */
    class ChangeView {
    public:
        void update(bool wanted, const BridgeCallbacks& cb) {
            if (!wanted) {
                stop();
                return;
            }
            const change::ChangeSource src = cb.changeSource();
            if (src.host != host_) {
                stop();
                if (src.host) {
                    host_ = src.host;
                    tap_ = &host_->start();
                    aligner_.start(*tap_);
                    if (!analyzer_) analyzer_ = std::make_unique<change::ChangeAnalyzer>();
                    analyzer_->reset();
                }
            }
            const auto now = std::chrono::steady_clock::now();
            const bool due = now - last_ >= std::chrono::milliseconds(33);
            if (!host_) {
                if (due) publish(std::string("{\"of\":\"chain\",\"st\":\"") + src.state + "\"}", now);
                return;
            }
            aligner_.pump(*tap_, [&](const float* a, const float* b, size_t n, uint32_t sr, bool valid) {
                analyzer_->push(a, b, n, sr, valid);
                fresh_ = true;
            });
            if (!due || !fresh_) return;
            fresh_ = false;
            analyzer_->compute(frame_);
            publish(change::frameJson(frame_), now);
        }
        void stop() {
            if (host_) host_->stop();
            host_ = nullptr;
            aligner_.stop();
            analyzer_.reset();
            json_.clear();
            fresh_ = false;
        }
        uint64_t seq() const { return seq_; }
        const std::string& json() const { return json_; }

    private:
        void publish(std::string json, std::chrono::steady_clock::time_point now) {
            json_ = std::move(json);
            ++seq_;
            last_ = now;
        }
        change::ChangeHost* host_ = nullptr;
        change::ChangeTap* tap_ = nullptr;
        change::ChangeAligner aligner_;
        std::unique_ptr<change::ChangeAnalyzer> analyzer_;
        change::ChangeFrame frame_;
        std::string json_;
        uint64_t seq_ = 0;
        bool fresh_ = false;
        std::chrono::steady_clock::time_point last_{};
    };

    /**
     * Várakozás a következő körig: egy foglalat eseményéig vagy a waker_ jelzéséig, de legfeljebb addig, amíg az időhöz kötött
     * munkák (állapot, jelzés nélküli háttérmunkák) engedik. Ha sok kör követi egymást szinte várakozás nélkül (sűrűn küldő kliens,
     * hibás foglalat), körönként alszik egyet, hogy ne pörögjön. Egy-egy gyors kör után nem: Windowson a legrövidebb alvás is kb. 15 ms.
     */
    void waitForWork(net::PollSet& set, clock::time_point roundStart) {
        constexpr auto kQuickRound = std::chrono::milliseconds(2);
        constexpr int kMaxQuickRounds = 10;
        // Amiről nem jön jelzés, azt a megszokott ütemben nézzük: a spektrum a hang ütemében kell, a relé foglalatai, a
        // félkész kapcsolatok és a futó háttérmunkák nincsenek a várakozásban
        const bool busy = waker_.socket() == net::kInvalidSocket || relayManager_.activeRelayCount() > 0 || !pending_.empty() ||
                          !linePending_.empty() || !pendingPairRequests_.empty() || !asyncWorkers_.empty() || discoveryRunning_.load() ||
                          streamerRunning_ || (measure_ && measure_->busy()) ||
                          std::any_of(clients_.begin(), clients_.end(), [](const auto& c) { return c->spectrum; });
        const int ms = busy ? 5 : clients_.empty() && !bt_.isOpen() ? 50 : 20;
        set.clear();
        set.add(waker_.socket());
        set.add(listener_);
        set.add(remoteListener_);
        set.add(lineTestListener_);
        for (const auto& c : clients_)
            if (!c->dead) set.add(c->sock, c->outPos < c->out.size());
        if (set.wait(ms) < 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        quickRounds_ = clock::now() - roundStart < kQuickRound ? quickRounds_ + 1 : 0;
        if (quickRounds_ > kMaxQuickRounds) std::this_thread::sleep_for(kQuickRound);
    }

    void acceptNew(net::socket_t listener, bool remote) {
        for (int k = 0; k < 4; ++k) {
            sockaddr_in ca{};
#ifdef _WIN32
            int len = sizeof(ca);
#else
            socklen_t len = sizeof(ca);
#endif
            net::socket_t s = net::acceptSocket(listener, reinterpret_cast<sockaddr*>(&ca), &len);
            if (s == net::kInvalidSocket) return;
            // Külön keret a helyi és a hálózati kapcsolatoknak: a hálózatról nem lehet kiszorítani a helyi felületet
            const auto waiting = std::count_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.remote == remote; });
            if (waiting >= (remote ? 4 : 8)) { net::closeSocket(s); continue; }
            net::setNonBlocking(s, true);
            char ipBuf[INET_ADDRSTRLEN] = {0};
            inet_ntop(AF_INET, &ca.sin_addr, ipBuf, sizeof(ipBuf));
            pending_.push_back({ s, remote, {}, clock::now() + std::chrono::seconds(remote ? 5 : 2), std::string(ipBuf) });
        }
    }

    void progressPending() {
        const auto now = clock::now();
        for (size_t i = 0; i < pending_.size();) {
            Pending& p = pending_[i];
            bool done = false, ok = false;
            char buf[2048];
            while (!done) {
                const long long n = net::recvSome(p.sock, buf, sizeof(buf));
                if (n > 0) {
                    p.buf.append(buf, static_cast<size_t>(n));
                    if (p.buf.size() > 8192) done = true;   // túl hosszú fejléc
                    continue;
                }
                if (n == 0 || !net::wouldBlock()) done = true;
                break;
            }
            if (!done && p.buf.find("\r\n\r\n") != std::string::npos) {
                ok = finishHandshake(p);
                done = true;
            } else if (!done && now > p.deadline) {
                done = true;
            }
            if (done) {
                if (!ok && p.sock != net::kInvalidSocket) net::closeSocket(p.sock);
                pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    // ------------------------------------------------------------------ Bluetooth (soros) csatorna
    /** Új soros kapcsolatok: a Bluetooth-szerverről (és tesztben a 127.0.0.1-es tesztportról). */
    void acceptLineConnections() {
        for (int k = 0; k < 4; ++k) {
            net::socket_t s = bt_.acceptOne();
            if (s == net::kInvalidSocket && lineTestListener_ != net::kInvalidSocket) {
                s = net::acceptSocket(lineTestListener_, nullptr, nullptr);
                if (s != net::kInvalidSocket) net::setNonBlocking(s, true);
            }
            if (s == net::kInvalidSocket) return;
            // Zárolás alatt (túl sok hibás token) és túl sok várakozó kapcsolatnál azonnal bont
            if (linePending_.size() >= 4 || btGate_.locked(clock::now())) {
                net::closeSocket(s);
                continue;
            }
            LinePending p;
            p.sock = s;
            p.deadline = clock::now() + std::chrono::seconds(btlink::kHelloTimeoutSeconds);
            linePending_.push_back(std::move(p));
        }
    }

    /** A hitelesítő első sorra váró soros kapcsolatok: határidő, túl hosszú sor, bontás. */
    void progressLinePending() {
        const auto now = clock::now();
        for (size_t i = 0; i < linePending_.size();) {
            LinePending& p = linePending_[i];
            std::vector<std::string> got;
            bool done = false;
            char buf[2048];
            while (!done && got.empty()) {
                const long long n = net::recvSome(p.sock, buf, sizeof(buf));
                if (n > 0) {
                    if (!p.lines.push(buf, static_cast<size_t>(n), got)) done = true;   // túl hosszú sor
                    continue;
                }
                if (n == 0 || !net::wouldBlock()) done = true;
                break;
            }
            if (!done && !got.empty()) {
                finishLineHello(p, got);   // sikernél a socket a klienshez kerül (p.sock érvénytelen lesz)
                done = true;
            } else if (!done && now > p.deadline) {
                done = true;
            }
            if (done) {
                net::closeSocket(p.sock);
                linePending_.erase(linePending_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    /**
     * Az első sor: {"type":"hello","token":…}. Jó tokennél a kapcsolat távoli kliens lesz (ugyanaz jár neki, mint a
     * WebSocketen: "machine", majd "state"); minden más esetben {"type":"auth","ok":false}, és a hívó bontja.
     */
    void finishLineHello(LinePending& p, const std::vector<std::string>& lines) {
        const auto now = clock::now();
        auto refuse = [&](const char* body) {
            const std::string r = btlink::toLine(body);
            net::sendSome(p.sock, r.data(), r.size());
        };
        if (btGate_.locked(now)) { refuse("{\"type\":\"auth\",\"ok\":false}"); return; }
        const btlink::Hello h = btlink::parseHello(lines.front());
        const std::string deviceId = h.ok ? deviceForToken(h.token) : std::string();
        if (deviceId.empty()) {
            refuse("{\"type\":\"auth\",\"ok\":false}");
            if (btGate_.fail(now))
                std::cout << "[WS Bridge] Túl sok hibás token Bluetoothon: " << btlink::kAuthLockSeconds
                          << " másodpercig nem fogad kapcsolatot.\n";
            return;
        }
        if (clients_.size() >= kBridgeMaxClients) { refuse("{\"type\":\"auth\",\"ok\":false,\"error\":\"busy\"}"); return; }
        btGate_.success();

        auto c = std::make_unique<Client>();
        c->sock = p.sock;
        p.sock = net::kInvalidSocket;
        c->remote = true;
        c->line = true;
        c->spectrum = false;   // a spektrum nem megy Bluetoothon
        c->deviceId = deviceId;
        c->deviceName = deviceName(deviceId);
        c->lines = std::move(p.lines);
        Client& cl = *c;
        clients_.push_back(std::move(c));
        updateClientCountsLocked();
        std::cout << "[WS Bridge] Távoli eszköz csatlakozott Bluetoothon: " << cl.deviceName << "\n";

        cur_ = &cl;
        sendText("{\"type\":\"machine\",\"machine\":\"" + machineId() + "\",\"computer\":\"" +
                 jsonEscape(MdnsAnnouncer::computerName()) + "\",\"admin\":" + (curIsAdmin() ? "true" : "false") + "}");   // a gép neve, mint a WebSocketen
        sendText(buildStateMessage());
        for (size_t k = 1; k < lines.size() && !cl.dead; ++k) handleMessage(lines[k]);   // a hello után rögtön jöttek
        cur_ = nullptr;
        broadcastRemoteState();
    }

    void openBt() {
        if (!btEnabled_ || bt_.isOpen()) return;
        btNextCheck_ = clock::now() + std::chrono::seconds(kBtRefreshSeconds);
        if (bt_.open()) {
            std::cout << "[WS Bridge] Bluetooth-csatorna bekapcsolva (RFCOMM, " << btlink::kServiceUuid << ").\n";
            btReported_ = true;
        } else if (btReported_) {
            // Csak állapotváltáskor írjuk ki (a karbantartás 30 mp-enként újra próbálja)
            const std::string why = bt_.lastError();
            std::cout << "[WS Bridge] Bluetooth-csatorna nem érhető el ezen a gépen" << (why.empty() ? "" : " (" + why + ")")
                      << ".\n";
            btReported_ = false;
        }
    }

    /**
     * A Bluetooth-csatorna karbantartása (a hálózati elérés bekapcsolt állapotában, 30 mp-enként): a Windows a gép
     * alvása után elfelejtheti az SDP-bejegyzést, vagy a figyelő socket elromlik, miközben a motor tovább „figyel”.
     * Ilyenkor a telefon nem talál rá. Ezért a bejegyzés időnként megújul; ha az nem sikerül, vagy a socket hibát
     * adott, a csatorna újranyílik (a már csatlakozott telefonok kapcsolata ettől nem bomlik). Ha a rádió nem volt
     * elérhető (pl. kikapcsolt Bluetooth), itt nyílik meg, amikor elérhetővé válik.
     */
    void maintainBt() {
        if (!btEnabled_ || remoteListener_ == net::kInvalidSocket) return;
        const auto now = clock::now();
        const bool broken = bt_.broken();
        if (!broken && now < btNextCheck_) return;
        btNextCheck_ = now + std::chrono::seconds(kBtRefreshSeconds);
        if (!bt_.isOpen()) { openBt(); return; }
        if (!broken && bt_.refresh()) return;
        std::cout << "[WS Bridge] Bluetooth-csatorna újranyitása (" << (broken ? "a figyelő socket hibát adott"
                                                                           : "az SDP-bejegyzés nem újult meg") << ").\n";
        bt_.close();
        openBt();
    }

    void closeBt() {
        for (auto& p : linePending_) net::closeSocket(p.sock);
        linePending_.clear();
        for (auto& c : clients_)
            if (c->line) kill(*c, "Bluetooth-csatorna kikapcsolva");
        bt_.close();
    }

    /** Beérkező sorok egy soros (Bluetooth) kliensről: minden sor egy JSON-üzenet. */
    void pumpLines(Client& c) {
        if (!mayProcess(c)) return;
        char buf[4096];
        std::vector<std::string> got;
        size_t total = 0;
        while (!c.dead) {
            const long long n = net::recvSome(c.sock, buf, sizeof(buf));
            if (n > 0) {
                total += static_cast<size_t>(n);
                if (!c.lines.push(buf, static_cast<size_t>(n), got)) { kill(c, "túl hosszú sor"); return; }
                if (total > (24u << 20)) { kill(c, "túl sok adat"); return; }
                continue;
            }
            if (n != 0 && net::wouldBlock()) break;
            markGone(c, n == 0 ? "kapcsolat bontva" : "olvasási hiba");
            break;
        }
        if (!mayProcess(c)) return;
        const bool drained = c.gone;   // lásd pumpIncoming
        cur_ = &c;
        for (const auto& l : got) {
            if (c.dead) break;
            handleMessage(l);
        }
        cur_ = nullptr;
        if (drained) finishGone(c);
    }

    /**
     * Elutasító HTTP-válasz a kézfogásra. A reason (X-Aqulify-Reason) a távirányítónak mondja meg a pontos okot, hogy
     * érthető üzenetet mutathasson: no-window (a gépen nincs nyitva az ablak, ott kellene jóváhagyni), rejected (a
     * gépen elutasították), busy (túl sok kapcsolat), closed (közben kikapcsolták a hálózati elérést), client
     * (nem az Aqulify Remote alkalmazás).
     */
    static void reply(net::socket_t s, const char* status, const char* reason = nullptr, int retryAfterSec = -1) {
        std::string r = std::string("HTTP/1.1 ") + status + "\r\n";
        if (reason) r += std::string("X-Aqulify-Reason: ") + reason + "\r\n";
        if (retryAfterSec >= 0) r += "Retry-After: " + std::to_string(retryAfterSec) + "\r\n";
        r += "Content-Length: 0\r\nConnection: close\r\n\r\n";
        net::sendSome(s, r.data(), r.size());
    }

    static void replyJson(net::socket_t s, const char* status, const std::string& body) {
        std::string r = std::string("HTTP/1.1 ") + status +
                        "\r\nContent-Type: application/json; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: " +
                        std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        net::sendSome(s, r.data(), r.size());
    }

    /** Headless első beállítás indítása (POST /claim/start): új 4 jegyű kód + hangos felmondás. */
    void handleClaimStart(Pending& p, const std::string& request) {
        if (bridge_detail::requestMethod(request) != "POST") {
            std::string r = "HTTP/1.1 405 Method Not Allowed\r\nAllow: POST\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            net::sendSome(p.sock, r.data(), r.size());
            return;
        }
        // Böngészőből jövő cross-origin kérés elutasítása (Origin fejléccel nem indítható mellékhatás)
        if (!headerValue(request, "origin").empty()) {
            reply(p.sock, "403 Forbidden", "origin");
            return;
        }
        const std::string clientType = bridge_detail::cleanName(bridge_detail::queryParam(request, "client"));
        if (clientType != "aqulify_remote" && clientType != "aqulify_desktop") {
            reply(p.sock, "403 Forbidden", "client");
            return;
        }
        if (!headlessMode_) {
            reply(p.sock, "403 Forbidden", "not-headless");
            return;
        }
        if (!devices_.empty()) {
            reply(p.sock, "409 Conflict", "already-claimed");
            return;
        }
        const auto now = clock::now();
        if (now < claimLockUntil_) {
            const int rem = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(claimLockUntil_ - now).count()) + 1;
            reply(p.sock, "429 Too Many Requests", "locked", rem);
            return;
        }
        if (claimHasStarted_ && claimStartCooldownSec_ > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - claimLastStart_).count();
            if (elapsed < claimStartCooldownSec_) {
                reply(p.sock, "429 Too Many Requests", "cooldown", static_cast<int>(claimStartCooldownSec_ - elapsed));
                return;
            }
        }
        claimHasStarted_ = true;
        claimLastStart_ = now;

        if (isNoAudioFallbackActive()) {
            claimCode_.clear();
            claimUntil_ = clock::time_point{};
            std::cout << "[WS Bridge] Első beállítás elindítva (boot-partíciós hangmentes tartalék aktív).\n";
            replyJson(p.sock, "200 OK", "{\"ok\":true,\"no_audio_fallback\":true,\"expires_sec\":" +
                                        std::to_string(kClaimCodeWindowSeconds) + "}");
            return;
        }

        // Egyszerre csak egy aktív kód: az új /claim/start érvényteleníti az előzőt; soha nem naplózódik
        claimCode_ = bridge_detail::randomDigits(4);
        claimUntil_ = now + std::chrono::seconds(kClaimCodeWindowSeconds);
        const std::string lang = claim_audio::sanitizeLang(bridge_detail::queryParam(request, "lang"));
        if (cb_.speakClaimCode) {
            const std::string codeCopy = claimCode_;
            auto speakFn = cb_.speakClaimCode;
            startAsync([speakFn, codeCopy, lang]() {
                speakFn(codeCopy, lang);
            });
        }
        std::cout << "[WS Bridge] Első beállítás elindítva (4 jegyű hangos kód kiadva).\n";
        replyJson(p.sock, "200 OK", "{\"ok\":true,\"no_audio_fallback\":false,\"expires_sec\":" +
                                    std::to_string(kClaimCodeWindowSeconds) + "}");
    }

    bool handlePushPairRequest(Pending& p, const std::string& key, const std::string& request) {
        // Harmadik féltől származó távirányítók kizárása: csak a hitelesített Aqulify Remote kliens párosítható
        const std::string clientType = bridge_detail::cleanName(bridge_detail::queryParam(request, "client"));
        if (clientType != "aqulify_remote" && clientType != "aqulify_desktop") {
            reply(p.sock, "403 Forbidden", "client");
            return false;
        }

        // Jóváhagyó: a helyi asztali ablak VAGY egy csatlakozott tulajdonos-telefon.
        // Gazdátlan (tulajdonos nélküli) gépen nincs jóváhagyó -> 503 no-window.
        const bool hasApprover = std::any_of(clients_.begin(), clients_.end(), [&](const auto& c) {
            return !c->dead && !c->claimPending && (!c->remote || isClientOwner(*c));
        });
        if (!hasApprover) {
            reply(p.sock, "503 Service Unavailable", "no-window");
            return false;
        }
        if (clock::now() < pairLockUntil_) {
            reply(p.sock, "429 Too Many Requests");
            return false;
        }
        if (pendingPairRequests_.size() >= kMaxPendingPairRequests) {
            reply(p.sock, "429 Too Many Requests");
            return false;
        }

        const std::string rawName = bridge_detail::queryParam(request, "name");
        std::string name = bridge_detail::cleanName(rawName);
        if (name.empty()) name = aq_i18n::tr(aq_i18n::Msg::ws_remoteDevice);
        const std::string tier = bridge_detail::cleanName(bridge_detail::queryParam(request, "tier"));

        const std::string reqId = "req_" + bridge_detail::randomHex(4);

        PendingPairRequest pr;
        pr.requestId = reqId;
        pr.deviceName = name;
        pr.clientIp = p.clientIp;
        pr.clientType = clientType;
        pr.tier = tier;
        pr.app = cleanAppId(bridge_detail::queryParam(request, "app"));
        pr.sock = p.sock;
        pr.secWebSocketKey = key;
        pr.deadline = clock::now() + std::chrono::seconds(kPairRequestTimeoutSeconds);

        p.sock = net::kInvalidSocket;
        pendingPairRequests_.push_back(std::move(pr));

        std::string notice = "{\"type\":\"pair_request\",\"requestId\":\"" + reqId +
                             "\",\"name\":\"" + media::jsonEscape(name) +
                             "\",\"ip\":\"" + media::jsonEscape(p.clientIp) + "\"";
        if (!clientType.empty()) notice += ",\"client\":\"" + media::jsonEscape(clientType) + "\"";
        if (!tier.empty()) notice += ",\"tier\":\"" + media::jsonEscape(tier) + "\"";
        notice += "}";

        for (auto& c : clients_) {
            if (!c->dead && !c->claimPending && (!c->remote || isClientOwner(*c))) queueText(*c, notice);
        }
        std::cout << "[WS Bridge] Párosítási kérelem: " << name << " (" << p.clientIp << ", " << reqId << ")\n";
        return true;
    }

    void progressPendingPairRequests() {
        const auto now = clock::now();
        for (size_t i = 0; i < pendingPairRequests_.size();) {
            auto& pr = pendingPairRequests_[i];
            const bool expired = (now > pr.deadline);
            char peekBuf[1];
            const long long n = net::recvSome(pr.sock, peekBuf, sizeof(peekBuf));
            const bool disconnected = (n == 0 || (n < 0 && !net::wouldBlock()));

            if (expired || disconnected) {
                if (expired) reply(pr.sock, "408 Request Timeout");
                net::closeSocket(pr.sock);
                const std::string cancelMsg = "{\"type\":\"pair_cancel\",\"requestId\":\"" + pr.requestId + "\"}";
                for (auto& c : clients_)
                    if (!c->dead && !c->claimPending && (!c->remote || isClientOwner(*c))) queueText(*c, cancelMsg);
                pendingPairRequests_.erase(pendingPairRequests_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    /** A kézfogás befejezése; true: a kapcsolat kliens lett (a socket hozzá került). */
    bool finishHandshake(Pending& p) {
        const std::string& request = p.buf;
        const std::string reqPath = bridge_detail::requestPath(request);
        if (p.remote && remoteListener_ == net::kInvalidSocket) {   // közben kikapcsolták
            reply(p.sock, "503 Service Unavailable", "closed");
            return false;
        }
        // A hálózati elérés a telefonos appnak és a másik gépnek szól; ezek nem küldenek Origint, a böngészők mindig
        if (p.remote && !headerValue(request, "origin").empty()) {
            if (!remoteBrowserLogged_) {
                remoteBrowserLogged_ = true;   // futásonként egyszer
                std::cout << "[WS Bridge] Böngészőből érkező hálózati kérés elutasítva: csak az Aqulify telefonos alkalmazása és egy másik gép Aqulify-a csatlakozhat.\n";
            }
            reply(p.sock, "403 Forbidden", "origin");
            return false;
        }
        // Headless első beállítás indítása: sima HTTP POST /claim/start (nem WebSocket)
        if (p.remote && reqPath == "/claim/start") {
            handleClaimStart(p, request);
            return false;
        }

        const std::string key = headerValue(request, "sec-websocket-key");
        if (key.empty()) {
            reply(p.sock, "426 Upgrade Required");
            return false;
        }

        std::string deviceId, issuedToken;
        if (p.remote) {
            // A helyi hálózatról csak párosított eszköz (token), érvényes párosító kód vagy gazdátlan claim fogadható el
            const std::string token = bridge_detail::queryParam(request, "token");
            const std::string code = bridge_detail::queryParam(request, "pair");
            const std::string claim = bridge_detail::queryParam(request, "claim");
            if (!token.empty()) {
                deviceId = deviceForToken(token);
                if (deviceId.empty()) { reply(p.sock, "401 Unauthorized"); return false; }
            } else if (claim == "1") {
                const std::string clientType = bridge_detail::cleanName(bridge_detail::queryParam(request, "client"));
                if (clientType != "aqulify_remote" && clientType != "aqulify_desktop") {
                    reply(p.sock, "403 Forbidden", "client");
                    return false;
                }
                if (!headlessMode_) {
                    reply(p.sock, "403 Forbidden", "not-headless");
                    return false;
                }
                if (!devices_.empty()) {
                    reply(p.sock, "409 Conflict", "already-claimed");
                    return false;
                }
                const auto now = clock::now();
                if (now < claimLockUntil_) {
                    const int rem = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(claimLockUntil_ - now).count()) + 1;
                    reply(p.sock, "429 Too Many Requests", "locked", rem);
                    return false;
                }
                if (clients_.size() >= kBridgeMaxClients) {
                    reply(p.sock, "503 Service Unavailable", "busy");
                    return false;
                }
                const std::string magicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
                const std::string acceptKey = Base64::encode(Sha1::hash(key + magicGuid));
                auto c = std::make_unique<Client>();
                c->sock = p.sock;
                c->remote = true;
                c->spectrum = false;
                c->claimPending = true;
                c->claimDeadline = now + std::chrono::seconds(kClaimSubmitTimeoutSeconds);
                c->pendingName = bridge_detail::cleanName(bridge_detail::queryParam(request, "name"));
                c->pendingApp = cleanAppId(bridge_detail::queryParam(request, "app"));
                c->out = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
                net::setNoDelay(c->sock);
                clients_.push_back(std::move(c));
                updateClientCountsLocked();
                return true;
            } else if (!code.empty()) {
                // Harmadik féltől származó távirányítók kizárása: csak a hitelesített Aqulify Remote kliens párosítható
                const std::string clientType = bridge_detail::cleanName(bridge_detail::queryParam(request, "client"));
                if (clientType != "aqulify_remote" && clientType != "aqulify_desktop") {
                    reply(p.sock, "403 Forbidden", "client");
                    return false;
                }
                if (code == "request") {
                    return handlePushPairRequest(p, key, request);
                }
                const int r = tryPair(code, bridge_detail::queryParam(request, "name"), deviceId, issuedToken,
                                      cleanAppId(bridge_detail::queryParam(request, "app")));
                if (r != 0) { reply(p.sock, r == 429 ? "429 Too Many Requests" : "401 Unauthorized"); return false; }
            } else {
                reply(p.sock, "401 Unauthorized");
                return false;
            }
        } else if (const OriginCheck oc = checkOrigin(headerValue(request, "origin"));
                   oc != OriginCheck::Trusted && !(oc == OriginCheck::NeedsKey && localKeyMatches(request))) {
            // Csak a saját felület csatlakozhat
            if (oc == OriginCheck::NeedsKey && !keyRefusalLogged_) {
                keyRefusalLogged_ = true;   // futásonként egyszer: a felület folyamatosan újrapróbálja
                std::cout << "[WS Bridge] Egy felület nem csatlakozhatott, mert nem ismeri a helyi kulcsot. Zárd be, és nyisd meg újra az Aqulify ablakát.\n";
            }
            reply(p.sock, "403 Forbidden");
            return false;
        }

        if (!p.remote && reqPath == "/relay") {
            const std::string targetId = bridge_detail::queryParam(request, "target");
            const std::string magicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
            const std::string acceptKey = Base64::encode(Sha1::hash(key + magicGuid));
            std::string acceptResponse = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                         "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
            net::sendSome(p.sock, acceptResponse.data(), acceptResponse.size());

            // Másolat a zár alatt: egy közben futó párosítás átrendezheti a céllistát
            RemoteTarget targetCopy;
            if (!relayManager_.findTarget(targetId, targetCopy)) {
                relay_detail::sendWsTextFrame(p.sock, "{\"type\":\"relay_error\",\"reason\":\"not_found\"}");
                net::closeSocket(p.sock);
                p.sock = net::kInvalidSocket;
                return true;
            }

            net::socket_t localSock = p.sock;
            p.sock = net::kInvalidSocket;

            startAsync([this, localSock, targetCopy]() {
                std::string leftover, err;
                net::socket_t remSock = net::kInvalidSocket;
                try {
                    remSock = relayManager_.connectTarget(targetCopy, leftover, err);
                } catch (const std::exception& e) {   // a kérő a meglévő relay_error "failed" választ kapja
                    logWorkerException("relay-kapcsolódás", e.what());
                    err = "failed";
                } catch (...) {
                    logWorkerException("relay-kapcsolódás", nullptr);
                    err = "failed";
                }
                if (remSock == net::kInvalidSocket) {
                    std::string reason = (err == "unauthorized") ? "unauthorized" : "failed";
                    relay_detail::sendWsTextFrame(localSock, "{\"type\":\"relay_error\",\"reason\":\"" + reason + "\"}");
                    net::closeSocket(localSock);
                } else {
                    std::lock_guard<std::mutex> lk(asyncRelayMtx_);
                    pendingRelayBridges_.push_back({localSock, remSock, targetCopy.id, leftover});
                }
            });

            return true;
        }

        if (clients_.size() >= kBridgeMaxClients) {
            // Helyi felületnek helyet csinálunk (a legrégebbi helyi kapcsolat bomlik, pl. egy újratöltött ablaké)
            auto oldest = std::find_if(clients_.begin(), clients_.end(), [](const auto& c) { return !c->remote; });
            if (p.remote || oldest == clients_.end()) { reply(p.sock, "503 Service Unavailable", "busy"); return false; }
            kill(**oldest, "új felület csatlakozott");
            removeDead();
        }

        const std::string magicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        const std::string acceptKey = Base64::encode(Sha1::hash(key + magicGuid));
        auto c = std::make_unique<Client>();
        c->sock = p.sock;
        c->remote = p.remote;
        c->keyed = !p.remote && localKeyMatches(request);
        c->deviceId = deviceId;
        c->deviceName = deviceName(deviceId);
        c->out = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
        net::setNoDelay(c->sock);
        Client& cl = *c;
        clients_.push_back(std::move(c));
        updateClientCountsLocked();
        if (cl.remote) std::cout << "[WS Bridge] Távoli eszköz csatlakozott: " << cl.deviceName << "\n";
        else std::cout << "[WS Bridge] Grafikus felület csatlakozott.\n";

        cur_ = &cl;
        // A gép neve is megy: a telefon QR-kódos párosítás után is meg tudja különböztetni a gépeket
        const std::string computer = jsonEscape(MdnsAnnouncer::computerName());
        if (!issuedToken.empty())
            sendText("{\"type\":\"paired\",\"id\":\"" + cl.deviceId + "\",\"token\":\"" + issuedToken +
                     "\",\"machine\":\"" + machineId() + "\",\"computer\":\"" + computer + "\",\"admin\":" +
                     (curIsAdmin() ? "true" : "false") + ",\"owner\":" + (curIsOwner() ? "true" : "false") + "}");
        else if (cl.remote)
            sendText("{\"type\":\"machine\",\"machine\":\"" + machineId() + "\",\"computer\":\"" + computer +
                     "\",\"admin\":" + (curIsAdmin() ? "true" : "false") +
                     ",\"owner\":" + (curIsOwner() ? "true" : "false") + "}");
        sendText(buildStateMessage());
        if (cb_.videoStateJson) sendText(cb_.videoStateJson(cl.remote, !curIsAdmin()));
        cur_ = nullptr;
        if (cl.remote) broadcastRemoteState();   // a helyi felület látja, hogy az eszköz csatlakozott
        return true;
    }

    enum class OriginCheck { Trusted, NeedsKey, Refused };

    /**
     * Honnan jött a helyi kapcsolat. Magában elég: nincs Origin (nem böngésző), a Windows ablak virtuális gépneve,
     * localhost. A fájlból betöltött felület eredete nem azonosítja a lapot: ahhoz a helyi kulcs is kell (bridge_key.hpp).
     */
    static OriginCheck checkOrigin(std::string o) {
        for (auto& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (o.empty() || o == "https://aqulify.local") return OriginCheck::Trusted;
        if (o == "null" || o.rfind("file://", 0) == 0) return OriginCheck::NeedsKey;
        for (const char* host : { "http://127.0.0.1", "http://localhost", "http://[::1]" }) {
            const std::string h = host;
            if (o == h || (o.rfind(h + ":", 0) == 0)) return OriginCheck::Trusted;
        }
        return OriginCheck::Refused;
    }

    /** A kérés „key” paramétere a motor helyi kulcsa-e. Kulcs nélküli motornál soha nem igaz. */
    bool localKeyMatches(const std::string& request) const {
        const std::string want = cb_.localKey ? cb_.localKey() : std::string();
        return bridge_key::valid(want) && bridge_detail::sameSecret(bridge_detail::queryParam(request, "key"), want);
    }

    static std::string headerValue(const std::string& req, const std::string& nameLower) {
        size_t pos = 0;
        while (pos < req.size()) {
            size_t eol = req.find("\r\n", pos);
            if (eol == std::string::npos) eol = req.size();
            std::string line = req.substr(pos, eol - pos);
            size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::string name = line.substr(0, colon);
                for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (name == nameLower) {
                    std::string v = line.substr(colon + 1);
                    const size_t a = v.find_first_not_of(" \t");
                    const size_t b = v.find_last_not_of(" \t");
                    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
                }
            }
            pos = eol + 2;
        }
        return {};
    }

    /** A kapcsolat bontásra jelölése (a ciklus végén záródik; addig a kliens nem kap és nem küld semmit). */
    void kill(Client& c, const char* why) {
        if (c.dead) return;
        c.dead = true;
        c.why = why;
        if (syncSource_ == &c) syncSource_ = nullptr;
        if (qualitySyncClient_ == &c) { qualitySyncClient_ = nullptr; qualitySyncPending_ = false; }
    }

    /**
     * A túloldal bontott: a kiküldendő adat eldobható, de a már megérkezett üzenetek még nem (egy állítás utáni azonnali
     * ablakzárásnál az utolsó beállítás és a profil mentése is itt van). Biztonsági okú bontás továbbra is kill().
     */
    void markGone(Client& c, const char* why) {
        if (c.dead || c.gone) return;
        c.gone = true;
        c.goneWhy = why;
        c.out.clear();
        c.outPos = 0;
    }

    /** Feldolgozhatók-e a kliens üzenetei? Aki hitelesítés (claim) közben bontott, annak semmi nem jár. */
    bool mayProcess(Client& c) {
        if (c.gone && c.claimPending) kill(c, c.goneWhy);
        return !c.dead;
    }

    /** A bontott kapcsolat lezárása, miután a megérkezett üzenetei sorra kerültek. */
    void finishGone(Client& c) {
        if (c.gone) kill(c, c.goneWhy);
    }

    void removeDead() {
        bool remoteGone = false;
        bool remoteMicGone = false;
        bool piDisplayGone = false;
        for (auto it = clients_.begin(); it != clients_.end();) {
            Client& c = **it;
            if (!c.dead) { ++it; continue; }
            net::closeSocket(c.sock);
            // K2: a telefon mikrofonjai kikerülnek; a futó felvétele "gone" hibával áll le
            if (remoteMic_ && remoteMic_->dropClient(c.serial)) remoteMicGone = true;
            if (c.piDisplay) piDisplayGone = true;
            if (c.remote) {
                std::cout << "[WS Bridge] Távoli eszköz lecsatlakozott: " << c.deviceName << " (" << c.why << ").\n";
                remoteGone = true;
            } else {
                std::cout << "[WS Bridge] Grafikus felület lecsatlakozott (" << c.why << ").\n";
                if (c.keyed && cb_.videoHostGone) cb_.videoHostGone(c.serial);
            }
            it = clients_.erase(it);
        }
        updateClientCountsLocked();
        if (remoteGone) broadcastRemoteState();
        if (remoteMicGone && measure_) broadcast(measure_->listInputsJson());
        if (piDisplayGone && !hasPiDisplay()) broadcastDisplayState();
    }

    /** Kiküldés a sorból, amennyi most blokkolás nélkül elfér (a többit a következő körben). */
    void flush(Client& c) {
        while (!c.dead && !c.gone && c.outPos < c.out.size()) {
            const long long n = net::sendSome(c.sock, c.out.data() + c.outPos, c.out.size() - c.outPos);
            if (n > 0) { c.outPos += static_cast<size_t>(n); continue; }
            if (n < 0 && net::wouldBlock()) return;
            markGone(c, "küldési hiba");
            return;
        }
        c.out.clear();
        c.outPos = 0;
    }

    /**
     * @param droppable true = eldobható (spektrum/státusz) keret: ha a kliens épp nem olvas (pl. nyitott
     *        párbeszédablak, háttérbe tett ablak, lassú hálózat), kihagyjuk, és NEM bontjuk a kapcsolatot.
     */
    void queueFrame(Client& c, uint8_t opcode, const std::string& payload, bool droppable = false) {
        if (c.dead || c.gone) return;
        if (droppable && c.outPos < c.out.size()) return;
        if (c.line) {
            // Soros (Bluetooth) kliens: csak szöveges üzenet megy, soronként egy (bináris, ping- és close-keret nincs)
            if (opcode != 0x1) return;
            c.out += btlink::toLine(payload);
            if (c.out.size() - c.outPos > kBridgeMaxQueuedBytes) { kill(c, "a kliens nem olvas"); return; }
            flush(c);
            return;
        }
        std::string& f = c.out;
        f.push_back(static_cast<char>(0x80 | opcode));
        const uint64_t len = payload.size();
        if (len <= 125) {
            f.push_back(static_cast<char>(len));
        } else if (len <= 0xFFFF) {
            f.push_back(126);
            f.push_back(static_cast<char>((len >> 8) & 0xFF));
            f.push_back(static_cast<char>(len & 0xFF));
        } else {
            f.push_back(127);
            for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((len >> (8 * i)) & 0xFF));
        }
        f += payload;
        if (f.size() - c.outPos > kBridgeMaxQueuedBytes) { kill(c, "a kliens nem olvas"); return; }
        flush(c);
    }

    void queueText(Client& c, const std::string& text, bool droppable = false) { queueFrame(c, 0x1, text, droppable); }

    /** Válasz annak a kliensnek, akinek az üzenetét éppen feldolgozzuk. */
    void sendFrame(uint8_t opcode, const std::string& payload, bool droppable = false) {
        if (cur_) queueFrame(*cur_, opcode, payload, droppable);
    }
    void sendText(const std::string& text, bool droppable = false) { sendFrame(0x1, text, droppable); }

    /** Mindenkinek (except: kivéve ezt a klienst). */
    void broadcast(const std::string& text, const Client* except = nullptr) {
        for (auto& c : clients_)
            if (c.get() != except) queueText(*c, text);
    }

    /** Érvényes Pi-nézet gép-azonosító-e (vu | reel | tt). */
    static bool isValidPiMachine(const std::string& m) {
        return m == "vu" || m == "reel" || m == "tt";
    }

    /** Van-e legalább egy élő, Pi-nézetként bejelentkezett kliens. */
    bool hasPiDisplay() const {
        return std::any_of(clients_.begin(), clients_.end(),
                           [](const auto& c) { return !c->dead && !c->gone && !c->claimPending && c->piDisplay; });
    }

    /** A `display` mező változásakor minden élő, hitelesített kliens azonnal friss `state` üzenetet kap. */
    void broadcastDisplayState() {
        const std::string stateMsg = buildStateMessage("sync");
        for (auto& c : clients_) {
            if (!c->dead && !c->gone && !c->claimPending) queueText(*c, stateMsg);
        }
    }

    /**
     * Egy kliens módosította a beállításokat: a többiek rövid késleltetéssel (összevonva) megkapják az új
     * állapotot ("sync"), így a felület és a távirányító egyszerre is használható.
     */
    void markSync(bool presets = false) {
        if (clients_.size() < 2) return;
        if (!syncPending_) {
            syncPending_ = true;
            syncSource_ = cur_;
        } else if (syncSource_ != cur_) {
            syncSource_ = nullptr;   // több kliens is módosított: mindenki megkapja
        }
        syncPresets_ = syncPresets_ || presets;
        lastChange_ = clock::now();
    }

    void markQualitySync(int zone) {
        if (!cur_) return;
        if (qualitySyncPending_ && qualitySyncClient_ && qualitySyncClient_ != cur_) {
            if (!qualitySyncClient_->dead && !qualitySyncClient_->gone && !qualitySyncClient_->claimPending)
                queueText(*qualitySyncClient_, buildStateMessage("sync", false, qualitySyncZone_));
        }
        qualitySyncPending_ = true;
        qualitySyncClient_ = cur_;
        qualitySyncZone_ = zone;
        lastQualityChange_ = clock::now();
    }

    void flushSync() {
        const auto now = clock::now();
        if (syncPending_ && now - lastChange_ >= std::chrono::milliseconds(120)) {
            syncPending_ = false;
            const Client* skip = syncSource_;
            if (qualitySyncPending_ && qualitySyncZone_ == 0 && qualitySyncClient_ == syncSource_) {
                skip = nullptr;
                qualitySyncPending_ = false;
                qualitySyncClient_ = nullptr;
            }
            broadcast(buildStateMessage("sync", syncPresets_), skip);
            syncPresets_ = false;
            syncSource_ = nullptr;
        }
        if (qualitySyncPending_ && now - lastQualityChange_ >= std::chrono::milliseconds(120)) {
            qualitySyncPending_ = false;
            Client* target = qualitySyncClient_;
            const int z = qualitySyncZone_;
            qualitySyncClient_ = nullptr;
            if (target && !target->dead && !target->gone && !target->claimPending)
                queueText(*target, buildStateMessage("sync", false, z));
        }
    }

    /** Beérkező WebSocket keretek feldolgozása (töredezett TCP olvasással is). */
    void pumpIncoming(Client& c) {
        if (c.line) { pumpLines(c); return; }
        if (!mayProcess(c)) return;
        char buf[4096];
        while (!c.dead) {
            const long long n = net::recvSome(c.sock, buf, sizeof(buf));
            if (n > 0) {
                c.rx.append(buf, static_cast<size_t>(n));
                if (c.rx.size() > (24u << 20)) { kill(c, "túl nagy üzenet"); return; }
                continue;
            }
            if (n != 0 && net::wouldBlock()) break;
            markGone(c, n == 0 ? "kapcsolat bontva" : "olvasási hiba");
            break;
        }
        if (!mayProcess(c)) return;
        // Ha csak a feldolgozás közben, egy válasz küldésekor derül ki a bontás, a socketben még lehet frissen érkezett
        // üzenet: a lezárás a következő körre marad
        const bool drained = c.gone;

        cur_ = &c;
        while (!c.dead) {
            if (c.rx.size() < 2) break;
            const uint8_t b0 = static_cast<uint8_t>(c.rx[0]);
            const uint8_t b1 = static_cast<uint8_t>(c.rx[1]);
            const uint8_t opcode = b0 & 0x0F;
            const bool fin = (b0 & 0x80) != 0;
            const bool masked = (b1 & 0x80) != 0;
            uint64_t len = b1 & 0x7F;
            size_t hdr = 2;
            if (len == 126) {
                if (c.rx.size() < 4) break;
                len = (static_cast<uint8_t>(c.rx[2]) << 8) | static_cast<uint8_t>(c.rx[3]);
                hdr = 4;
            } else if (len == 127) {
                if (c.rx.size() < 10) break;
                len = 0;
                for (int i = 0; i < 8; ++i) len = (len << 8) | static_cast<uint8_t>(c.rx[2 + i]);
                hdr = 10;
            }
            if (len > (20u << 20)) { kill(c, "túl nagy keret"); break; }
            const size_t maskLen = masked ? 4 : 0;
            if (c.rx.size() < hdr + maskLen + len) break;

            std::string payload = c.rx.substr(hdr + maskLen, static_cast<size_t>(len));
            if (masked) {
                const char* m = c.rx.data() + hdr;
                for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= m[i % 4];
            }
            c.rx.erase(0, hdr + maskLen + static_cast<size_t>(len));

            // Töredezett üzenetek (a böngésző a nagy bináris üzeneteket több keretben küldheti)
            if ((opcode == 0x1 || opcode == 0x2) && !fin) {
                c.fragOpcode = opcode;
                c.frag = std::move(payload);
                continue;
            }
            if (opcode == 0x0) {
                if (c.fragOpcode == 0) continue; // váratlan folytatás: eldobjuk
                c.frag += payload;
                if (c.frag.size() > (24u << 20)) { kill(c, "túl nagy üzenet"); break; }
                if (!fin) continue;
                const uint8_t op = c.fragOpcode;
                c.fragOpcode = 0;
                std::string full = std::move(c.frag);
                c.frag.clear();
                if (op == 0x1) handleMessage(full);
                else handleBinary(full);
                continue;
            }
            switch (opcode) {
                case 0x1: handleMessage(payload); break;       // szöveg
                case 0x2: handleBinary(payload); break;        // bináris (IR feltöltés)
                case 0x8: sendFrame(0x8, ""); flush(c); kill(c, "close keret"); break;
                case 0x9: sendFrame(0xA, payload); break;      // ping -> pong
                default: break;                                 // bináris / folytatás: figyelmen kívül
            }
        }
        cur_ = nullptr;
        if (drained) finishGone(c);
    }

    // ------------------------------------------------------------------ távoli elérés (párosítás)
    std::string deviceName(const std::string& id) const {
        for (const auto& d : devices_)
            if (d.id == id) return d.name.empty() ? id : d.name;
        return id;
    }

    std::string deviceForToken(const std::string& token) {
        if (token.size() != 64 || !bridge_detail::isHex(token)) return {};
        const std::string h = bridge_detail::sha1Hex(token);
        for (auto& d : devices_) {
            if (!bridge_detail::sameSecret(d.hash, h)) continue;
            d.last = static_cast<long long>(std::time(nullptr));
            saveRemoteConfig();
            return d.id;
        }
        return {};
    }

    /** Párosítás a motor által mutatott kóddal: 0 = siker, 401 = hibás vagy lejárt kód, 429 = túl sok próbálkozás. */
    int tryPair(const std::string& code, const std::string& name, std::string& outId, std::string& outToken,
                const std::string& app = "") {
        const auto now = clock::now();
        if (now < pairLockUntil_) return 429;
        if (now >= pairUntil_) {
            nextPairAdmin_ = false;
            pairCode_.clear();
            return 401;   // párosítani csak a kód megjelenítése után néhány percig lehet
        }
        if (pairCode_.empty() || !bridge_detail::sameSecret(code, pairCode_)) {
            if (++pairFails_ >= 5) {
                // Kódpróbálgatás ellen: új kód, és egy percig nincs párosítás
                pairFails_ = 0;
                pairLockUntil_ = now + std::chrono::seconds(60);
                pairCode_ = bridge_detail::randomDigits(6);   // új kód, de a párosítási idő nem hosszabbodik
                std::cout << "[WS Bridge] Új párosító kód: " << pairCode_ << "\n";
                std::cout << "[WS Bridge] Túl sok hibás párosító kód: a párosítás egy percig szünetel.\n";
                broadcastRemoteState();
            }
            return 401;
        }
        RemoteDevice d;
        d.id = bridge_detail::randomHex(4);
        d.name = bridge_detail::cleanName(name);
        d.app = app;
        outToken = bridge_detail::randomHex(32);
        d.hash = bridge_detail::sha1Hex(outToken);
        d.admin = nextPairAdmin_;
        nextPairAdmin_ = false;
        d.created = d.last = static_cast<long long>(std::time(nullptr));
        outId = d.id;
        pairFails_ = 0;
        pairCode_.clear();   // egy kód egy párosításra jó; a következőhöz újat kell kérni
        pairUntil_ = now;
        addDevice(d);
        std::cout << "[WS Bridge] Új eszköz párosítva: " << deviceName(d.id) << "\n";
        return 0;
    }

    /** Új párosító kód, amely a következő néhány percben használható. */
    void newPairCode(bool admin = false) {
        nextPairAdmin_ = admin;
        pairCode_ = bridge_detail::randomDigits(6);
        pairUntil_ = clock::now() + std::chrono::seconds(kPairWindowSeconds);
        std::cout << "[WS Bridge] Párosító kód: " << pairCode_ << " (" << kPairWindowSeconds / 60 << " percig érvényes)\n";
    }

    bool openRemoteListener() {
        closeRemoteListener();
        for (int i = 0; i < kRemotePortCount; ++i) {
            const int port = remotePort_ + i;
            remoteListener_ = openListener(INADDR_ANY, port);
            if (remoteListener_ == net::kInvalidSocket) continue;
            remoteListenPort_ = port;
            std::cout << "[WS Bridge] Hálózati elérés bekapcsolva: 0.0.0.0:" << port << "\n";
            mdnsAnnouncer_.start(port, "", bridge_detail::localAddresses(), machineId(), isClaimable());
            openBt();   // a Bluetooth-csatorna csak bekapcsolt hálózati elérésnél fut
            return true;
        }
        std::cerr << "[WS Bridge] A hálózati elérés portjai (" << remotePort_ << "–" << remotePort_ + kRemotePortCount - 1
                  << ") foglaltak.\n";
        return false;
    }

    void closeRemoteListener(bool quiet = false) {
        mdnsAnnouncer_.stop();
        for (auto& pr : pendingPairRequests_) {
            reply(pr.sock, "503 Service Unavailable", "closed");
            net::closeSocket(pr.sock);
        }
        pendingPairRequests_.clear();
        nextPairAdmin_ = false;
        pairCode_.clear();
        closeBt();
        if (remoteListener_ == net::kInvalidSocket) return;
        net::closeSocket(remoteListener_);
        remoteListener_ = net::kInvalidSocket;
        remoteListenPort_ = 0;
        for (auto& c : clients_)
            if (c->remote) kill(*c, "hálózati elérés kikapcsolva");
        if (!quiet) std::cout << "[WS Bridge] Hálózati elérés kikapcsolva.\n";
    }

    /** A setRemoteAtStart kérése (a hívó szálán, a híd szála előtt; kliens még nincs). saved: volt-e mentett beállítás. */
    void applyRemoteAtStart(bool saved) {
        remoteStartedAsNew_ = remoteAtStart_ == RemoteAtStart::OnIfNew && !saved;
        if (remoteAtStart_ != RemoteAtStart::On && !remoteStartedAsNew_) return;
        if (remoteEnabled_ && remoteListener_ != net::kInvalidSocket) return;
        remoteEnabled_ = true;
        if (openRemoteListener() && remoteAtStart_ == RemoteAtStart::On && !headlessMode_) newPairCode();
        saveRemoteConfig();
    }

    /** Hamis: nincs mentett beállítás. */
    bool loadRemoteConfig() {
        if (!cb_.loadRemote) return false;
        json::Value v;
        const std::string doc = cb_.loadRemote();
        if (doc.empty()) return false;
        if (!json::parse(doc, v) || v.type != json::Value::Type::Object) return true;
        remoteEnabled_ = num(v, "enabled", 0.0) != 0.0;
        btEnabled_ = num(v, "bluetooth", 1.0) != 0.0;
        if (const json::Value* m = v.get("machine")) {
            const std::string id = m->stringOr("");
            if (id.size() == 16 && bridge_detail::isHex(id)) machineId_ = id;
        }
        remotePort_ = std::clamp(static_cast<int>(num(v, "port", kRemotePortFirst)), 1024, 65535 - kRemotePortCount);
        if (const json::Value* list = v.get("devices"); list && list->type == json::Value::Type::Array) {
            for (const auto& e : list->arr) {
                RemoteDevice d;
                d.id = e.get("id") ? e.get("id")->stringOr("") : "";
                d.name = bridge_detail::cleanName(e.get("name") ? e.get("name")->stringOr("") : "");
                d.hash = e.get("hash") ? e.get("hash")->stringOr("") : "";
                d.app = cleanAppId(e.get("app") ? e.get("app")->stringOr("") : "");
                d.created = static_cast<long long>(num(e, "created", 0.0));
                d.last = static_cast<long long>(num(e, "last", 0.0));
                d.admin = num(e, "admin", 0.0) != 0.0;
                d.owner = num(e, "owner", 0.0) != 0.0;
                d.ver = vercheck::cleanClientVersion(e.get("ver") ? e.get("ver")->stringOr("") : "");
                d.platform = vercheck::cleanPlatform(e.get("platform") ? e.get("platform")->stringOr("") : "");
                if (bridge_detail::isHex(d.id) && d.hash.size() == 40 && bridge_detail::isHex(d.hash)) devices_.push_back(d);
            }
        }
        bool needSave = false;
        if (machineId_.empty()) {   // régebbi beállítás: az azonosító most jön létre, és megmarad
            machineId();
            needSave = true;
        }
        // Migráció: régi remote.json-nál nincs owner mező -> legrégebbi admin, vagy ha nincs admin, legrégebbi eszköz
        if (!devices_.empty() && std::none_of(devices_.begin(), devices_.end(), [](const RemoteDevice& d) { return d.owner; })) {
            size_t bestIdx = devices_.size();
            for (size_t i = 0; i < devices_.size(); ++i) {
                if (!devices_[i].admin) continue;
                if (bestIdx == devices_.size() || devices_[i].created < devices_[bestIdx].created) bestIdx = i;
            }
            if (bestIdx == devices_.size()) {
                bestIdx = 0;
                for (size_t i = 1; i < devices_.size(); ++i) {
                    if (devices_[i].created < devices_[bestIdx].created) bestIdx = i;
                }
            }
            devices_[bestIdx].owner = true;
            devices_[bestIdx].admin = true;
            needSave = true;
        }
        if (needSave) saveRemoteConfig();
        if (remoteEnabled_) openRemoteListener();
        return true;
    }

    void saveRemoteConfig() {
        if (!cb_.saveRemote) return;
        std::string s = "{\"enabled\":";
        s += remoteEnabled_ ? "true" : "false";
        s += ",\"bluetooth\":";
        s += btEnabled_ ? "true" : "false";
        s += ",\"port\":" + std::to_string(remotePort_) + ",\"machine\":\"" + machineId() + "\",\"devices\":[";
        for (size_t i = 0; i < devices_.size(); ++i) {
            const auto& d = devices_[i];
            if (i) s += ',';
            s += "{\"id\":\"" + d.id + "\",\"name\":\"" + jsonEscape(d.name) + "\",\"hash\":\"" + d.hash + "\"";
            if (!d.app.empty()) s += ",\"app\":\"" + d.app + "\"";
            if (d.admin) s += ",\"admin\":true";
            if (d.owner) s += ",\"owner\":true";
            if (!d.ver.empty()) s += ",\"ver\":\"" + d.ver + "\"";
            if (!d.platform.empty()) s += ",\"platform\":\"" + d.platform + "\"";
            s += ",\"created\":" + std::to_string(d.created) + ",\"last\":" + std::to_string(d.last) + "}";
        }
        s += "]}";
        if (!cb_.saveRemote(s)) std::cerr << "[WS Bridge] Figyelem: a távoli elérés beállításai nem menthetők.\n";
    }

    /** A távoli elérés állapota (a párosító kódot csak a helyi kliensek kapják meg, távoli tulajdonos nem). */
    std::string buildRemoteMessage(bool includeSecretCode = true) const {
        std::string s = "{\"type\":\"remote\",\"enabled\":";
        s += remoteEnabled_ ? "true" : "false";
        s += ",\"listening\":";
        s += remoteListener_ != net::kInvalidSocket ? "true" : "false";
        s += ",\"port\":" + std::to_string(remoteListenPort_ ? remoteListenPort_ : remotePort_);
        s += ",\"protocol\":" + std::to_string(kBridgeProtocol);
        const auto now = clock::now();
        const bool open = includeSecretCode && pairingOpen();
        s += ",\"code\":\"" + (open ? pairCode_ : std::string()) + "\"";
        s += ",\"codeSeconds\":" +
             std::to_string(open ? std::chrono::duration_cast<std::chrono::seconds>(pairUntil_ - now).count() : 0);
        s += ",\"locked\":";
        s += now < pairLockUntil_ ? "true" : "false";
        s += ",\"claimable\":";
        s += isClaimable() ? "true" : "false";
#ifdef _WIN32
        s += ",\"hostPlatform\":\"windows\"";
#elif defined(__APPLE__)
        s += ",\"hostPlatform\":\"macos\"";
#else
        s += ",\"hostPlatform\":\"linux\"";
#endif
        s += ",\"bluetooth\":{\"supported\":";
        s += btlink::RfcommListener::isSupported() ? "true" : "false";
        s += ",\"enabled\":";
        s += btEnabled_ ? "true" : "false";
        s += ",\"listening\":";
        s += bt_.isOpen() ? "true" : "false";
        s += '}';
        s += ",\"addresses\":[";
        const auto addrs = bridge_detail::localAddresses();
        for (size_t i = 0; i < addrs.size(); ++i) s += (i ? ",\"" : "\"") + addrs[i] + "\"";
        s += "],\"devices\":[";
        for (size_t i = 0; i < devices_.size(); ++i) {
            const auto& d = devices_[i];
            const bool online = std::any_of(clients_.begin(), clients_.end(),
                                            [&](const auto& c) { return !c->dead && c->remote && c->deviceId == d.id; });
            if (i) s += ',';
            s += "{\"id\":\"" + d.id + "\",\"name\":\"" + jsonEscape(d.name) + "\",\"created\":" + std::to_string(d.created) +
                 ",\"last\":" + std::to_string(d.last) + ",\"admin\":" + (d.admin ? "true" : "false") +
                 ",\"owner\":" + (d.owner ? "true" : "false") +
                 ",\"online\":" + (online ? "true" : "false");
            if (!d.ver.empty()) s += ",\"ver\":\"" + d.ver + "\"";
            if (!d.platform.empty()) s += ",\"platform\":\"" + d.platform + "\"";
            s += '}';
        }
        s += ']';
        if (cb_.versionStatus) s += cb_.versionStatus();   // a gép saját ellenőrzése (pl. az --pair kiírja)
        s += '}';
        return s;
    }

    /**
     * A kapcsolódó távoli kliens a "hello"-ban közli az alkalmazása verzióját és platformját ("app_version",
     * "platform"); a motor a párosított eszköz bejegyzésében tárolja (a Távirányító panel mutatja). Hibás vagy
     * hiányzó értéket nem tárol (a régi app verziót nem küld: "ismeretlen").
     */
    void recordClientVersion(const json::Value& msg) {
        if (!cur_ || !cur_->remote || cur_->deviceId.empty()) return;
        const std::string ver = vercheck::cleanClientVersion(msg.get("app_version") ? msg.get("app_version")->stringOr("") : "");
        const std::string plat = vercheck::cleanPlatform(msg.get("platform") ? msg.get("platform")->stringOr("") : "");
        if (ver.empty()) return;
        for (auto& d : devices_) {
            if (d.id != cur_->deviceId) continue;
            if (d.ver == ver && d.platform == plat) return;
            d.ver = ver;
            d.platform = plat;
            saveRemoteConfig();
            broadcastRemoteState();
            return;
        }
    }

    void broadcastRemoteState() {
        bool anyLocal = false, anyOwner = false;
        for (auto& c : clients_) {
            if (c->dead || c->claimPending) continue;
            if (!c->remote) anyLocal = true;
            else if (isClientOwner(*c)) anyOwner = true;
        }
        if (anyLocal) {
            const std::string msg = buildRemoteMessage(true);
            for (auto& c : clients_)
                if (!c->remote && !c->dead) queueText(*c, msg);
        }
        if (anyOwner) {
            const std::string msg = buildRemoteMessage(false);
            for (auto& c : clients_)
                if (c->remote && !c->dead && !c->claimPending && isClientOwner(*c)) queueText(*c, msg);
        }
    }

    /** A távoli elérés vezérlése: helyi felület teljes joggal, távoli tulajdonos eszközlistával / admin / revoke. */
    bool handleRemoteControl(const std::string& type, const json::Value& msg, bool fromRemoteOwner = false) {
        if (type == "get_remote") {
            sendText(buildRemoteMessage(!fromRemoteOwner));
        } else if (!fromRemoteOwner && type == "set_remote" && msg.get("bluetooth") && !msg.get("enabled") && !msg.get("port")) {
            // Csak a Bluetooth-tartalék kapcsolója: a hálózati elérés (és a csatlakozott telefonok) nem változik
            btEnabled_ = num(msg, "bluetooth", 1.0) != 0.0;
            if (btEnabled_ && remoteListener_ != net::kInvalidSocket) openBt();
            else if (!btEnabled_) closeBt();
            saveRemoteConfig();
            broadcastRemoteState();
        } else if (!fromRemoteOwner && type == "set_remote") {
            if (msg.get("bluetooth")) btEnabled_ = num(msg, "bluetooth", 1.0) != 0.0;
            const bool on = num(msg, "enabled", remoteEnabled_ ? 1.0 : 0.0) != 0.0;
            if (const json::Value* p = msg.get("port"))
                remotePort_ = std::clamp(static_cast<int>(p->numberOr(remotePort_)), 1024, 65535 - kRemotePortCount);
            remoteEnabled_ = on;
            if (on) {
                if (openRemoteListener()) newPairCode();   // bekapcsoláskor rögtön párosítható
            } else {
                closeRemoteListener();
                pairCode_.clear();
            }
            saveRemoteConfig();
            broadcastRemoteState();
        } else if (!fromRemoteOwner && type == "remote_new_code") {
            const bool adm = msg.get("admin") ? (num(msg, "admin", 0.0) != 0.0) : false;
            if (remoteListener_ != net::kInvalidSocket) newPairCode(adm);
            broadcastRemoteState();
        } else if (type == "remote_set_admin") {
            const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            const bool adm = num(msg, "admin", 0.0) != 0.0;
            for (auto& d : devices_) {
                if (d.id == id) {
                    // A tulajdonos saját admin jogát távolról nem veheti el, nehogy kizárja magát
                    if (fromRemoteOwner && d.owner && !adm) break;
                    d.admin = adm;
                    saveRemoteConfig();
                    break;
                }
            }
            videoAgain_ = true;
            // Az érintett, éppen csatlakozó eszköz azonnal megtudja az új jogot (különben csak újracsatlakozáskor látná)
            for (auto& c : clients_) {
                if (c->remote && c->deviceId == id)
                    queueText(*c, "{\"type\":\"machine\",\"machine\":\"" + machineId() + "\",\"computer\":\"" +
                                      jsonEscape(MdnsAnnouncer::computerName()) + "\",\"admin\":" + (adm ? "true" : "false") + "}");
            }
            broadcastRemoteState();
        } else if (type == "remote_revoke") {
            const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            // Távoli tulajdonos nem törölheti saját magát (arra az unpair_self vagy az aqulify-reset való)
            if (fromRemoteOwner && cur_ && cur_->deviceId == id) {
                broadcastRemoteState();
                return true;
            }
            const auto before = devices_.size();
            devices_.erase(std::remove_if(devices_.begin(), devices_.end(), [&](const RemoteDevice& d) { return d.id == id; }),
                           devices_.end());
            if (devices_.size() != before) {
                for (auto& c : clients_)
                    if (c->remote && c->deviceId == id) kill(*c, "párosítás visszavonva");
                updateMdnsClaimable();
                saveRemoteConfig();
                std::cout << "[WS Bridge] Párosítás visszavonva: " << id << ".\n";
            }
            broadcastRemoteState();
        } else {
            return false;
        }
        return true;
    }

    /** Első beállítás (claim) kódjának vagy no-audio tartalékának ellenőrzése a WebSocket 1. üzenetéből. */
    void handleClaimSubmit(const json::Value& msg) {
        if (!cur_ || !cur_->claimPending) return;
        const auto now = clock::now();
        if (!devices_.empty()) {
            sendText("{\"type\":\"claim_result\",\"ok\":false,\"reason\":\"already_claimed\"}");
            kill(*cur_, "már van tulajdonos");
            return;
        }
        if (now < claimLockUntil_) {
            const int rem = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(claimLockUntil_ - now).count()) + 1;
            sendText("{\"type\":\"claim_result\",\"ok\":false,\"locked\":true,\"retry_after\":" + std::to_string(rem) + "}");
            kill(*cur_, "claim zárolva");
            return;
        }

        const bool wantFallback = msg.get("fallback") &&
                                  ((msg.get("fallback")->type == json::Value::Type::Bool && msg.get("fallback")->b) ||
                                   (msg.get("fallback")->type == json::Value::Type::Number && msg.get("fallback")->num != 0.0));
        bool ok = false;
        bool usedFallback = false;
        if (wantFallback) {
            // Szigorúan csak akkor fogadható el, ha a boot partíción ott az aqulify-claim-no-audio fájl és <10 perc telt el
            if (isNoAudioFallbackActive()) {
                ok = true;
                usedFallback = true;
            }
        } else {
            const std::string submitted = msg.get("code") ? msg.get("code")->stringOr("") : "";
            if (!claimCode_.empty() && now <= claimUntil_ && submitted.size() == 4 &&
                bridge_detail::sameSecret(submitted, claimCode_)) {
                ok = true;
            }
        }

        if (!ok) {
            ++claimFails_;
            if (claimFails_ >= kClaimMaxFails) {
                // 5. hibás próbánál a kód érvénytelen és 10 perces globális zár indul
                claimCode_.clear();
                claimUntil_ = clock::time_point{};
                claimLockUntil_ = now + std::chrono::seconds(kClaimLockSeconds);
                claimFails_ = 0;
                std::cout << "[WS Bridge] Túl sok hibás beállítási kód: 10 perces globális zárolás.\n";
                sendText("{\"type\":\"claim_result\",\"ok\":false,\"locked\":true,\"retry_after\":" +
                         std::to_string(kClaimLockSeconds) + "}");
            } else {
                sendText("{\"type\":\"claim_result\",\"ok\":false,\"locked\":false,\"remaining\":" +
                         std::to_string(kClaimMaxFails - claimFails_) + "}");
            }
            kill(*cur_, "hibás claim kód");
            return;
        }

        // Sikeres első beállítás: a kód érvénytelenné válik, a telefon lesz az első tulajdonos + admin
        claimCode_.clear();
        claimUntil_ = clock::time_point{};
        claimFails_ = 0;
        if (usedFallback) {
            std::string rmErr;
            if (!headless::removeNoAudioClaimFlag(getBootDirs(), &rmErr) && !rmErr.empty()) {
                std::cerr << "[WS Bridge] " << rmErr << "\n";
            }
        }

        RemoteDevice d;
        d.id = bridge_detail::randomHex(4);
        d.name = cur_->pendingName.empty() ? ("Eszköz (" + d.id + ")") : cur_->pendingName;
        d.app = cur_->pendingApp;
        const std::string token = bridge_detail::randomHex(32);
        d.hash = bridge_detail::sha1Hex(token);
        d.admin = true;
        d.owner = true;
        d.created = d.last = static_cast<long long>(std::time(nullptr));
        addDevice(d);

        cur_->claimPending = false;
        cur_->deviceId = d.id;
        cur_->deviceName = d.name;
        const std::string computer = jsonEscape(MdnsAnnouncer::computerName());
        std::cout << "[WS Bridge] Első tulajdonos beállítva: " << d.name << "\n";
        sendText("{\"type\":\"paired\",\"id\":\"" + d.id + "\",\"token\":\"" + token +
                 "\",\"machine\":\"" + machineId() + "\",\"computer\":\"" + computer +
                 "\",\"admin\":true,\"owner\":true}");
        sendText(buildStateMessage());
        broadcastRemoteState();
    }

    void handlePairApprove(const json::Value& msg) {
        const std::string reqId = msg.get("requestId") ? msg.get("requestId")->stringOr("") : "";
        const bool approve = msg.get("approve") ? (msg.get("approve")->type == json::Value::Type::Bool ? msg.get("approve")->b : false) : false;

        auto it = std::find_if(pendingPairRequests_.begin(), pendingPairRequests_.end(),
                               [&](const PendingPairRequest& r) { return r.requestId == reqId; });
        if (it == pendingPairRequests_.end()) return;

        PendingPairRequest pr = std::move(*it);
        pendingPairRequests_.erase(it);

        if (!approve) {
            reply(pr.sock, "403 Forbidden", "rejected");
            net::closeSocket(pr.sock);
            std::cout << "[WS Bridge] Párosítás elutasítva: " << reqId << "\n";
            return;
        }

        if (clients_.size() >= kBridgeMaxClients) {
            reply(pr.sock, "503 Service Unavailable", "busy");
            net::closeSocket(pr.sock);
            return;
        }

        std::string devId = bridge_detail::randomHex(4);
        std::string token = bridge_detail::randomHex(32);
        RemoteDevice d;
        d.id = devId;
        d.name = pr.deviceName.empty() ? ("Eszköz (" + devId + ")") : pr.deviceName;
        d.app = pr.app;
        d.hash = bridge_detail::sha1Hex(token);
        d.created = d.last = static_cast<long long>(std::time(nullptr));
        addDevice(d);

        const std::string magicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        const std::string acceptKey = Base64::encode(Sha1::hash(pr.secWebSocketKey + magicGuid));
        auto c = std::make_unique<Client>();
        c->sock = pr.sock;
        c->remote = true;
        c->deviceId = devId;
        c->deviceName = d.name;
        c->out = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";
        net::setNoDelay(c->sock);
        Client& cl = *c;
        clients_.push_back(std::move(c));
        updateClientCountsLocked();
        std::cout << "[WS Bridge] Távoli eszköz jóváhagyva és csatlakozott: " << cl.deviceName << "\n";

        Client* prevCur = cur_;
        cur_ = &cl;
        sendText("{\"type\":\"paired\",\"id\":\"" + cl.deviceId + "\",\"token\":\"" + token + "\",\"machine\":\"" +
                 machineId() + "\",\"computer\":\"" + jsonEscape(MdnsAnnouncer::computerName()) +
                 "\",\"admin\":false,\"owner\":false}");
        sendText(buildStateMessage());
        cur_ = prevCur;
        broadcastRemoteState();
    }

    // ------------------------------------------------------------------ protokoll
    void handleBinary(const std::string& data) {
        if (data.size() >= 4 && std::memcmp(data.data(), "AEMR", 4) == 0) {
            // K2: a telefonos mérőmikrofon felvétele. Csak Wi-Fi-s, párosított, admin telefontól, és a hub csak a
            // felkért kliens futó munkamenetére fogadja el (más: remote_mic_done invalid_session a küldőnek).
            if (!remoteMic_ || !cur_ || !remoteMicClientOk(*cur_)) {
                sendText("{\"type\":\"remote_mic_done\",\"ok\":false,\"error\":\"unauthorized\"}");
                return;
            }
            const std::string reply = remoteMic_->onBinary(cur_->serial, data);
            if (!reply.empty()) sendText(reply);
            return;
        }
        if (data.size() >= 4 && std::memcmp(data.data(), "AEPF", 4) == 0) {
            // Telefonos zeneátvitel (4b)
            if (cb_.phoneTrackBinary) {
                const std::string reply = cb_.phoneTrackBinary(data);
                if (!reply.empty()) sendText(reply);
            }
            return;
        }
        IrData ir;
        if (data.size() >= 4 && std::memcmp(data.data(), "AEIS", 4) == 0) {
            // IR-profil: csak a tárba kerül, a betöltés külön "ir_select" üzenettel történik
            std::string id;
            bool ok = parseIrStoreMessage(data, id, ir, kBridgeMaxIrFrames) && cb_.saveLibraryIr &&
                      cb_.saveLibraryIr(id, encodeIrFile(ir));
            if (!ok) std::cout << "[WS Bridge] Az IR nem menthető a tárba (" << data.size() << " bájt).\n";
            else keepStoredIr(id);
            sendText("{\"type\":\"ir_stored\",\"id\":\"" + jsonEscape(isValidIrId(id) ? id : "") + "\",\"ok\":" +
                     (ok ? "true" : "false") + "}");
            // Az eddig csak betöltött szűrő került a tárba (mentés profilba): mostantól azonosítóval visszatölthető
            if (ok && activeIrId_.empty() && cb_.getIr && encodeIrFile(cb_.getIr()) == encodeIrFile(ir)) {
                activeIrId_ = id;
                broadcast(buildStateMessage("ir"));
            }
            return;
        }
        if (!parseIrMessage(data, ir, kBridgeMaxIrFrames)) {
            std::cout << "[WS Bridge] Érvénytelen IR üzenet (" << data.size() << " bájt).\n";
            sendText("{\"type\":\"ir_error\",\"error\":\"invalid_ir\"}");
            return;
        }
        std::cout << "[WS Bridge] Impulzusválasz érkezett: " << ir.name << " (" << ir.frames() << " minta, "
                  << ir.sampleRate << " Hz, " << ir.channels() << " csatorna)\n";
        const int zone = editZone();
        if (zone > 0) {
            if (!cb_.setZoneIr) return;
            activeIrIds_[zone].clear();
            cb_.setZoneIr(zone, std::move(ir));
            sendText(buildStateMessage("ir", false, zone));
            return;
        }
        activeIrId_ = profileIrId(ir);
        if (activeIrId_.empty()) {
            activeIrId_ = irContentId(ir);   // ha bitre ugyanez a szűrő már a tárban van, az azonosítója is ismert
            if (!cb_.loadLibraryIr || cb_.loadLibraryIr(activeIrId_) != encodeIrFile(ir)) activeIrId_.clear();
        }
        if (cb_.setIr) cb_.setIr(std::move(ir));
        broadcast(buildStateMessage("ir"));   // mindenki (a küldő is) az új IR-t látja
    }

    /**
     * A mentett beállítással visszatöltött szűrő (ir.bin) azonosítója: a motor újraindításakor elveszett, így a felület a
     * profilból való szűrőt is el nem mentettnek látta. Ha a szűrő nincs a tárban, most bekerül, hogy visszatölthető
     * legyen: a mintái újraindítás után már egyik felületen sincsenek meg.
     */
    void identifyStoredIr(bool atStart = false) {
        activeIrId_.clear();
        if (!cb_.getIr || !cb_.loadLibraryIr || !cb_.saveLibraryIr) return;
        const IrData ir = cb_.getIr();
        bool wrote = false;
        activeIrId_ = profileIrId(ir);
        if (!ir.empty() && activeIrId_.empty()) activeIrId_ = storeIrUnique(ir, cb_.loadLibraryIr, cb_.saveLibraryIr, wrote);
        updateAutoStored(wrote, atStart);
    }

    /**
     * Annak a tárolt szűrőnek az azonosítója, amelyre egy profil hivatkozik, és a mintái bitre ezek; üres, ha nincs ilyen.
     * A telefonos app 1.8.0-ig más számítással adott azonosítót: a tartalom-azonosító ilyenkor nem egyezne a profiléval, a
     * profil szűrője nem mentettnek látszana, és kétszer kerülne a tárba. A név nem számít, azt a profil átírhatta.
     */
    std::string profileIrId(const IrData& ir) const {
        if (ir.empty() || !cb_.getPresets || !cb_.loadLibraryIr) return {};
        json::Value root;
        if (!json::parse(cb_.getPresets(), root) || root.type != json::Value::Type::Object) return {};
        const json::Value* presets = root.get("presets");
        if (!presets || presets->type != json::Value::Type::Object) return {};
        const std::string own = irContentId(ir);
        std::string found;
        for (const auto& kv : presets->obj) {
            const json::Value* ref = kv.second.type == json::Value::Type::Object ? kv.second.get("ir") : nullptr;
            const json::Value* v = ref && ref->type == json::Value::Type::Object ? ref->get("id") : nullptr;
            const std::string id = v ? v->stringOr("") : std::string();
            if (!isValidIrId(id) || id == found) continue;
            const json::Value* n = ref->get("frames");   // a profil mérete alapján a legtöbb szűrőt be sem kell olvasni
            if (n && n->numberOr(0) != static_cast<double>(ir.frames())) continue;
            IrData o;
            if (!decodeIrFile(cb_.loadLibraryIr(id), o, kBridgeMaxIrFrames) || o.sampleRate != ir.sampleRate || o.left != ir.left ||
                o.right != ir.right || o.lr != ir.lr || o.rl != ir.rl)
                continue;
            if (id == own) return id;
            if (found.empty()) found = id;
        }
        return found;
    }

    /**
     * A magától eltett szűrők jegyzéke a tár egy külön bejegyzésében: "azonosító kor" soronként. A kor: hány indítás óta
     * nem szól. Csak ami itt szerepel, azt törölheti a motor; a felhasználó által mentett szűrő soha nem kerül ide.
     */
    static constexpr const char* kAutoStoredKey = "autostored";
    static constexpr int kAutoStoredMaxAge = 2;

    std::vector<std::pair<std::string, int>> readAutoStored() const {
        std::vector<std::pair<std::string, int>> v;
        std::istringstream in(cb_.loadLibraryIr(kAutoStoredKey));
        std::string id;
        int age = 0;
        while (v.size() < 256 && in >> id >> age)
            if (isValidIrId(id) && id != kAutoStoredKey) v.emplace_back(id, std::max(age, 0));
        return v;
    }

    void writeAutoStored(const std::vector<std::pair<std::string, int>>& v) {
        std::string s;
        for (const auto& [id, age] : v) s += id + " " + std::to_string(age) + "\n";
        if (!s.empty()) cb_.saveLibraryIr(kAutoStoredKey, s);
        else if (cb_.removeLibraryIr) cb_.removeLibraryIr(kAutoStoredKey);
    }

    /** A felhasználó (vagy a mérés) mentette el ezt a szűrőt: innentől nem a motoré, magától nem törölhető. */
    void keepStoredIr(const std::string& id) {
        if (id.empty() || !cb_.loadLibraryIr || !cb_.saveLibraryIr) return;
        auto v = readAutoStored();
        const size_t n = v.size();
        v.erase(std::remove_if(v.begin(), v.end(), [&](const auto& e) { return e.first == id; }), v.end());
        if (v.size() != n) writeAutoStored(v);
    }

    /**
     * A jegyzék frissítése. Induláskor a már nem szóló, egyik profilban sem szereplő szűrő öregszik, és kAutoStoredMaxAge
     * indítás után törlődik; profilban szereplő szűrő lekerül a jegyzékről. Olvashatatlan profiloknál nincs törlés.
     */
    void updateAutoStored(bool wrote, bool atStart) {
        if (!cb_.removeLibraryIr) return;   // törölni nem tudó platformon nincs mit nyilvántartani
        const auto before = readAutoStored();
        auto v = before;
        const auto mine = std::find_if(v.begin(), v.end(), [&](const auto& e) { return e.first == activeIrId_; });
        if (mine != v.end()) mine->second = 0;
        else if (wrote && !activeIrId_.empty()) v.emplace_back(activeIrId_, 0);
        json::Value doc;
        const std::string presets = atStart && !v.empty() && cb_.getPresets ? cb_.getPresets() : std::string();
        if (json::parse(presets, doc) && doc.type == json::Value::Type::Object) {
            std::vector<std::pair<std::string, int>> kept;
            for (auto& e : v) {
                if (presets.find("\"" + e.first + "\"") != std::string::npos) continue;   // profilé lett
                if (e.first != activeIrId_ && ++e.second >= kAutoStoredMaxAge) {
                    cb_.removeLibraryIr(e.first);
                    std::cout << "[WS Bridge] Nem mentett, régóta nem használt szűrő törölve a tárból: " << e.first << "\n";
                    continue;
                }
                kept.push_back(e);
            }
            v = std::move(kept);
        }
        if (v != before) writeAutoStored(v);
    }

    /** A küldő kliens éppen szerkesztett kimenete (0: a fő lánc; zónák nélküli motornál mindig 0). */
    int editZone() const {
        if (!cur_ || !cb_.getZoneParams || !cb_.setZoneParams) return 0;
        return std::clamp(cur_->editZone, 0, multiout::kMaxOutputs - 1);
    }

    // ------------------------------------------------------------ hangminőség (live_quality.hpp)

    /** A lánc mintavétele (a platform szerint; ismeretlen: 48 kHz). */
    uint32_t qualityRate() const {
        double sr = cb_.sampleRate ? cb_.sampleRate() : 48000.0;
        if (!(sr >= 8000.0)) sr = 48000.0;
        return static_cast<uint32_t>(std::lround(sr));
    }

    /** A Mono / Mélyvágás FIR-késleltetése a rátán (a kernel tervezése drága: rátánként egyszer számoljuk). */
    liveq::FirLatency qualityFirLatency(uint32_t sr) const {
        if (sr > audioopt::kMaxDspRate) return {};
        std::lock_guard<std::mutex> lk(qualityMu_);
        if (firCacheSr_ != sr) {
            firCache_ = liveq::firLatencyFor(sr);
            firCacheSr_ = sr;
        }
        return firCache_;
    }

    /** Az élő úton ténylegesen futó beállítás (a lánc applyLive-jával azonos szabály); korlát nélküli platformon a
     *  mentett. ov: a lefelé léptetett modulok. */
    ParamData qualityLiveParams(const ParamData& saved, uint32_t sr, uint32_t* ov = nullptr) const {
        ParamData d = saved;
        sanitizeParams(d);
        const uint32_t o = qualityCapActive() ? liveq::applyLive(d, sr, cb_.liveLowPower, qualityFirLatency(sr)) : 0u;
        if (ov) *ov = o;
        return d;
    }

    /** A platform hangopciói (Linux, macOS); false: nincs ilyen. */
    bool qualityAudioOptions(audioopt::AudioOptions& o) const {
        if (!cb_.audioOptionsJson) return false;
        json::Value v;
        if (!json::parse(cb_.audioOptionsJson(), v)) return false;
        const json::Value* x = v.get("opts");
        if (!x || x->type != json::Value::Type::Object) return false;
        o = audioopt::fromJson(*x);
        return true;
    }

    /** Fut-e most az élő út korlátja (M1b): a platform döntése, vagy felismerés nélkül az üzemmód szerint (csak a
     *  Mindig rövid korlátoz, livesrc::capWithoutDetection). */
    bool qualityCapActive() const {
        if (!cb_.liveCap) return false;
        if (cb_.liveCapActive) return cb_.liveCapActive();
        audioopt::AudioOptions o;
        return qualityAudioOptions(o) && livesrc::capWithoutDetection(o.liveCapMode);
    }

    /** state.quality.liveCap: az üzemmód, a döntés és oka, a felismert források (live_source.hpp). */
    std::string buildLiveCapJson(const audioopt::AudioOptions* opts) const {
        const int mode = opts ? opts->liveCapMode : 0;
        std::string s = "{\"mode\":\"";
        s += livesrc::modeName(static_cast<livesrc::Mode>(mode));
        s += "\",";
        std::string st = cb_.liveCap && cb_.liveCapStatus ? cb_.liveCapStatus() : std::string();
        if (st.size() > 2 && st.front() == '{' && st.back() == '}') {
            s += st.substr(1);
            return s;
        }
        // Felismerés nélküli platform (vagy nincs élő korlát): az üzemmód szerint
        const bool active = qualityCapActive();
        const char* reason = !cb_.liveCap ? "unavailable"
                           : mode == static_cast<int>(livesrc::Mode::Short) ? "manual_short"
                           : mode == static_cast<int>(livesrc::Mode::Long) ? "manual_long" : "no_detection";
        s += "\"active\":";
        s += active ? "true" : "false";
        s += ",\"reason\":\"";
        s += reason;
        s += "\",\"detection\":false,\"sources\":[]}";
        return s;
    }

    /** A ténylegesen futó modulmódok (a felület ezt mutatja a mentett mód mellett). */
    static void appendModes(std::string& s, const ParamData& d, uint32_t sr) {
        s += ",\"modes\":{\"eq\":" + std::to_string(d.eqMode) +
             ",\"loudness\":" + std::to_string(ee::Loudness::effectiveMode(d.loudMode, sr)) +
             ",\"mono\":" + std::to_string(d.monoMode) + ",\"subsonic\":" + std::to_string(d.subsonicMode) +
             ",\"limiterOversampling\":" + std::to_string(d.limOversampling) + "}";
    }

    /**
     * set_live_cap_mode {mode:"auto"|"short"|"long"} / set_live_cap_app {app, kind:"music"|"video"|"auto"}: az élő
     * korlát üzemmódja és az alkalmazásonkénti felülbírálás (AudioOptions::liveCapMode / liveCapApps, a hangopciókkal
     * együtt mentve). A küldő és a többi kliens audio_opts-ot, a küldő state-et (sync) kap.
     */
    void handleLiveCap(const std::string& type, const json::Value& msg, bool remote) {
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"error\",\"error\":\"remote\"}");
            return;
        }
        audioopt::AudioOptions opts;
        if (!cb_.setAudioOptions || !qualityAudioOptions(opts)) {
            sendText("{\"type\":\"error\",\"error\":\"live_cap\"}");
            return;
        }
        std::string patch;
        if (type == "set_live_cap_mode") {
            const json::Value* m = msg.get("mode");
            const int mode = livesrc::modeFromName(m ? m->stringOr("") : "");
            if (mode < 0) {
                sendText("{\"type\":\"error\",\"error\":\"live_cap_mode\"}");
                return;
            }
            patch = std::string("{\"liveCapMode\":\"") + livesrc::modeName(static_cast<livesrc::Mode>(mode)) + "\"}";
        } else {
            const json::Value* a = msg.get("app");
            const json::Value* k = msg.get("kind");
            const std::string key = livesrc::appKey(a ? a->stringOr("") : "");
            const int kind = livesrc::overrideFromName(k ? k->stringOr("") : "");
            if (key.empty() || kind < 0) {
                sendText("{\"type\":\"error\",\"error\":\"live_cap_app\"}");
                return;
            }
            std::map<std::string, int> apps = opts.liveCapApps;
            if (kind == 0) apps.erase(key);
            else if (apps.count(key) || apps.size() < livesrc::kMaxApps) apps[key] = kind;
            else {
                sendText("{\"type\":\"error\",\"error\":\"live_cap_app_full\"}");
                return;
            }
            patch = "{\"liveCapApps\":{";
            bool first = true;
            for (const auto& [ak, av] : apps) {
                if (!first) patch += ',';
                patch += '"' + audioopt::jsonStringBody(ak) + "\":\"" + livesrc::kindName(static_cast<livesrc::Kind>(av)) + '"';
                first = false;
            }
            patch += "}}";
        }
        json::Value o;
        if (json::parse(patch, o)) cb_.setAudioOptions(o);
        const std::string reply = "{\"type\":\"audio_opts\"," + cb_.audioOptionsJson().substr(1);
        sendText(reply);
        broadcast(reply, cur_);
        markSync();   // a többi kliens state.quality.liveCap-je is frissüljön
        sendText(buildStateMessage("sync", false, editZone()));
    }

    /**
     * state.quality: a fokozat (a mezők egyeznek-e a táblázattal; ha nem: "custom" = „Egyéni”), a visszaállítás
     * lehetősége, az élő út és a lejátszó becsült késése, és ami ezen a platformon még nincs megvalósítva.
     */
    std::string buildQualityJson(const ParamData& saved, int zone) const {
        const uint32_t sr = qualityRate();
        audioopt::AudioOptions opts;
        const bool haveOpts = zone == 0 && qualityAudioOptions(opts);
        int32_t tier = liveq::matchTierParams(saved);
        if (haveOpts && !liveq::matchesUpsample(opts, tier)) tier = liveq::kTierNone;
        bool undo = false;
        {
            std::lock_guard<std::mutex> lk(qualityMu_);
            undo = qualityUndo_[static_cast<size_t>(std::clamp(zone, 0, multiout::kMaxOutputs - 1))].valid;
        }
        uint32_t ov = 0;
        const ParamData live = qualityLiveParams(saved, sr, &ov);
        const liveq::FirLatency fir = qualityFirLatency(sr);
        // A modulok becsült késése, és amit a hallgató ezen felül kap: az impulzusválasz ideje és a két csatorna közös
        // késleltetése. Így ugyanaz a szám látszik, mint amennyi a böngészőbővítménynek megy (AetherChain::audibleDelayMs).
        const auto audible = [&](const ParamData& d, bool playerRank) {
            if (sr == 0 || sr > audioopt::kMaxDspRate) return 0.0;
            return liveq::toMs(liveq::chainLatency(d, sr, fir, playerRank), sr) + (cb_.irDelayMs ? cb_.irDelayMs(d) : 0.0) +
                   (d.has(kFlagOutStage) ? static_cast<double>(std::min(d.chDelayMs[0], d.chDelayMs[1])) : 0.0);
        };
        // Windowson és macOS-en a futó láncé (audibleDelayMs), amíg hang megy rajta; különben a beállításból számolt
        const std::optional<double> running = zone == 0 && cb_.liveChainDelayMs ? cb_.liveChainDelayMs() : std::nullopt;
        const double liveMs = running ? *running : audible(live, false);
        // A lejátszó saját lánca (kizárólagos mód, ASIO) a teljes beállítással fut; osztott módban a rendszerhang (élő)
        // útján szól
        const bool ownChain = haveOpts && (opts.exclusive || opts.asio);
        ParamData full = saved;
        sanitizeParams(full);
        const double playerMs =
            ownChain ? audible(full, cb_.playerLongFilter) : liveMs;

        std::string s = "{\"tier\":\"";
        s += liveq::tierName(tier);
        s += "\",\"undo\":";
        s += undo ? "true" : "false";
        s += ",\"liveCapMs\":" + std::to_string(cb_.liveCap ? saved.liveCapMs : 0);
        s += ",\"liveCap\":" + buildLiveCapJson(haveOpts ? &opts : nullptr);
        s += ",\"live\":{\"ms\":";
        appendFloat(s, liveMs, 1);
        s += ",\"overrides\":[";
        bool first = true;
        for (const auto& o : liveq::kOverrideNames) {
            if (!(ov & o.bit)) continue;
            if (!first) s += ',';
            s += '"'; s += o.name; s += '"';
            first = false;
        }
        s += "]";
        appendModes(s, live, sr);
        s += "},\"player\":{\"ms\":";
        appendFloat(s, playerMs, 1);
        s += ",\"ownChain\":";
        s += ownChain ? "true" : "false";
        appendModes(s, ownChain ? full : live, sr);
        // NINCS MEGVALÓSÍTVA (a terv későbbi lépései): a lejátszó hosszú szűrője Windowson (M4), a lejátszó saját lánca
        // osztott módban (M3, M5), az élő úti felmintavételezés korlátja, és Windowson az élő korlát (M4). A Legjobb
        // fokozat szűrője helyett a rendszerhang a Lineárist kapja (liveUsesFastFilter): ott a korlát megvan.
        s += "},\"notImplemented\":[";
        const char* sep = "";
        auto ni = [&](const char* name) { s += sep; s += '"'; s += name; s += '"'; sep = ","; };
        if (!cb_.playerLongFilter) ni("player_long_filter");
        if (!ownChain) ni("player_own_chain");
        if (haveOpts && opts.upsampleSystemAudio && !liveq::liveUsesFastFilter(opts, saved.qualityTier, cb_.liveCap))
            ni("live_upsample_cap");
        if (!cb_.liveCap) ni("live_cap");
        // Nincs hangforrás-felismerés (tesztgép, régebbi platform): az Automatikus mód nem korlátoz
        if (cb_.liveCap && !cb_.liveCapStatus) ni("live_source_detection");
        s += "]}";
        return s;
    }

    /** A fokozatmezők átmásolása (visszaállításhoz). A kimeneti fokozat kapcsolóját és a dither módját is visszaállítja. */
    static void copyQualityFields(ParamData& to, const ParamData& from) {
        to.eqMode = from.eqMode;
        to.eqDecramp = from.eqDecramp;
        to.playerEqRank = from.playerEqRank;
        to.subsonicMode = from.subsonicMode;
        to.monoMode = from.monoMode;
        to.loudMode = from.loudMode;
        to.limOversampling = from.limOversampling;
        to.set(kFlagOutStage, from.has(kFlagOutStage));
        to.ditherMode = from.ditherMode;
        to.qualityTier = from.qualityTier;
    }

    /** A felmintavételezési szűrő mezőinek átmásolása: motor, előbeállítás és a tényleges értékek (visszaállításhoz). */
    static void copyUpsampleFilter(audioopt::AudioOptions& to, const audioopt::AudioOptions& from) {
        to.upsampleEngine = from.upsampleEngine;
        to.upsamplePreset = from.upsamplePreset;
        to.upsamplePassbandEnd = from.upsamplePassbandEnd;
        to.upsampleStopbandBegin = from.upsampleStopbandBegin;
        to.upsamplePrecision = from.upsamplePrecision;
        to.upsamplePhase = from.upsamplePhase;
        to.upsampleTaps = from.upsampleTaps;
    }

    /** Ugyanezek a mezők a cb_.setAudioOptions bemeneteként (számként, szöveges kerekítés nélkül). */
    static json::Value upsampleFilterJson(const audioopt::AudioOptions& o) {
        json::Value v;
        v.type = json::Value::Type::Object;
        const auto add = [&](const char* key, double num) {
            json::Value x;
            x.type = json::Value::Type::Number;
            x.num = num;
            v.obj.emplace(key, std::move(x));
        };
        add("upsampleEngine", o.upsampleEngine);
        add("upsamplePreset", o.upsamplePreset);
        add("upsamplePassbandEnd", o.upsamplePassbandEnd);
        add("upsampleStopbandBegin", o.upsampleStopbandBegin);
        add("upsamplePrecision", o.upsamplePrecision);
        add("upsamplePhase", o.upsamplePhase);
        add("upsampleTaps", o.upsampleTaps);
        return v;
    }

    /**
     * set_quality_tier {tier, zone?} / undo_quality_tier {zone?}. A fokozat előtt a mostani minőségi mezők (és a fő
     * láncon a felmintavételezési szűrő) egy visszaállító helyre kerülnek; a visszaállítás egyetlen lépés, utána a hely
     * üres. A küldő eq_response-t és state-et (sync) kap; a többi kliens a markSync, illetve az audio_opts szórása szerint.
     */
    void handleQualityTier(const std::string& type, const json::Value& msg, bool remote) {
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"error\",\"error\":\"remote\"}");
            return;
        }
        const int zone = msg.get("zone") ? std::clamp(static_cast<int>(num(msg, "zone", 0.0)), 0, multiout::kMaxOutputs - 1)
                                         : editZone();
        if (zone > 0 && (!cb_.getZoneParams || !cb_.setZoneParams)) return;
        ParamData p = zone > 0 ? cb_.getZoneParams(zone) : cb_.getParams();
        const ParamData before = p;
        audioopt::AudioOptions opts;
        const bool haveOpts = zone == 0 && cb_.setAudioOptions && qualityAudioOptions(opts);
        audioopt::AudioOptions want = opts;   // a kért hangopciók (csak a felmintavételezési szűrő mezői változhatnak)
        auto& slot = qualityUndo_[static_cast<size_t>(zone)];
        if (type == "set_quality_tier") {
            const json::Value* t = msg.get("tier");
            const std::string name = t ? t->stringOr("") : "";
            const int32_t tier = name == "low" ? liveq::kTierLow : name == "balanced" ? liveq::kTierBalanced
                               : name == "best" ? liveq::kTierBest : liveq::kTierNone;
            if (tier == liveq::kTierNone) {
                sendText("{\"type\":\"error\",\"error\":\"quality_tier\"}");
                return;
            }
            {
                std::lock_guard<std::mutex> lk(qualityMu_);
                slot.valid = true;
                slot.fields = p;
                slot.hasOpts = haveOpts;
                slot.opts = opts;
            }
            liveq::applyTierWithUpsample(p, want, tier);
        } else {
            QualityUndo u;
            {
                std::lock_guard<std::mutex> lk(qualityMu_);
                u = slot;
                slot.valid = false;
            }
            if (!u.valid) {   // nincs mit visszaállítani: a küldő a friss állapotot kapja (undo: false)
                sendText(buildStateMessage("sync", false, zone));
                return;
            }
            copyQualityFields(p, u.fields);
            if (u.hasOpts) copyUpsampleFilter(want, u.opts);
        }
        p.set(kFlagInitialized, true);
        sanitizeParams(p);
        const auto writeParams = [&] {
            if (std::memcmp(&p, &before, sizeof(ParamData)) == 0) return;
            if (zone > 0) {
                cb_.setZoneParams(zone, p);
            } else {
                cb_.setParams(p);
                markSync();
            }
        };
        // Sorrend: a rendszerhang-híd a két beállításból együtt dönt a szűrőről (liveq::liveUsesFastFilter). A Legjobbra
        // váltva előbb a fokozat, onnan elváltva előbb a hangopciók íródnak, így a híd közben sem kapja meg a hosszú
        // szűrőt (az egy fölösleges újratöltés, vagyis kihagyás volna).
        const bool paramsFirst = p.qualityTier == liveq::kTierBest;
        if (paramsFirst) writeParams();
        if (haveOpts && want != opts) {
            cb_.setAudioOptions(upsampleFilterJson(want));
            const std::string reply = "{\"type\":\"audio_opts\"," + cb_.audioOptionsJson().substr(1);
            sendText(reply);
            broadcast(reply, cur_);
            markSync();   // a többi kliens state.quality-je is az új fokozatot mutassa
        }
        if (!paramsFirst) writeParams();
        requestEqResponse(p);
        sendText(buildStateMessage("sync", false, zone));
    }

    // ------------------------------------------------------------ terhelés-tanácsadó, beavatkozás (terv 5.2)

    static const char* loadAdvisorReason(LoadAdvisorResult::Code c) {
        switch (c) {
        case LoadAdvisorResult::Code::Busy: return "busy";
        case LoadAdvisorResult::Code::Failed: return "failed";
        default: return "not_offered";
        }
    }

    static std::string loadAdvisorError(LoadAdvisorResult::Code c) {
        return std::string("{\"type\":\"error\",\"error\":\"load_advisor\",\"reason\":\"") + loadAdvisorReason(c) + "\"}";
    }

    /**
     * load_advisor_apply {id, to?} / load_advisor_undo / load_advisor_snooze / live_upsample_retry. Távoli kliensnél
     * admin-jog kell (a set_audio_opts szabálya). A lépést a motor bírálja el és írja be
     * (BridgeCallbacks::loadAdvisorCommand); a híd az eredményt küldi szét:
     *   - siker: a küldő `audio_opts`-ot kap (új választípus nincs); ha a hangopciók változtak, a többi kliens is,
     *     különben a felületük következő beállításküldése a régi értéket írná vissza. Fokozatlépésnél a küldő
     *     eq_response-t és state-et (sync) is kap, a többiek a markSync szerint.
     *   - hiba: {"type":"error","error":"load_advisor","reason":"not_offered|busy|failed"}.
     * A tanácsadó `tier` lépése a qualityUndo_ helyet nem írja: a két visszaállítás külön marad (terv 4.2 / 6.).
     */
    void handleLoadAdvisor(const std::string& type, const json::Value& msg, bool remote) {
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"error\",\"error\":\"remote\"}");
            return;
        }
        if (!cb_.loadAdvisorCommand || !cb_.audioOptionsJson) {   // a platform nem tudja
            sendText(loadAdvisorError(LoadAdvisorResult::Code::NotOffered));
            return;
        }
        const bool apply = type == "load_advisor_apply";
        const json::Value* id = msg.get("id");
        const std::string step = (apply && id && id->type == json::Value::Type::String) ? id->str : std::string();
        const std::string command = type == "live_upsample_retry" ? std::string("live_retry")
                                                                  : type.substr(std::strlen("load_advisor_"));
        const LoadAdvisorResult r = cb_.loadAdvisorCommand(command, step, apply ? msg.get("to") : nullptr);
        if (r.code != LoadAdvisorResult::Code::Ok) {
            sendText(loadAdvisorError(r.code));
            return;
        }
        // Az alkalmazás eredménye később dől el (a futó adatfolyam visszajelzése): a kérőt megjegyezzük a hibához
        if (apply && cur_) loadAdvisorRequester_ = cur_->serial;
        const std::string reply = "{\"type\":\"audio_opts\"," + cb_.audioOptionsJson().substr(1);
        sendText(reply);
        if (r.optsChanged) broadcast(reply, cur_);
        if (r.paramsChanged) {
            markSync();
            const int zone = editZone();
            if (zone == 0 && cb_.getParams) requestEqResponse(cb_.getParams());
            sendText(buildStateMessage("sync", false, zone));
        } else if (r.optsChanged) {
            markSync();   // a többi kliens state.quality-je is a mostani beállítást mutassa
        }
    }

    /**
     * A tanácsadó utólagos eseménye (csak a híd szála hívja): ha egy elfogadott lépést a futó adatfolyam nem vett
     * át, a motor a beállítást már visszaírta. A kérő (ha még kapcsolódik) hibát kap, és mindenki a visszaírt
     * beállítást.
     */
    void pollLoadAdvisor() {
        if (!cb_.loadAdvisorPoll) return;
        const LoadAdvisorResult r = cb_.loadAdvisorPoll();
        if (r.code != LoadAdvisorResult::Code::Failed) return;
        const uint64_t who = loadAdvisorRequester_;
        loadAdvisorRequester_ = 0;
        const std::string err = loadAdvisorError(LoadAdvisorResult::Code::Failed);
        for (auto& c : clients_) {
            if (who != 0 && c->serial == who && !c->claimPending) queueText(*c, err);
        }
        if (clients_.empty()) return;
        if (r.optsChanged && cb_.audioOptionsJson) broadcast("{\"type\":\"audio_opts\"," + cb_.audioOptionsJson().substr(1));
        if (r.optsChanged || r.paramsChanged) broadcast(buildStateMessage("sync"));
    }

    /** IR-profil megnyitása: a tárban lévő IR lesz a konvolveré. @return false, ha nincs ilyen (vagy hibás). */
    bool selectLibraryIr(const std::string& id, int zone = 0) {
        IrData ir;
        return readLibraryIr(id, ir) && useLibraryIr(id, std::move(ir), zone);
    }

    /** Az IR kiolvasása a tárból, alkalmazás nélkül. @return false, ha nincs ilyen (vagy hibás). */
    bool readLibraryIr(const std::string& id, IrData& ir) {
        return isValidIrId(id) && cb_.loadLibraryIr && cb_.setIr && decodeIrFile(cb_.loadLibraryIr(id), ir, kBridgeMaxIrFrames);
    }

    bool useLibraryIr(const std::string& id, IrData ir, int zone = 0) {
        std::cout << "[WS Bridge] IR-profil: " << ir.name << " (" << id << ")" << (zone > 0 ? " – " + std::to_string(zone + 1) + ". kimenet" : "") << "\n";
        if (zone > 0) {
            if (!cb_.setZoneIr) return false;
            activeIrIds_[zone] = id;
            cb_.setZoneIr(zone, std::move(ir));
            sendText(buildStateMessage("ir", false, zone));
            return true;
        }
        activeIrId_ = id;
        cb_.setIr(std::move(ir));
        broadcast(buildStateMessage("ir"));
        return true;
    }

    static double num(const json::Value& msg, const char* key, double def) {
        const json::Value* v = msg.get(key);
        return v ? v->numberOr(def) : def;
    }

    /** set_multiout: {"enabled","mode":"zones"|"crossover","slope","crossovers":[Hz…],"outputs":[{"sink","band","gain","delay","invert","enabled"}…]} */
    void handleSetMultiOut(const json::Value& msg) {
        multiout::MultiConfig c;
        if (cb_.getMultiOut) {
            const auto prev = cb_.getMultiOut();
            for (int k = 0; k < multiout::kMaxOutputs; ++k) c.outputs[k].way = prev.outputs[k].way;
        }
        c.enabled = num(msg, "enabled", 0.0) != 0.0;
        const json::Value* mode = msg.get("mode");
        c.mode = (mode && mode->stringOr("") == "crossover") ? multiout::Mode::Crossover : multiout::Mode::Zones;
        c.slopeDbPerOct = static_cast<int32_t>(num(msg, "slope", 24.0));
        if (const json::Value* xs = msg.get("crossovers"); xs && xs->type == json::Value::Type::Array) {
            c.numCrossovers = static_cast<int32_t>(std::min<size_t>(xs->arr.size(), multiout::kMaxCrossovers));
            for (int j = 0; j < c.numCrossovers; ++j) c.crossoverHz[j] = static_cast<float>(xs->arr[j].numberOr(1000.0));
        }
        std::array<std::string, 3> sinks{};
        if (const json::Value* os = msg.get("outputs"); os && os->type == json::Value::Type::Array) {
            c.numOutputs = static_cast<int32_t>(std::min<size_t>(os->arr.size(), multiout::kMaxOutputs));
            for (int k = 0; k < c.numOutputs; ++k) {
                const json::Value& o = os->arr[k];
                auto& oc = c.outputs[k];
                oc.band = static_cast<int32_t>(num(o, "band", -1.0));
                oc.gainDb = static_cast<float>(num(o, "gain", 0.0));
                oc.delayMs = static_cast<float>(num(o, "delay", 0.0));
                oc.invert = num(o, "invert", 0.0) != 0.0;
                oc.enabled = num(o, "enabled", 1.0) != 0.0;
                if (k > 0) sinks[k - 1] = o.get("sink") ? o.get("sink")->stringOr("") : "";
                if (const json::Value* wv = o.get("way"); wv && wv->type == json::Value::Type::Object) {
                    multiout::WayEq pw;
                    std::string err;
                    if (parseWayEq(*wv, pw, err)) oc.way = pw;
                }
            }
        }
        multiout::sanitize(c);
        cb_.setMultiOut(c, sinks);
    }

    static bool parseWayEq(const json::Value& msg, multiout::WayEq& out, std::string& errOut) {
        const json::Value* onV = msg.get("on");
        if (!onV || (onV->type != json::Value::Type::Bool && onV->type != json::Value::Type::Number)) {
            errOut = "Hiányzó vagy hibás 'on' kapcsoló.";
            return false;
        }
        const json::Value* bandsV = msg.get("bands");
        if (!bandsV || bandsV->type != json::Value::Type::Array ||
            bandsV->arr.size() > static_cast<size_t>(multiout::kMaxWayBands)) {
            errOut = "Hiányzó vagy túl sok sáv a 'bands' listában (max 10).";
            return false;
        }
        multiout::WayEq w{};
        w.on = (onV->type == json::Value::Type::Bool) ? onV->b : (onV->num != 0.0);
        w.numBands = static_cast<int32_t>(bandsV->arr.size());
        for (size_t i = 0; i < bandsV->arr.size(); ++i) {
            const json::Value& item = bandsV->arr[i];
            if (item.type != json::Value::Type::Object) {
                errOut = "A sáv nem JSON objektum.";
                return false;
            }
            const json::Value* typeV = item.get("type");
            if (!typeV || typeV->type != json::Value::Type::String) {
                errOut = "Hiányzó sávtípus.";
                return false;
            }
            const std::string& ts = typeV->str;
            int32_t btype = -1;
            if (ts == "bell") btype = static_cast<int32_t>(EqBandType::Bell);
            else if (ts == "lowshelf") btype = static_cast<int32_t>(EqBandType::LoShelf);
            else if (ts == "highshelf") btype = static_cast<int32_t>(EqBandType::HiShelf);
            else {
                errOut = "Ismeretlen sávtípus: " + ts;
                return false;
            }
            const json::Value* fV = item.get("freq");
            const json::Value* gV = item.get("gain");
            const json::Value* qV = item.get("q");
            if (!fV || fV->type != json::Value::Type::Number || !std::isfinite(fV->num) ||
                !gV || gV->type != json::Value::Type::Number || !std::isfinite(gV->num) ||
                !qV || qV->type != json::Value::Type::Number || !std::isfinite(qV->num)) {
                errOut = "A frekvencia, erősítés vagy Q nem érvényes szám.";
                return false;
            }
            w.bands[i].type = btype;
            w.bands[i].freq = static_cast<float>(fV->num);
            w.bands[i].gainDb = static_cast<float>(gV->num);
            w.bands[i].q = static_cast<float>(qV->num);
        }
        multiout::sanitizeWayEq(w);
        out = w;
        return true;
    }

    void handleSetWayEq(const json::Value& msg, bool remote) {
        if (!cb_.setWayEq || !cb_.multiOutStatus || !cb_.getMultiOut) return;
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"way_eq_error\",\"error\":\"remote\",\"message\":\"Nincs jogosultság.\"}");
            return;
        }
        const auto cur = cb_.getMultiOut();
        const json::Value* outV = msg.get("output");
        if (!outV || outV->type != json::Value::Type::Number || !std::isfinite(outV->num)) {
            sendText("{\"type\":\"way_eq_error\",\"error\":\"invalid_output\",\"message\":\"Hiányzó vagy hibás kimenetszám.\"}");
            return;
        }
        const int outIdx = static_cast<int>(std::lround(outV->num));
        if (std::fabs(outV->num - outIdx) > 1e-6 || outIdx < 0 || outIdx >= cur.numOutputs || outIdx >= multiout::kMaxOutputs) {
            sendText("{\"type\":\"way_eq_error\",\"error\":\"invalid_output\",\"message\":\"Érvénytelen kimenet index.\"}");
            return;
        }
        multiout::WayEq w{};
        std::string err;
        if (!parseWayEq(msg, w, err)) {
            sendText("{\"type\":\"way_eq_error\",\"error\":\"invalid_params\",\"message\":\"" + media::jsonEscape(err) + "\"}");
            return;
        }
        cb_.setWayEq(outIdx, w);
        broadcast("{\"type\":\"multiout\",\"status\":" + cb_.multiOutStatus() + "}");
    }

    void handleMessage(const std::string& text) {
        json::Value msg;
        if (!json::parse(text, msg)) {
            if (cur_ && cur_->claimPending) kill(*cur_, "érvénytelen claim JSON");
            return;
        }
        const json::Value* typeV = msg.get("type");
        if (!typeV) {
            if (cur_ && cur_->claimPending) kill(*cur_, "hiányzó claim típus");
            return;
        }
        const std::string type = typeV->stringOr("");
        // Első beállítás (claim) alatt a kliens kizárólag claim_submit üzenetet küldhet
        if (cur_ && cur_->claimPending) {
            if (type == "claim_submit") handleClaimSubmit(msg);
            else kill(*cur_, "érvénytelen claim üzenet");
            return;
        }
        const json::Value* val = msg.get("val");
        const bool remote = cur_ && cur_->remote;

        // Helyi felderítés (mDNS)
        if (type == "discover") {
            if (remote) {
                sendText("{\"type\":\"discover_error\",\"error\":\"remote\"}");
                return;
            }
            handleDiscover(msg);
            return;
        }

        // Hálózati lejátszók (streamerek) felderítése: csak a saját gépről
        if (type == "discover_streamers") {
            if (remote) {
                sendText(bridge_detail::streamersJson({}, "remote"));
                return;
            }
            handleDiscoverStreamers(msg);
            return;
        }
        // A lejátszási cél (ws-protokoll.md 5.1): csak a saját gépről; elutasításnál a kérő a változatlan célt kapja
        if (type == "streamer_select") {
            if (!cb_.streamerSelect) return;
            const json::Value* idV = msg.get("id");
            const json::Value* modeV = msg.get("mode");
            const std::string id = idV ? idV->stringOr("") : "";
            const std::string mode = modeV ? modeV->stringOr("") : "";
            const bool ok = idV && idV->type == json::Value::Type::String && id.size() <= 64 && mode.size() <= 16 &&
                            cb_.streamerSelect(id, mode, remote);
            if (!ok && !remote && cb_.streamerTargetJson) sendText(cb_.streamerTargetJson());
            return;
        }

        // Távvezérelt célgépek kezelése (csak a saját gépről)
        if (type == "target_pair") {
            if (remote) {
                sendText("{\"type\":\"target_pair_result\",\"ok\":false,\"error\":\"remote\"}");
                return;
            }
            handleTargetPair(msg);
            return;
        }
        if (type == "targets") {
            if (remote) {
                sendText("{\"type\":\"targets\",\"targets\":[]}");
                return;
            }
            sendText(relay_detail::targetsToJson(relayManager_.targets(), false));
            return;
        }
        if (type == "target_forget") {
            if (remote) {
                sendText("{\"type\":\"target_forget_result\",\"ok\":false,\"error\":\"remote\"}");
                return;
            }
            std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            bool ok = relayManager_.forgetTarget(id);
            sendText("{\"type\":\"target_forget_result\",\"ok\":" + std::string(ok ? "true" : "false") + ",\"id\":\"" + media::jsonEscape(id) + "\"}");
            return;
        }

        // A telefon a saját párosítását törli (a telefonon a gép törlésekor), hogy ne maradjon a gép listájában
        if (type == "unpair_self") {
            if (remote && !cur_->deviceId.empty()) {
                const std::string id = cur_->deviceId;
                devices_.erase(std::remove_if(devices_.begin(), devices_.end(), [&](const RemoteDevice& d) { return d.id == id; }),
                               devices_.end());
                for (auto& c : clients_)
                    if (c->remote && c->deviceId == id) kill(*c, "a telefon törölte a párosítást");
                updateMdnsClaimable();
                saveRemoteConfig();
                std::cout << "[WS Bridge] A telefon törölte a párosítását: " << id << ".\n";
                broadcastRemoteState();
            }
            return;
        }

        // A távoli elérés vezérlése: helyi felület teljes joggal, távoli tulajdonos eszközlistával / admin / revoke
        // (a remote_mic_* a telefonos mérőmikrofoné, lent: handleRemoteMic)
        if (type == "get_remote" || type == "set_remote" || (type.rfind("remote_", 0) == 0 && type.rfind("remote_mic_", 0) != 0)) {
            if (!remote) handleRemoteControl(type, msg, false);
            else if (curIsOwner() && (type == "get_remote" || type == "remote_set_admin" || type == "remote_revoke"))
                handleRemoteControl(type, msg, true);
            return;
        }
        if (type == "pair_approve") {
            if (!remote || curIsOwner()) handlePairApprove(msg);
            return;
        }
        if (type == "set_edit_zone") {
            // Ettől kezdve a kliens beállításai és IR-jei erre a kimenetre mennek; válaszként a kimenet állapota
            if (!cur_ || !cb_.getZoneParams || !cb_.setZoneParams) return;
            cur_->editZone = std::clamp(static_cast<int>(num(msg, "zone", 0.0)), 0, multiout::kMaxOutputs - 1);
            sendText(buildStateMessage("zone", false, cur_->editZone));
            return;
        }
        if (type == "set_volume") {
            if (!cb_.setVolume) return;
            const json::Value* m = msg.get("muted");
            cb_.setVolume(std::clamp(num(msg, "level", -1.0), -1.0, 1.0),
                          m && m->type == json::Value::Type::Bool ? (m->b ? 1 : 0) : -1);
            return;
        }
        if (type == "update_install") {
            // Telepítőt indít: csak a saját gépről (a hálózati távirányítóról nem)
            if (!cb_.updateInstall) return;
            std::string err = "remote";
            const std::string ver = msg.get("version") ? msg.get("version")->stringOr("") : "";
            if (!remote && cb_.updateInstall(ver, err)) return;
            sendText("{\"type\":\"update_result\",\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
            return;
        }
        if (type == "open_url") {
            // Média-hivatkozás megnyitása a gépen (a párosított távirányítóról és a helyi felületről is)
            if (!cb_.openUrl) {
                sendText("{\"type\":\"open_url_result\",\"ok\":false,\"error\":\"unsupported\"}");
                return;
            }
            const std::string url = msg.get("url") ? msg.get("url")->stringOr("") : "";
            std::string host;
            if (!isAllowedMediaUrl(url, &host)) {
                sendText("{\"type\":\"open_url_result\",\"ok\":false,\"error\":\"url\"}");
                return;
            }
            if (cur_) {
                const auto now = clock::now();
                if (cur_->lastOpenUrl.time_since_epoch().count() != 0 &&
                    now - cur_->lastOpenUrl < std::chrono::seconds(2)) {
                    sendText("{\"type\":\"open_url_result\",\"ok\":false,\"error\":\"busy\"}");
                    return;
                }
                cur_->lastOpenUrl = now;
            }
            // Szolgáltatás-hivatkozás: az asztali alkalmazásban, ha van, különben a webes lejátszóban (media_url.hpp)
            const std::string target = mediaOpenTarget(url, [this](const std::string& scheme) {
                return cb_.hasUrlHandler && cb_.hasUrlHandler(scheme);
            });
            if (!cb_.openUrl(target)) {
                sendText("{\"type\":\"open_url_result\",\"ok\":false,\"error\":\"failed\"}");
                return;
            }
            sendText("{\"type\":\"open_url_result\",\"ok\":true}");
            // Üres név: a felület a saját nyelvén írja ki („Telefon”), lásd pair.defaultName
            const std::string dev = (cur_ && !cur_->deviceName.empty()) ? cur_->deviceName : "";
            std::cout << "[WS Bridge] Távoli hivatkozás megnyitása: " << (dev.empty() ? "-" : dev) << " (" << host << ").\n";
            const std::string notify = "{\"type\":\"remote_opened_url\",\"device\":\"" + jsonEscape(dev) +
                                       "\",\"host\":\"" + jsonEscape(host) + "\"}";
            for (auto& c : clients_) {
                if (!c->remote) queueText(*c, notify);
            }
            return;
        }
        if (type == "set_audio_opts" || type == "get_audio_opts") {
            if (!cb_.audioOptionsJson) return;
            if (type == "set_audio_opts") {
            if (remote && !curIsAdmin()) {
                sendText("{\"type\":\"error\",\"error\":\"remote\"}");
                return;
            }
            if (cb_.setAudioOptions) {
                if (const json::Value* o = msg.get("opts"); o && o->type == json::Value::Type::Object) cb_.setAudioOptions(*o);
            }
            }
            const std::string reply = "{\"type\":\"audio_opts\"," + cb_.audioOptionsJson().substr(1);
            sendText(reply);
            // A többi nyitott felület (gép, telefon) is az új beállítást lássa: különben a régit mutatja, és a következő
            // ottani módosítás a teljes, elavult állapotot küldené vissza (felülírva ezt a változtatást)
            if (type == "set_audio_opts") broadcast(reply, cur_);
            return;
        }
        if (type == "load_advisor_apply" || type == "load_advisor_undo" || type == "load_advisor_snooze" ||
            type == "live_upsample_retry") {
            handleLoadAdvisor(type, msg, remote);
            return;
        }
        if (type == "error_report_preview" || type == "error_report_send" || type == "error_report_save" ||
            type == "error_report_dismiss_previous" || type == "error_log") {
            if (remote && !curIsAdmin()) {
                sendText("{\"type\":\"error\",\"error\":\"remote\",\"request\":\"" + type + "\"}");
                return;
            }
            if (type == "error_log") {
                // A motor naplója tisztítva (fej nélküli gépnél a távirányító csak így látja)
                int got = 0;
                const int want = static_cast<int>(num(msg, "lines", 0.0));
                const std::string text = cb_.errorLogRead ? cb_.errorLogRead(want, got) : std::string();
                sendText("{\"type\":\"error_log\",\"available\":" + std::string(cb_.errorLogRead ? "true" : "false") +
                         ",\"lines\":" + std::to_string(got) + ",\"text\":\"" + jsonEscapeText(text) + "\"}");
                return;
            }
            auto getStr = [&](const char* k) -> std::string {
                const json::Value* x = msg.get(k);
                return (x && x->type == json::Value::Type::String) ? x->str : std::string();
            };
            const std::string rawKind = getStr("kind");
            const std::string kind = (rawKind == "previous") ? "previous" : "manual";
            const std::string symptom = getStr("symptom");
            const std::string note = getStr("note");
            if (type == "error_report_preview") {
                if (!cb_.errorReportPreview) {
                    sendText("{\"type\":\"error_report_preview\",\"kind\":\"" + kind +
                             "\",\"preview\":\"\",\"bytes\":0,\"configured\":false}");
                    return;
                }
                std::string preview;
                size_t bytes = 0;
                bool configured = false;
                cb_.errorReportPreview(kind, symptom, note, preview, bytes, configured);
                sendText("{\"type\":\"error_report_preview\",\"kind\":\"" + kind + "\",\"preview\":\"" +
                         jsonEscapeText(preview) + "\",\"bytes\":" + std::to_string(bytes) + ",\"configured\":" +
                         (configured ? "true" : "false") + "}");
                return;
            }
            if (type == "error_report_send") {
                if (!cb_.errorReportSend) {
                    sendText("{\"type\":\"error_report_result\",\"ok\":false,\"error\":\"not_configured\"}");
                    return;
                }
                cb_.errorReportSend(kind, symptom, note, [this](bool ok, long long id, const std::string& err) {
                    std::string r = std::string("{\"type\":\"error_report_result\",\"ok\":") + (ok ? "true" : "false");
                    if (ok && id > 0) r += ",\"id\":" + std::to_string(id);
                    if (!ok && !err.empty()) r += ",\"error\":\"" + jsonEscape(err) + "\"";
                    r += "}";
                    postBroadcast(r);
                });
                return;
            }
            if (type == "error_report_save") {
                if (!cb_.errorReportSave) {
                    sendText("{\"type\":\"error_report_saved\",\"ok\":false,\"error\":\"not_ready\"}");
                    return;
                }
                std::string filename, err;
                const bool ok = cb_.errorReportSave(kind, symptom, note, filename, err);
                std::string r = std::string("{\"type\":\"error_report_saved\",\"ok\":") + (ok ? "true" : "false");
                if (ok && !filename.empty()) r += ",\"filename\":\"" + jsonEscape(filename) + "\"";
                if (!ok && !err.empty()) r += ",\"error\":\"" + jsonEscape(err) + "\"";
                r += "}";
                sendText(r);
                return;
            }
            if (type == "error_report_dismiss_previous") {
                if (cb_.errorReportDismissPrevious) cb_.errorReportDismissPrevious();
                sendText("{\"type\":\"error_report_dismissed\",\"ok\":true}");
                return;
            }
        }
        if (type.compare(0, 8, "mic_cal_") == 0) {   // K2: kalibrációtár (room/mic_cal_store.hpp)
            handleMicCal(type, msg);
            return;
        }
        if (type.compare(0, 11, "remote_mic_") == 0) {   // K2: telefonos mérőmikrofon (room/remote_mic_capture.hpp)
            handleRemoteMic(type, msg);
            return;
        }
        if (type == "start_mic_path_test") {
            handleStartMicPathTest(msg, remote);
            return;
        }
                if (type == "start_measurement") {
            handleStartMeasurement(msg, remote);
            return;
        }
        if (type == "stop_measurement" || type == "stop_level_check") {
            if (measure_) measure_->stop();
            if (!measure_ || !measure_->busy()) sendText("{\"type\":\"measurement_stopped\"}");
            return;
        }
        if (type == "start_level_check") {
            handleStartLevelCheck(msg, remote);
            return;
        }
        if (type == "apply_measurement") {
            handleApplyMeasurement(msg);
            return;
        }
        if (type == "measurement_recompute") {
            handleRecomputeMeasurement(msg);
            return;
        }
        if (type == "measurement_delete_point") {
            if (measureDeleteAllowed(remote)) handleDeleteMeasurementPoint(msg);
            return;
        }
        if (type == "measurement_clear_points") {
            if (!measureDeleteAllowed(remote)) return;
            const bool forget = msg.get("forget") && msg.get("forget")->type == json::Value::Type::Bool && msg.get("forget")->b;
            if (measure_) measure_->clearPoints(forget);
            // Mindenkinek: a többi nyitott ablak se mutassa tovább a törölt mérést (mint az utolsó pont törlésénél)
            broadcast("{\"type\":\"measurement_points_updated\",\"point_count\":0,\"points\":[]}");
            return;
        }
        if (type == "measurement_archive_list" || type == "measurement_archive_save" ||
            type == "measurement_archive_open" || type == "measurement_archive_rename" ||
            type == "measurement_archive_delete" || type == "measurement_archive_curve") {
            handleMeasurementArchive(type, msg, remote);
            return;
        }
        if (type == "measurement_ir_save" || type == "measurement_ir_get" || type == "measurement_response_get") {
            handleMeasurementIr(type, msg, remote);
            return;
        }
        if (type == "analysis_request") {
            handleAnalysisRequest(msg, remote);
            return;
        }
        if (type == "list_audio_devices") {
            handleListAudioDevices();
            return;
        }
        if (type == "get_auto_profile_config") {
            sendText(autoProfileConfigMessage());
            return;
        }
        if (type == "set_auto_profile_config") {
            if (remote && !curIsAdmin()) {
                sendText("{\"type\":\"error\",\"error\":\"remote\"}");
                return;
            }
            if (const json::Value* cfg = msg.get("config"); cfg && cfg->type == json::Value::Type::Object) {
                const bool wasEnabled = autoProfile_.enabled;
                // A meglévőre: a régi felület a "bluetooth" kategóriát és a "devices" listát nem küldi, ezek megmaradnak
                autoprofile::mergeConfig(autoProfile_, *cfg);
                // Bekapcsoláskor az első észlelés csak rögzíti a mostani kimenetet (nem tölt be profilt)
                if (autoProfile_.enabled && !wasEnabled) autoWatch_.seen = false;
                if (cb_.saveAutoProfile && !cb_.saveAutoProfile(autoprofile::configJson(autoProfile_)))
                    std::cerr << "[AutoProfile] Figyelem: az auto-profile.json nem írható.\n";
                // Minden felület (és a telefon) ugyanazt lássa
                broadcast(autoProfileConfigMessage());
            }
            return;
        }
        if (type == "set_way_eq") {
            handleSetWayEq(msg, remote);
            return;
        }
        if (type == "set_multiout" || type == "get_multiout") {
            if (type == "set_multiout" && remote && !curIsAdmin()) {
                sendText("{\"type\":\"error\",\"error\":\"remote\"}");
                return;
            }
            if (!cb_.setMultiOut || !cb_.multiOutStatus) return;
            if (type == "set_multiout") {
                handleSetMultiOut(msg);
                broadcast("{\"type\":\"multiout\",\"status\":" + cb_.multiOutStatus() + "}");
            } else {
                sendText("{\"type\":\"multiout\",\"status\":" + cb_.multiOutStatus() + "}");
            }
            return;
        }
        if (type == "engine_quit") {
            // Csak a saját gépen futó felület állíthatja le a motort (a távirányító nem)
            if (!remote && cb_.quitEngine) {
                std::cout << "[WS Bridge] Leállítás a felület kérésére (ablak bezárása).\n";
                cb_.quitEngine();
            }
            return;
        }
        if (type == "subscribe" && cur_) {
            // A kliens maga kéri, kap-e spektrumot, és legfeljebb milyen gyakran (pl. a telefon kímélete)
            cur_->spectrum = !cur_->line && num(msg, "spectrum", 1.0) != 0.0;   // Bluetoothon nincs spektrum
            cur_->spectrumMs = 1000 / std::clamp(static_cast<int>(num(msg, "fps", 60.0)), 1, 60);
            cur_->spectrumStereo = cur_->spectrum && num(msg, "stereo", 0.0) != 0.0;
            cur_->spectrumFine = cur_->spectrum && num(msg, "bands", 160.0) == static_cast<double>(kFineSpectrumBands);
            // „Mit változtat?”: most csak az egész lánc kérhető; ismeretlen értékre nincs válasz, hiba sem
            const json::Value* diff = msg.get("diff");
            cur_->diff = cur_->spectrum && cb_.changeSource && diff && diff->stringOr("") == "chain";
            return;
        }
        if (type == "media") {
            // A gépen szóló lejátszó vezérlése (a felületről és a távirányítóról is)
            const std::string action = msg.get("action") ? msg.get("action")->stringOr("") : "";
            if (media::validAction(action) && cb_.mediaCommand) cb_.mediaCommand(action, num(msg, "position", 0.0));
            return;
        }
        if (type == "video_host" || type == "video_event" || type == "video_paths") {
            // A videó gazdája csak a saját felület lehet: a hálózatról és kulcs nélkül a kérésnek nincs hatása
            if (cur_ && !remote && cur_->keyed && cb_.videoHost) cb_.videoHost(cur_->serial, type, msg);
            return;
        }
        if (type == "video_list") {
            // a filmek címe személyesebb a zenénél: távolról csak rendszergazda jogú, párosított eszköznek
            if (remote && !curIsAdmin()) sendText("{\"type\":\"video_list\",\"items\":[],\"error\":\"remote\"}");
            else if (cur_ && cb_.videoList) cb_.videoList(cur_->serial);
            return;
        }
        if (type == "video_set") {
            // A pillanatkép fájlt ír a gépre: távolról csak rendszergazda kérheti
            if (remote && !curIsAdmin() && msg.get("key") && msg.get("key")->stringOr("") == "snapshot") return;
            if (cb_.videoSet) cb_.videoSet(msg, remote);
            return;
        }
        if (type == "set_display") {
            // Kis kijelző (Pi) bejelentkezése és gépváltása: jogosultság megegyezik a zenevezérléssel (media).
            // Ismeretlen vagy hibás mezőérték esetén a kérésnek nincs hatása.
            if (!cur_) return;
            const json::Value* piV = msg.get("pi");
            const json::Value* machV = msg.get("pi_machine");
            if (!piV && !machV) return;
            if (piV && piV->type != json::Value::Type::Bool) return;
            std::string nextMachine;
            if (machV) {
                if (machV->type != json::Value::Type::String || !isValidPiMachine(machV->str)) return;
                nextMachine = machV->str;
            }
            const bool beforePi = hasPiDisplay();
            const std::string beforeMachine = piMachine_;
            if (piV) cur_->piDisplay = piV->b;
            const bool afterPi = hasPiDisplay();
            if (!nextMachine.empty() && afterPi) piMachine_ = nextMachine;
            if (beforePi != afterPi || (afterPi && beforeMachine != piMachine_)) {
                broadcastDisplayState();
            }
            return;
        }
        if (type == "player_open" || type == "player_stop") {
            // A beépített lejátszó: fájlt csak a saját gépről lehet megnyitni (a hálózatról tetszőleges útvonalat nem);
            // a lejátszás vezérlése a "media" paranccsal a távirányítóról is megy
            if (remote) {
                sendText("{\"type\":\"player_result\",\"ok\":false,\"error\":\"remote\"}");
                return;
            }
            if (type == "player_stop") {
                if (cb_.playerStop) cb_.playerStop();
                sendText("{\"type\":\"player_result\",\"ok\":true}");
                return;
            }
            const std::string path = msg.get("path") ? msg.get("path")->stringOr("") : "";
            std::string err = "unsupported";
            const bool ok = !path.empty() && path.size() < 4096 && cb_.playerOpen && cb_.playerOpen(path, err);
            sendText(ok ? std::string("{\"type\":\"player_result\",\"ok\":true}")
                        : "{\"type\":\"player_result\",\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
            return;
        }
        if (type == "library_art") {
            const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            std::string mime, bytes;
            if (!id.empty() && id.size() <= 64 && cb_.libraryArt && cb_.libraryArt(id, mime, bytes) && bytes.size() <= kBridgeMaxArtBytes) {
                const std::vector<uint8_t> raw(bytes.begin(), bytes.end());
                sendText("{\"type\":\"library_art\",\"id\":\"" + jsonEscape(id) + "\",\"mime\":\"" + jsonEscape(mime) +
                         "\",\"data\":\"" + Base64::encode(raw) + "\"}");
            } else {
                sendText("{\"type\":\"library_art\",\"id\":\"" + jsonEscape(id) + "\"}");
            }
            return;
        }
        if ((type == "library" || type.rfind("library_", 0) == 0) && cb_.libraryRequest) {
            const std::string reply = cb_.libraryRequest(type, msg, remote && !curIsAdmin());
            if (!reply.empty()) sendText(reply);
            return;
        }
        if ((type.rfind("queue_", 0) == 0 || type.rfind("playlist_", 0) == 0) && cb_.queueRequest) {
            if (cb_.senderIsAdmin) *cb_.senderIsAdmin = curIsAdmin();
            if (cb_.hasRemoteClient) *cb_.hasRemoteClient = hasRemoteClient();
            const std::string reply = cb_.queueRequest(type, msg, remote);
            if (!reply.empty()) sendText(reply);
            return;
        }
        const bool marking = type.rfind("mark_", 0) == 0;
        if ((marking || type == "marks_get" || type == "loop_set" || type == "stop_after") && cb_.playbackRequest) {
            const std::string reply = cb_.playbackRequest(type, msg, remote && !curIsAdmin());
            if (reply.empty()) { statusNow_ = true; return; }
            sendText(reply);
            if (marking && reply.find(",\"error\":\"") == std::string::npos) {
                const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
                const bool video = id.rfind("v_", 0) == 0;
                for (auto& c : clients_)
                    if (c.get() != cur_ && !c->claimPending && (!video || isClientAdmin(*c))) queueText(*c, reply);
            }
            return;
        }
        if (type.rfind("radio_", 0) == 0 && cb_.radioRequest) {
            // a lista szerkesztése: a saját gépről vagy adminisztrátor távirányítóról (mint a zenetár mappái)
            const std::string reply = cb_.radioRequest(type, msg, remote && !curIsAdmin());
            if (!reply.empty()) sendText(reply);
            return;
        }
        if ((type.rfind("phone_track", 0) == 0) && cb_.phoneTrackRequest) {
            const std::string reply = cb_.phoneTrackRequest(type, msg, remote);
            if (!reply.empty()) sendText(reply);
            return;
        }
        if (type == "get_media_art") {
            const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            std::string mime, bytes, url;
            if (id.empty() || id.size() > 64 || !cb_.mediaArt || !cb_.mediaArt(id, mime, bytes, url)) {
                sendText("{\"type\":\"media_art\",\"id\":\"" + jsonEscape(id) + "\"}");
            } else if (!url.empty()) {
                sendText("{\"type\":\"media_art\",\"id\":\"" + jsonEscape(id) + "\",\"url\":\"" + jsonEscape(url) + "\"}");
            } else if (!bytes.empty() && bytes.size() <= kBridgeMaxArtBytes) {
                const std::vector<uint8_t> raw(bytes.begin(), bytes.end());
                sendText("{\"type\":\"media_art\",\"id\":\"" + jsonEscape(id) + "\",\"mime\":\"" + jsonEscape(mime) +
                         "\",\"data\":\"" + Base64::encode(raw) + "\"}");
            } else {
                sendText("{\"type\":\"media_art\",\"id\":\"" + jsonEscape(id) + "\"}");
            }
            return;
        }
        if (type == "get_media_lyrics") {
            std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
            if (id.size() > 64) id.clear();   // ilyen azonosítót a motor nem ad ki
            sendText(!id.empty() && cb_.mediaLyrics ? cb_.mediaLyrics(id)
                                                    : "{\"type\":\"media_lyrics\",\"id\":\"" + jsonEscape(id) + "\"}");
            return;
        }
        if (type == "get_bt_info") {
            // A Bluetooth-tartalékhoz: fut-e a gép Bluetooth-csatornája, és mi a gép Bluetooth-címe
            sendText(std::string("{\"type\":\"bt_info\",\"available\":") + (bt_.isOpen() ? "true" : "false") +
                     ",\"addr\":\"" + jsonEscape(bt_.address()) + "\"}");
            return;
        }
        if (type == "ping") {
            std::string pong = "{\"type\":\"pong\"";
            const json::Value* tVal = msg.get("t");
            if (tVal) {
                if (tVal->type == json::Value::Type::Number) {
                    pong += ",\"t\":" + std::to_string(static_cast<int64_t>(tVal->numberOr(0.0)));
                } else if (tVal->type == json::Value::Type::String) {
                    pong += ",\"t\":\"" + jsonEscape(tVal->str) + "\"";
                }
            }
            pong += "}";
            sendText(pong);
            return;
        }
        if (type == "hello" || type == "get_state") {
            if (type == "hello") recordClientVersion(msg);
            // a visszaállítás állapota ELŐBB megy: a felület így tudja, hogy a motor állapotát nem tolja vissza
            if (!remote && cb_.restoreStatus) {
                const std::string r = cb_.restoreStatus();
                if (!r.empty()) sendText(r);
            }
            sendText(buildStateMessage());
            // a lejátszási cél (5.2): a hello utáni állapotban is; a telefon (távoli kliens) még nem kapja
            if (!remote && cb_.streamerTargetJson) sendText(cb_.streamerTargetJson());
            return;
        }
        if ((type == "restore_choice" || type == "restore_mode") && !remote) {
            if (cb_.restoreRequest) cb_.restoreRequest(type, msg);
            if (type == "restore_choice" && activeIrId_.empty()) identifyStoredIr();   // a mentett szűrő most töltődött vissza
            if (cb_.restoreStatus) {
                const std::string r = cb_.restoreStatus();
                if (!r.empty()) sendText(r);
            }
            // a döntés után a motor tényleges állapota (a visszaállított vagy az alap) megy a felületre
            if (type == "restore_choice") sendText(buildStateMessage());
            return;
        }
        if (type == "save_presets") {
            // A felület a teljes profil-dokumentumot küldi JSON szövegként; csak érvényes JSON-t tárolunk
            const json::Value* d = msg.get("data");
            const std::string doc = d ? d->stringOr("") : "";
            json::Value check;
            if (!doc.empty() && doc.size() <= kBridgeMaxPresetBytes && json::parse(doc, check) &&
                check.type == json::Value::Type::Object && cb_.setPresets) {
                // A felület a lánc nélküli profilt maga tölti be, és előbb a dokumentumot küldi: itt derül ki, mi szólt előtte
                if (cb_.getPresets && cb_.getParams) autoprofile::noteActiveChange(cb_.getPresets(), check, cb_.getParams(), profileDelay_);
                cb_.setPresets(doc);
                markSync(true);
            }
            return;
        }
        if (type == "load_profile") {
            handleLoadProfile(msg);
            return;
        }
        if (type == "ir_curve_get") {
            if (hasIrCurve() && cur_) requestIrCurve(cur_->serial);
            return;
        }
        if (type == "ir_select" || type == "ir_delete") {
            const json::Value* idV = msg.get("id");
            const std::string id = idV ? idV->stringOr("") : "";
            if (type == "ir_delete") {
                // A betöltött IR marad (a konvolver tovább szól vele), csak a tárból törlődik. Az azonosítója is megszűnik:
                // a state.ir.id csak akkor van kitöltve, ha a szűrő a tárból visszatölthető
                if (isValidIrId(id) && cb_.removeLibraryIr) {
                    cb_.removeLibraryIr(id);
                    if (id == activeIrId_) {
                        activeIrId_.clear();
                        broadcast(buildStateMessage("ir"));
                    }
                }
            } else if (!selectLibraryIr(id, msg.get("zone") ? std::clamp(static_cast<int>(num(msg, "zone", 0.0)), 0, multiout::kMaxOutputs - 1) : editZone())) {
                sendText("{\"type\":\"ir_missing\",\"id\":\"" + jsonEscape(isValidIrId(id) ? id : "") + "\"}");
            }
            return;
        }
        if (type == "set_language") {
            // Csak rövid nyelvkód (a–z): a motor fájlba írja, és a tálcamenü is erre vált (távirányítóról nem)
            if (remote) return;
            const std::string l = val ? val->stringOr("") : "";
            const bool valid = l.size() >= 2 && l.size() <= 8 &&
                               std::all_of(l.begin(), l.end(), [](char c) { return c >= 'a' && c <= 'z'; });
            if (valid && cb_.setLanguage) cb_.setLanguage(l);
            return;
        }
        if (type == "set_output_sink") {
            const std::string s = val ? val->stringOr("") : msg.get("sink") ? msg.get("sink")->stringOr("") : "";
            if (!s.empty() && cb_.setOutputSink) {
                // A váltás előtti kimenet rögzítése (ha bekapcsolás óta még nem volt észlelés), hogy a mostani váltás
                // már profilt töltsön
                if (autoProfile_.enabled && !autoWatch_.seen) observeOutput(currentOutput(""), false);
                cb_.setOutputSink(s);
                observeOutput(currentOutput(s), true);
            }
            return;
        }
        if (!cb_.getParams || !cb_.setParams) return;
        if (type == "set_quality_tier" || type == "undo_quality_tier") {
            handleQualityTier(type, msg, remote);
            return;
        }
        if (type == "set_live_cap_mode" || type == "set_live_cap_app") {
            handleLiveCap(type, msg, remote);
            return;
        }

        // "zone": a 2–4. kimenet saját lánca (több kimenetnél); 0 vagy hiányzik: a fő lánc
        const int zone = msg.get("zone") ? std::clamp(static_cast<int>(num(msg, "zone", 0.0)), 0, multiout::kMaxOutputs - 1)
                                         : editZone();
        if (zone > 0 && (!cb_.getZoneParams || !cb_.setZoneParams)) return;
        ParamData p = zone > 0 ? cb_.getZoneParams(zone) : cb_.getParams();
        const ParamData before = p;
        bool changed = true;
        // A felület a set_eq / get_eq_response üzenethez sorszámot ad; a válasz visszaküldi,
        // így a felület tudja, melyik sávállapothoz tartozik a görbe.
        const double reqSeq = num(msg, "seq", -1.0);

        bool eqChanged = false;
        if (type == "set_preamp" && val) {
            p.preampDb = static_cast<float>(val->numberOr(0.0));
        } else if (type.rfind("set_module_", 0) == 0 && val) {
            const std::string mod = type.substr(11);
            const bool on = val->numberOr(0.0) != 0.0;
            if (mod == "eq") p.set(kFlagEq, on);
            else if (mod == "crossfeed") p.set(kFlagCrossfeed, on);
            else if (mod == "convolver") p.set(kFlagConvolver, on);
            else if (mod == "limiter") p.set(kFlagLimiter, on);
            else if (mod == "bass") p.set(kFlagBass, on);
            else if (mod == "magic") p.set(kFlagMagic, on);
            else if (mod == "mono") p.set(kFlagMono, on);
            else if (mod == "autogain") p.set(kFlagAutogain, on);
            else if (mod == "outstage") p.set(kFlagOutStage, on);
            else if (mod == "loudness") p.set(kFlagLoudness, on);
            else if (mod == "stereo") p.set(kFlagStereoTools, on);
            else if (mod == "harmonics") p.set(kFlagHarmonics, on);
            else if (mod == "compressor") p.set(kFlagCompressor, on);
            else changed = false;
            // Az EQ és a Konvolver egymást kizárja: a másik kikapcsolódik
            if (on && mod == "eq") { p.set(kFlagConvolver, false); p.convCompare = 0; }
            if (on && mod == "convolver") { p.set(kFlagEq, false); p.eqCompare = 0; }
            if (!on && mod == "eq") p.eqCompare = 0;              // kikapcsolt modulnál az A/B is kikapcsol
            if (!on && mod == "convolver") p.convCompare = 0;
            if (!on && mod == "bass") p.bassCompare = p.bassListen = 0;
            if (!on && mod == "mono") p.monoCompare = 0;
            if (!on && mod == "loudness") p.loudCompare = 0;
            if (!on && mod == "stereo") p.stCompare = 0;
            if (!on && mod == "harmonics") p.harmCompare = p.harmSolo = 0;
            if (!on && mod == "compressor") p.compCompare = 0;
        } else if (type == "set_eq_compare") {
            p.eqCompare = num(msg, "compare", p.eqCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_conv_compare") {
            p.convCompare = num(msg, "compare", p.convCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_bass_compare") {
            p.bassCompare = num(msg, "compare", p.bassCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_mono_compare") {
            p.monoCompare = num(msg, "compare", p.monoCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_loudness_compare") {
            p.loudCompare = num(msg, "compare", p.loudCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_stereo_compare") {
            p.stCompare = num(msg, "compare", p.stCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_harmonics") {   // részleges is lehet; hibás mezőnél nincs változás (harmonics_json.hpp)
            if (const std::string bad = harm::applyMessage(msg, p); !bad.empty()) {
                sendText("{\"type\":\"error\",\"error\":\"harmonics\",\"reason\":\"" + bad + "\"}");
                return;
            }
        } else if (type == "set_harmonics_compare") {
            p.harmCompare = num(msg, "compare", p.harmCompare) != 0.0 ? 1 : 0;
        } else if (type == "set_compressor") {   // részleges is lehet; hibás mezőnél nincs változás (compressor_json.hpp)
            if (const std::string bad = comp::applyMessage(msg, p); !bad.empty()) {
                sendText("{\"type\":\"error\",\"error\":\"compressor\",\"reason\":\"" + bad + "\"}");
                return;
            }
        } else if (type == "set_compressor_compare") {
            p.compCompare = num(msg, "compare", p.compCompare) != 0.0 ? 1 : 0;
        } else if (type == "get_harmonics_model") {
            sendText(harm::modelJson(p, reqSeq));
            return;
        } else if (type == "set_mono") {
            // S2: 10–60 Hz, 1 Hz-es lépés. A tört érték a legközelebbi egészre kerekedik (régen csonkolódott). Csak a 0 és
            // a 0 alatti érték (és a NaN) kapcsol ki; a tartományon kívüli pozitív érték a szélre áll (9,4 -> 10, 61 -> 60).
            {
                const double hz = num(msg, "subsonic", p.subsonicHz);
                p.subsonicHz = !(hz > 0.0) ? 0
                             : static_cast<int32_t>(std::clamp(std::round(hz), static_cast<double>(kSubsonicMinHz),
                                                               static_cast<double>(kSubsonicMaxHz)));
            }
            p.monoAmount = static_cast<float>(num(msg, "amount", p.monoAmount));
            p.monoFreqHz = static_cast<float>(num(msg, "freq", p.monoFreqHz));
            // Elhagyható mezők: 0 IIR, 1 FIR (a 2 = FFT fenntartva, a sanitizeParams szabálya szerint FIR lesz). Hiányzó
            // vagy nem szám érték: marad a régi, így a régi kliens üzenete nem állítja vissza a módot
            const auto mode = [&msg](const char* key, int32_t def) {
                const json::Value* v = msg.get(key);
                return v && v->type == json::Value::Type::Number ? static_cast<int32_t>(std::clamp(v->num, 0.0, 1.0)) : def;
            };
            p.monoMode = mode("mode", p.monoMode);
            p.subsonicMode = mode("subMode", p.subsonicMode);
        } else if (type == "set_outstage") {
            p.chDelayMs[0] = static_cast<float>(num(msg, "delayL", p.chDelayMs[0]));
            p.chDelayMs[1] = static_cast<float>(num(msg, "delayR", p.chDelayMs[1]));
            p.chGainDb[0] = static_cast<float>(num(msg, "gainL", p.chGainDb[0]));
            p.chGainDb[1] = static_cast<float>(num(msg, "gainR", p.chGainDb[1]));
            p.chInvert[0] = num(msg, "invertL", p.chInvert[0]) != 0.0 ? 1 : 0;
            p.chInvert[1] = num(msg, "invertR", p.chInvert[1]) != 0.0 ? 1 : 0;
            p.ditherMode = static_cast<int32_t>(num(msg, "dither", p.ditherMode));
            p.ditherBits = static_cast<int32_t>(num(msg, "bits", p.ditherBits));
        } else if (type == "set_autogain") {
            p.agcTargetLufs = static_cast<float>(num(msg, "target", p.agcTargetLufs));
            p.agcMaxGainDb = static_cast<float>(num(msg, "maxGain", p.agcMaxGainDb));
        } else if (type == "set_crossfeed") {
            p.crossfeedFcut = static_cast<float>(num(msg, "fcut", p.crossfeedFcut));
            p.crossfeedFeedDb = static_cast<float>(num(msg, "feed", p.crossfeedFeedDb));
            p.crossfeedPreset = static_cast<int32_t>(num(msg, "preset", p.crossfeedPreset));
        } else if (type == "set_eq_mode" && val) {
            const std::string m = val->stringOr("");
            const int mode = m == "iir" ? 0 : m == "fir" ? 1 : m == "fft" ? 2 : m == "spm" ? 3
                           : static_cast<int>(val->numberOr(0.0));
            p.eqMode = std::clamp(mode, 0, 3);
            // Elhagyható mező: a mély sávok kezelése FIR / FFT módban (0 = pontos, 1 = végig lineáris). Ha hiányzik
            // (telefon, régebbi felület), a mostani állás marad.
            if (const json::Value* lb = msg.get("eqLowBands"); lb && lb->type == json::Value::Type::Number)
                p.set(kFlagEqLinearBass, lb->num != 0.0);
            eqChanged = true;
        } else if (type == "set_decramp" && val) {
            p.eqDecramp = std::clamp(static_cast<int32_t>(val->numberOr(0.0)), 0, 3);
            eqChanged = true;
        } else if (type == "set_limiter") {
            p.limMode = static_cast<int32_t>(num(msg, "mode", p.limMode));
            p.limOversampling = static_cast<int32_t>(num(msg, "oversampling", p.limOversampling));
            p.limDither = static_cast<int32_t>(num(msg, "dither", p.limDither));
            p.limThresholdDb = static_cast<float>(num(msg, "threshold", p.limThresholdDb));
            p.limLookaheadMs = static_cast<float>(num(msg, "lookahead", p.limLookaheadMs));
            p.limAttackMs = static_cast<float>(num(msg, "attack", p.limAttackMs));
            p.limReleaseMs = static_cast<float>(num(msg, "release", p.limReleaseMs));
            p.limGainBoost = num(msg, "boost", p.limGainBoost) != 0.0 ? 1 : 0;
            p.limStereoLink = static_cast<float>(num(msg, "stereoLink", p.limStereoLink));
            p.limAlr = num(msg, "alr", p.limAlr) != 0.0 ? 1 : 0;
            p.limAlrAttackMs = static_cast<float>(num(msg, "alrAttack", p.limAlrAttackMs));
            p.limAlrReleaseMs = static_cast<float>(num(msg, "alrRelease", p.limAlrReleaseMs));
            p.limAlrKneeDb = static_cast<float>(num(msg, "alrKnee", p.limAlrKneeDb));
            p.limAlrKneeSmoothDb = static_cast<float>(num(msg, "alrKneeSmooth", p.limAlrKneeSmoothDb));
            p.limInputGainDb = static_cast<float>(num(msg, "inputGain", p.limInputGainDb));
            p.limOutputGainDb = static_cast<float>(num(msg, "outputGain", p.limOutputGainDb));
        } else if (type == "set_bass") {
            p.bassAmountDb = static_cast<float>(num(msg, "amount", p.bassAmountDb));
            p.bassHarmonics = static_cast<float>(num(msg, "harmonics", p.bassHarmonics));
            p.bassScopeHz = static_cast<float>(num(msg, "scope", p.bassScopeHz));
            p.bassFloorHz = static_cast<float>(num(msg, "floor", p.bassFloorHz));
            p.bassBlend = static_cast<float>(num(msg, "blend", p.bassBlend));
            p.bassFloorActive = num(msg, "floorActive", p.bassFloorActive) != 0.0 ? 1 : 0;
            p.bassListen = num(msg, "listen", p.bassListen) != 0.0 ? 1 : 0;
            p.bassInputGainDb = static_cast<float>(num(msg, "inputGain", p.bassInputGainDb));
            p.bassOutputGainDb = static_cast<float>(num(msg, "outputGain", p.bassOutputGainDb));
        } else if (type == "set_loudness") {
            p.loudVolumeDb = static_cast<float>(num(msg, "volume", p.loudVolumeDb));
            p.loudInputDb = static_cast<float>(num(msg, "inputGain", p.loudInputDb));
            p.loudOutputDb = static_cast<float>(num(msg, "outputGain", p.loudOutputDb));
            p.loudStd = static_cast<int32_t>(num(msg, "std", p.loudStd));
            p.loudMode = static_cast<int32_t>(num(msg, "mode", p.loudMode));
            p.loudHclip = num(msg, "hclip", p.loudHclip) != 0.0 ? 1 : 0;
            p.loudHclipRangeDb = static_cast<float>(num(msg, "hclipRange", p.loudHclipRangeDb));
            p.loudApprox = static_cast<int32_t>(num(msg, "approx", p.loudApprox));
        } else if (type == "set_stereo") {
            p.stInputGainDb = static_cast<float>(num(msg, "inputGain", p.stInputGainDb));
            p.stOutputGainDb = static_cast<float>(num(msg, "outputGain", p.stOutputGainDb));
            p.stBalanceIn = static_cast<float>(num(msg, "balanceIn", p.stBalanceIn));
            p.stBalanceOut = static_cast<float>(num(msg, "balanceOut", p.stBalanceOut));
            p.stSoftclip = num(msg, "softclip", p.stSoftclip) != 0.0 ? 1 : 0;
            p.stMutel = num(msg, "mutel", p.stMutel) != 0.0 ? 1 : 0;
            p.stMuter = num(msg, "muter", p.stMuter) != 0.0 ? 1 : 0;
            p.stPhasel = num(msg, "phasel", p.stPhasel) != 0.0 ? 1 : 0;
            p.stPhaser = num(msg, "phaser", p.stPhaser) != 0.0 ? 1 : 0;
            p.stMode = static_cast<int32_t>(num(msg, "mode", p.stMode));
            p.stSlevDb = static_cast<float>(num(msg, "slev", p.stSlevDb));
            p.stSbal = static_cast<float>(num(msg, "sbal", p.stSbal));
            p.stMlevDb = static_cast<float>(num(msg, "mlev", p.stMlevDb));
            p.stMpan = static_cast<float>(num(msg, "mpan", p.stMpan));
            p.stStereoBase = static_cast<float>(num(msg, "stereoBase", p.stStereoBase));
            p.stDelayMs = static_cast<float>(num(msg, "delay", p.stDelayMs));
            p.stScLevel = static_cast<float>(num(msg, "scLevel", p.stScLevel));
            p.stStereoPhase = static_cast<float>(num(msg, "stereoPhase", p.stStereoPhase));
            p.stDryDb = static_cast<float>(num(msg, "dry", p.stDryDb));
            p.stWetDb = static_cast<float>(num(msg, "wet", p.stWetDb));
        } else if (type == "set_magic") {
            p.magicAmount = static_cast<float>(num(msg, "amount", p.magicAmount));
            p.magicCompare = num(msg, "compare", p.magicCompare) != 0.0 ? 1 : 0;
            p.magicCharacter = static_cast<int32_t>(num(msg, "character", p.magicCharacter));
            p.magicContent = static_cast<int32_t>(num(msg, "content", p.magicContent));
        } else if (type == "set_convolver") {
            p.convIrWidth = static_cast<int32_t>(num(msg, "irWidth", p.convIrWidth));
            p.convAutogain = num(msg, "autogain", p.convAutogain) != 0.0 ? 1 : 0;
            p.convDryDb = static_cast<float>(num(msg, "dry", p.convDryDb));
            p.convWetDb = static_cast<float>(num(msg, "wet", p.convWetDb));
            p.convInputGainDb = static_cast<float>(num(msg, "inputGain", p.convInputGainDb));
            p.convOutputGainDb = static_cast<float>(num(msg, "outputGain", p.convOutputGainDb));
        } else if (type == "set_phase_smooth") {
            // S10-M2: {"enabled": bool, "sections": [{"f0": Hz, "q": szám}, …]} (legfeljebb 4). A tartományt a
            // sanitizeParams vágja (30–300 Hz, Q 0,3–3). Hibás vagy hiányzó mezőnél nincs változás, a küldő
            // {"type":"error","error":"phase_smooth","reason":"…"} választ kap. Csak a fő lánc kaphatja (S10 zár).
            const auto fail = [this](const char* reason) {
                sendText(std::string("{\"type\":\"error\",\"error\":\"phase_smooth\",\"reason\":\"") + reason + "\"}");
            };
            if (zone > 0) { fail("zone"); return; }
            const json::Value* en = msg.get("enabled");
            const json::Value* secs = msg.get("sections");
            if (!en || en->type != json::Value::Type::Bool) { fail("enabled"); return; }
            if (!secs || secs->type != json::Value::Type::Array) { fail("sections"); return; }
            if (secs->arr.size() > static_cast<size_t>(kPhaseSmoothMaxSections)) { fail("too_many_sections"); return; }
            float f0[kPhaseSmoothMaxSections] = {}, q[kPhaseSmoothMaxSections] = {};
            int n = 0;
            for (const auto& sec : secs->arr) {
                const json::Value* fv = sec.get("f0");
                const json::Value* qv = sec.get("q");
                if (!fv || fv->type != json::Value::Type::Number || !qv || qv->type != json::Value::Type::Number) {
                    fail("section");
                    return;
                }
                f0[n] = static_cast<float>(fv->num);
                q[n] = static_cast<float>(qv->num);
                ++n;
            }
            p.set(kFlagPhaseSmooth, en->b);
            p.psCount = n;
            for (int k = 0; k < n; ++k) { p.psF0Hz[k] = f0[k]; p.psQ[k] = q[k]; }
        } else if (type == "clear_ir") {
            if (zone > 0) {
                activeIrIds_[zone].clear();
                if (cb_.setZoneIr) cb_.setZoneIr(zone, IrData{});
                sendText(buildStateMessage("ir", false, zone));
                return;
            }
            activeIrId_.clear();
            if (cb_.setIr) cb_.setIr(IrData{});
            broadcast(buildStateMessage("ir"));
            return;
        } else if (type == "get_eq_response") {
            int ch = -1;
            if (const json::Value* cv = msg.get("channel")) {
                if (cv->str == "R" || cv->str == "1") ch = 1;
                else if (cv->str == "L" || cv->str == "0") ch = 0;
            }
            requestEqResponse(p, reqSeq, ch);
            return;
        } else if (type == "set_eq") {
            const json::Value* bands = msg.get("bands");
            const json::Value* bandsR = msg.get("bandsR");
            if ((!bands || bands->type != json::Value::Type::Array) && (!bandsR || bandsR->type != json::Value::Type::Array)) return;
            if (const json::Value* sp = msg.get("split")) p.eqSplit = sp->numberOr(0) != 0.0 ? 1 : 0;
            else if (const json::Value* sp2 = msg.get("eqSplit")) p.eqSplit = sp2->numberOr(0) != 0.0 ? 1 : 0;
            const std::string chScope = msg.get("channel") ? msg.get("channel")->str : "";
            if (chScope == "all") p.eqSplit = 0;
            if (msg.get("delayL") || msg.get("delayR") || msg.get("gainL") || msg.get("gainR") || msg.get("invertL") || msg.get("invertR")) {
                p.chDelayMs[0] = static_cast<float>(num(msg, "delayL", p.chDelayMs[0]));
                p.chDelayMs[1] = static_cast<float>(num(msg, "delayR", p.chDelayMs[1]));
                p.chGainDb[0] = static_cast<float>(num(msg, "gainL", p.chGainDb[0]));
                p.chGainDb[1] = static_cast<float>(num(msg, "gainR", p.chGainDb[1]));
                p.chInvert[0] = num(msg, "invertL", p.chInvert[0]) != 0.0 ? 1 : 0;
                p.chInvert[1] = num(msg, "invertR", p.chInvert[1]) != 0.0 ? 1 : 0;
                p.set(kFlagOutStage, true);
            }
            // A sávokhoz tartozó előerősítés ugyanabban az üzenetben: a kettő egyszerre lép életbe
            if (const json::Value* pre = msg.get("preamp")) p.preampDb = static_cast<float>(pre->numberOr(p.preampDb));
            auto parseBands = [&](const json::Value* arrVal, EqBandPod* outArr, uint32_t& outCount) {
                outCount = 0;
                for (const auto& b : arrVal->arr) {
                    if (outCount >= kMaxEqBands) break;
                    EqBandPod& out = outArr[outCount++];
                    out = EqBandPod{};
                    out.type = static_cast<int32_t>(num(b, "type", 1.0));
                    out.mode = static_cast<int32_t>(num(b, "mode", 0.0));
                    out.slope = static_cast<int32_t>(num(b, "slope", 0.0));
                    out.freq = static_cast<float>(num(b, "freq", 1000.0));
                    out.gainDb = static_cast<float>(num(b, "gain", 0.0));
                    out.q = static_cast<float>(num(b, "q", 4.36));
                    out.width = static_cast<float>(num(b, "width", 4.0));
                }
            };
            if (bands && bands->type == json::Value::Type::Array) {
                if (chScope == "R") {
                    p.eqSplit = 1;
                    parseBands(bands, p.bandsR, p.numBandsR);
                } else {
                    parseBands(bands, p.bands, p.numBands);
                }
            }
            if (bandsR && bandsR->type == json::Value::Type::Array) {
                p.eqSplit = 1;
                parseBands(bandsR, p.bandsR, p.numBandsR);
            }
            eqChanged = true;
        } else {
            changed = false;
        }

        if (changed) {
            if (cb_.compressorTouched && (type == "set_compressor" || type == "set_compressor_compare" || type == "set_module_compressor"))
                cb_.compressorTouched();
            p.set(kFlagInitialized, true);
            sanitizeParams(p);
            // Változatlan beállításnál nincs újraalkalmazás és nincs mentés (a mentés csak valódi változás után fut)
            if (std::memcmp(&p, &before, sizeof(ParamData)) != 0) {
                if (zone > 0) {
                    cb_.setZoneParams(zone, p);
                } else {
                    cb_.setParams(p);
                    markSync();
                }
            }
            if (eqChanged) requestEqResponse(p, reqSeq);
            // A fokozat („Egyéni”), az élő út léptetése és a becsült késés a motor számítása: ha változott, a küldő is
            // megkapja az új state.quality-t (tiszta késésváltozásnál 120 ms-os összevonással, hogy húzás közben ne
            // menjen minden lépésnél teljes állapot).
            const uint32_t sr = qualityRate();
            uint32_t ovBefore = 0, ovAfter = 0;
            const ParamData liveBefore = qualityLiveParams(before, sr, &ovBefore);
            const ParamData liveAfter = qualityLiveParams(p, sr, &ovAfter);
            if (ovBefore != ovAfter || liveq::matchTierParams(before) != liveq::matchTierParams(p)) {
                if (qualitySyncClient_ == cur_ && qualitySyncZone_ == zone) {
                    qualitySyncPending_ = false;
                    qualitySyncClient_ = nullptr;
                }
                sendText(buildStateMessage("sync", false, zone));
            } else {
                ParamData beforeClean = before;
                sanitizeParams(beforeClean);
                const liveq::FirLatency fir = qualityFirLatency(sr);
                const bool latChanged =
                    liveq::chainLatency(liveBefore, sr, fir) != liveq::chainLatency(liveAfter, sr, fir) ||
                    liveq::chainLatency(beforeClean, sr, fir, cb_.playerLongFilter) !=
                        liveq::chainLatency(p, sr, fir, cb_.playerLongFilter);
                if (latChanged) markQualitySync(zone);
            }
        }
    }

    static std::string jsonEscape(const std::string& in) {
        std::string out;
        for (char c : in) {
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
            else out += c;
        }
        return out;
    }

public:
    /**
     * Többsoros szöveg (napló, jelentés előnézete) JSON-karakterlánccá: a sortörés \n marad (a jsonEscape szóközzé
     * tenné), a \r elmarad, a hibás UTF-8 bájt (pl. egy 400 bájtnál elvágott ékezetes sor vége) '?' lesz, mert a
     * böngésző hibás UTF-8 szövegkeretnél bontja a kapcsolatot.
     */
    static std::string jsonEscapeText(const std::string& in) {
        std::string out;
        out.reserve(in.size() + 16);
        const size_t n = in.size();
        for (size_t i = 0; i < n;) {
            const unsigned char c = static_cast<unsigned char>(in[i]);
            if (c < 0x80) {
                if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
                else if (c == '\n') out += "\\n";
                else if (c == '\t') out += "\\t";
                else if (c == '\r') {}
                else if (c < 0x20 || c == 0x7f) out += ' ';
                else out += static_cast<char>(c);
                ++i;
                continue;
            }
            size_t len = 0;
            uint32_t cp = 0;
            if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
            else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
            else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
            bool ok = len > 0 && i + len <= n;
            for (size_t k = 1; ok && k < len; ++k) {
                const unsigned char cc = static_cast<unsigned char>(in[i + k]);
                if ((cc & 0xC0) != 0x80) ok = false;
                else cp = (cp << 6) | (cc & 0x3F);
            }
            // Túl hosszú kódolás, helyettesítő tartomány és 0x10FFFF fölötti érték is hibás
            if (ok && ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
                       (cp >= 0xD800 && cp <= 0xDFFF)))
                ok = false;
            if (ok) { out.append(in, i, len); i += len; }
            else { out += '?'; ++i; }
        }
        return out;
    }

private:
    static void appendFloat(std::string& s, double v, int decimals) {
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "%.*f", decimals, v);
        s += tmp;
    }

    static constexpr size_t kFineSpectrumBands = 320;

    std::string buildSpectrumMessage(const SpectrumAnalyzer& a, double sr, bool includeStereo = false) const {
        std::string s;
        s.reserve(a.numBands() * (includeStereo ? 26 : 14) + 64);
        s += "{\"type\":\"spectrum\",\"sr\":";
        appendFloat(s, sr, 0);
        // a sávok tengelye: ln(1 + f / f0) szerint egyenközű, 0 Hz – 24 kHz (régi motor: f0 nélkül, log 10 Hz – 24 kHz)
        s += ",\"f0\":";
        appendFloat(s, SpectrumAnalyzer::kWarpHz, 0);
        s += ",\"levels\":[";
        const auto& lv = a.levels();
        for (size_t i = 0; i < lv.size(); ++i) {
            if (i) s += ',';
            appendFloat(s, lv[i], 3);
        }
        s += "],\"phase\":[";
        const auto& ph = a.phaseDegrees();
        for (size_t i = 0; i < ph.size(); ++i) {
            if (i) s += ',';
            appendFloat(s, ph[i], 1);
        }
        s += "],\"peak\":";
        appendFloat(s, a.peakDb(), 1);
        // Csatornánkénti szint (VU-mérő), dBFS, alsó határ -120 (SpectrumAnalyzer::kLevelFloorDb). Ugyanaz a jel,
        // mint a "peak"-é (a kijelzési lehallgatópont); az rms a legutóbbi spektrumüzenet óta beérkezett mintákból.
        s += ",\"rms_l\":";
        appendFloat(s, a.channelRmsDb(0), 2);
        s += ",\"rms_r\":";
        appendFloat(s, a.channelRmsDb(1), 2);
        s += ",\"peak_l\":";
        appendFloat(s, a.channelPeakDb(0), 2);
        s += ",\"peak_r\":";
        appendFloat(s, a.channelPeakDb(1), 2);
        if (cb_.gainReduction) {
            s += ",\"gr\":";
            appendFloat(s, cb_.gainReduction(), 2);
        }
        if (cb_.bassHarmonics) {
            s += ",\"bh\":";
            appendFloat(s, cb_.bassHarmonics(), 1);
        }
        if (const std::string h = harmonicsLive(); !h.empty()) s += ",\"hx\":" + h;
        if (cb_.compressorLive)
            if (const std::string c = comp::liveJson(cb_.compressorLive()); !c.empty()) s += ",\"cx\":" + c;
        if (includeStereo) {
            s += ",\"levels_l\":[";
            const auto& ll = a.levelsL();
            for (size_t i = 0; i < ll.size(); ++i) {
                if (i) s += ',';
                appendFloat(s, ll[i], 3);
            }
            s += "],\"levels_r\":[";
            const auto& lr = a.levelsR();
            for (size_t i = 0; i < lr.size(); ++i) {
                if (i) s += ',';
                appendFloat(s, lr[i], 3);
            }
            s += "]";
        }
        s += "}";
        return s;
    }

    /** spectrum.hx (harm::liveJson), legfeljebb 10-szer másodpercenként újraszámolva; üres, ha a végfok-modell nem fut. */
    std::string harmonicsLive() const {
        if (!cb_.harmonicsInput || !cb_.getParams) return {};
        const HarmonicsLive live = cb_.harmonicsInput();
        if (live.in < 0.0f) return {};
        const auto now = std::chrono::steady_clock::now();
        if (harmLive_.empty() || now - harmLiveAt_ >= std::chrono::milliseconds(100)) {
            harmLive_ = harm::liveJson(cb_.getParams(), live);
            harmLiveAt_ = now;
        }
        return harmLive_;
    }

    /** Egy EQ-görbe kérése: minden, ami a számoláshoz kell (a szál a hidat és a motort nem kérdezi). */
    struct EqRespRequest {
        uint64_t serial = 0;
        uint32_t rate = 48000;
        ParamData params{};      // az élő úton futó beállítás
        double seq = -1.0;
        int channel = -1;
    };

    /**
     * Az EQ eredő frekvenciamenete az LSP szűrőkkel (a felület görbéje ebből rajzol). Az élő úton ténylegesen futó
     * beállításból számol: ha a késési korlát lelépteti az EQ-t, a lelépett móddal (a mode mező is azt adja), hogy a
     * görbe és a késleltetés azt mutassa, ami szól.
     *
     * A számolás lineáris fázisú módban drága, ezért saját szálon fut, és a híd nem vár rá: húzás közben különben az
     * üzenetek feltorlódnának, és a híd addig új kapcsolatot sem fogadna. Kliensenként (és csatornánként) mindig csak a
     * legutolsó kérés számít: a még sorban álló helyére az új lép, így a legutolsó beállításra mindig jön válasz.
     */
    void requestEqResponse(const ParamData& saved, double seq = -1.0, int channel = -1) {
        if (!cur_) return;
        EqRespRequest rq;
        rq.serial = cur_->serial;
        rq.rate = qualityRate();
        rq.params = qualityLiveParams(saved, rq.rate);
        rq.seq = seq;
        rq.channel = channel;
        {
            std::lock_guard<std::mutex> lk(eqRespMu_);
            auto it = std::find_if(eqRespQueue_.begin(), eqRespQueue_.end(),
                                   [&](const EqRespRequest& q) { return q.serial == rq.serial && q.channel == rq.channel; });
            if (it != eqRespQueue_.end()) *it = rq;
            else eqRespQueue_.push_back(rq);
        }
        if (!eqRespThread_.joinable()) eqRespThread_ = std::thread([this] { runEqRespWorker(); });
        eqRespCv_.notify_one();
    }

    void runEqRespWorker() {
        // Csak ez a szál használja: az utolsó kész görbe (a set_eq és az utána küldött get_eq_response egyszer számol), és a
        // késleltetés, amely csak a módtól, a decramptól és a rátától függ
        EqRespRequest last;
        std::string head, tail;
        bool haveLast = false;
        std::map<std::array<int64_t, 3>, size_t> latencies;
        for (;;) {
            EqRespRequest rq;
            {
                std::unique_lock<std::mutex> lk(eqRespMu_);
                eqRespCv_.wait(lk, [&] { return !running_ || !eqRespQueue_.empty(); });
                if (!running_) return;
                rq = eqRespQueue_.front();
                eqRespQueue_.erase(eqRespQueue_.begin());
            }
            std::string msg;
            try {
                if (!haveLast || last.rate != rq.rate || last.channel != rq.channel ||
                    std::memcmp(&last.params, &rq.params, sizeof(ParamData)) != 0) {
                    haveLast = false;
                    buildEqResponse(rq, latencies, head, tail);
                    last = rq;
                    haveLast = true;
                    ++eqRespComputed_;
                }
                msg = head;
                if (rq.seq >= 0.0) { msg += ",\"seq\":"; appendFloat(msg, rq.seq, 0); }
                msg += tail;
            } catch (const std::exception& e) {
                logWorkerException("az EQ görbéje", e.what());
                continue;
            } catch (...) {
                logWorkerException("az EQ görbéje", nullptr);
                continue;
            }
            {
                std::lock_guard<std::mutex> lk(eqRespMu_);
                eqRespReady_.emplace_back(rq.serial, std::move(msg));
            }
            waker_.wake();
        }
    }

    /** Az eq_response a sorszám előtti (head) és utáni (tail) része; a számoló szálon fut, a hidat nem hívja. */
    static void buildEqResponse(const EqRespRequest& rq, std::map<std::array<int64_t, 3>, size_t>& latencies, std::string& head,
                                std::string& tail) {
        const ParamData& p = rq.params;
        constexpr size_t kPoints = 256;
        float f[kPoints], mag[kPoints], ph[kPoints];
        for (size_t i = 0; i < kPoints; ++i)
            f[i] = static_cast<float>(10.0 * std::pow(2200.0, static_cast<double>(i) / (kPoints - 1))); // 10 Hz .. 22 kHz
        const auto it = latencies.find({ p.eqMode, p.eqDecramp, rq.rate });
        size_t latency = it != latencies.end() ? it->second : 0;
        // A késleltetést a response() egy teljes próba-EQ-n méri ki (szűrőépítéssel): módonként egyszer elég
        ee::Equalizer::response(p, rq.rate, f, kPoints, mag, ph, it != latencies.end() ? nullptr : &latency, std::max(rq.channel, 0));
        latencies[{ p.eqMode, p.eqDecramp, rq.rate }] = latency;
        head = "{\"type\":\"eq_response\",\"sr\":";
        appendFloat(head, static_cast<double>(rq.rate), 0);
        head += ",\"mode\":" + std::to_string(p.eqMode);
        head += ",\"latency\":" + std::to_string(latency);
        head += ",\"split\":" + std::to_string(p.eqSplit);
        if (rq.channel >= 0) head += ",\"channel\":" + std::to_string(rq.channel);
        tail.clear();
        const auto list = [&](const char* key, const float* v, int decimals) {
            tail += ",\"" + std::string(key) + "\":[";
            for (size_t i = 0; i < kPoints; ++i) { if (i) tail += ','; appendFloat(tail, v[i], decimals); }
            tail += ']';
        };
        list("freq", f, 2);
        list("mag", mag, 3);
        list("phase", ph, 2);
        if (p.eqSplit && rq.channel < 0) {
            ee::Equalizer::response(p, rq.rate, f, kPoints, mag, ph, nullptr, 1);
            list("magR", mag, 3);
            list("phaseR", ph, 2);
        }
        tail += '}';
    }

    /** A kész EQ-görbék kiküldése a kérőknek (a híd szálán); a közben lecsatlakozott kérőé elvész. */
    void deliverEqResponses() {
        std::vector<std::pair<uint64_t, std::string>> ready;
        {
            std::lock_guard<std::mutex> lk(eqRespMu_);
            if (eqRespReady_.empty()) return;
            ready.swap(eqRespReady_);
        }
        for (const auto& r : ready)
            for (auto& c : clients_)
                if (c->serial == r.first && !c->dead) { queueText(*c, r.second); break; }
    }

    /** Leállítás: a híd szála már nem fut, a running_ hamis; a számoló szál a folyamatban lévő görbe után kilép. */
    void stopEqRespWorker() {
        { std::lock_guard<std::mutex> lk(eqRespMu_); }   // a várakozó szál vagy már látja a running_-ot, vagy megkapja a jelzést
        eqRespCv_.notify_all();
        if (eqRespThread_.joinable()) eqRespThread_.join();
        eqRespThread_ = std::thread();
        eqRespQueue_.clear();
        eqRespReady_.clear();
    }

    /** media: a "media" mező külön is. */
    std::string buildStatusMessage(std::string* media = nullptr) const {
        std::string s = "{\"type\":\"status\"";
#ifdef AQULIFY_VERSION
        s += ",\"version\":\"" AQULIFY_VERSION "\"";   // a felület ebből látja, ha a motor más verziójú
#endif
        if (cb_.versionStatus) s += cb_.versionStatus();   // a legújabb kiadás (a gép saját ellenőrzése)
        if (cb_.errorReportStatus) s += cb_.errorReportStatus();   // hibajelentés állapota (beállítva / előző futás)
        // A motor elérési útja: verzióeltérésnél a felület megnevezi a futó (régi) motort
        static const std::string exe = selfExePath();
        if (!exe.empty()) s += ",\"exe\":\"" + jsonEscape(exe) + "\"";
        if (cb_.statusFields) {
            std::string extra = cb_.statusFields();
            if (!extra.empty()) { s += ','; s += extra; }
        }
        if (cb_.getParams) {   // a modul késése, ha hat (384 kHz fölött a lánc átenged)
            const ParamData p = cb_.getParams();
            const uint32_t sr = qualityRate();
            if (harm::active(p) && sr <= audioopt::kMaxDspRate)
                s += ",\"harmonics\":" + modjson::Writer().real("latencyMs", 1000.0 * static_cast<double>(harm::latencyFor(p, sr)) / sr).done();
        }
        if (cb_.magicDiagJson) {
            const std::string m = cb_.magicDiagJson();
            if (!m.empty()) { s += ",\"magic\":"; s += m; }
        }
        if (cb_.mediaJson) {
            const std::string m = cb_.mediaJson();
            if (!m.empty()) { s += ",\"media\":"; s += m; }
            if (media) *media = m;
        }
        if (cb_.queueStatus) {
            const std::string q = cb_.queueStatus();
            if (!q.empty()) { s += ",\"queue\":"; s += q; }
        }
        if (cb_.playlistsStatus) {
            const std::string p = cb_.playlistsStatus();
            if (!p.empty()) { s += ",\"playlists\":"; s += p; }
        }
        if (cb_.playbackStatus) s += cb_.playbackStatus();
        if (cb_.libraryStatus) {
            const std::string l = cb_.libraryStatus();
            if (!l.empty()) { s += ",\"library\":"; s += l; }
        }
        if (cb_.radioStatus) {
            const std::string r = cb_.radioStatus();
            if (!r.empty()) { s += ",\"radio\":"; s += r; }
        }
        s += '}';
        return s;
    }

    /** Zóna mód miatt nem hat-e a fő lánc fázissimítása (S10 zár; a motor ugyanígy dönt: MultiOutputEngine). */
    bool phaseSmoothBlockedByZones() const {
        if (!cb_.getMultiOut) return false;
        const multiout::MultiConfig m = cb_.getMultiOut();
        return m.enabled && m.mode == multiout::Mode::Zones;
    }

    /**
     * S10-M2: state.phase_smooth = {"enabled": bool, "sections": [{"f0": Hz, "q": szám}, …], "blocked": "zones" | null}.
     * A sections a beállított szakaszok (psCount darab); a blocked "zones", ha független zóna módban a fő láncban sem fut.
     */
    std::string buildPhaseSmoothJson(const ParamData& p) const {
        std::string s = "{\"enabled\":";
        s += p.has(kFlagPhaseSmooth) ? "true" : "false";
        s += ",\"sections\":[";
        const int n = std::clamp(p.psCount, 0, kPhaseSmoothMaxSections);
        for (int k = 0; k < n; ++k) {
            if (k) s += ',';
            s += "{\"f0\":"; appendFloat(s, p.psF0Hz[k], 2);
            s += ",\"q\":"; appendFloat(s, p.psQ[k], 3);
            s += '}';
        }
        s += "],\"blocked\":";
        s += phaseSmoothBlockedByZones() ? "\"zones\"" : "null";
        s += '}';
        return s;
    }

public:
    /**
     * @param reason "full" = teljes állapot (csatlakozáskor), "ir" = csak az IR változott,
     *               "sync" = egy másik kliens módosított (a felület átveszi, nem küldi vissza)
     * @param presets a profil-dokumentum is (teljes állapotnál mindig)
     */
    std::string buildStateMessage(const char* reason = "full", bool presets = false, int zone = 0) const {
        const bool zoned = zone > 0 && cb_.getZoneParams;
        ParamData p = zoned ? cb_.getZoneParams(zone) : (cb_.getParams ? cb_.getParams() : ParamData{});
        std::string s = "{\"type\":\"state\",\"reason\":\"";
        s += reason;
        s += "\",\"protocol\":" + std::to_string(kBridgeProtocol);
        s += ",\"min_client_protocol\":" + std::to_string(kBridgeMinClientProtocol);
        s += ",\"admin\":" + std::string(curIsAdmin() ? "true" : "false");
        s += ",\"owner\":" + std::string(curIsOwner() ? "true" : "false");
        if (zoned) s += ",\"zone\":" + std::to_string(zone);   // a 2–4. kimenet lánca (a fő állapotot nem írja felül)
        // 2.x: zenetár (a telefon Zenetár füle), lejátszási sor, telefonos zeneátvitel
        std::string caps = "[";
        bool hasCap = false;
        if (cb_.libraryRequest) {
            caps += "\"library\"";
            hasCap = true;
            if (cb_.queueRequest) caps += ",\"queue\",\"playlists\",\"playlist_edit\"";
            if (cb_.videoList) caps += ",\"films\"";
            if (cb_.playbackRequest) caps += ",\"loop\",\"stop_after\",\"marks\"";
            if (cb_.phoneTrackRequest) caps += ",\"phone_track\"";
        }
        if (cb_.radioRequest) {
            if (hasCap) caps += ",";
            caps += "\"radio\"";
            hasCap = true;
        }
        if (cb_.videoHost) {
            if (hasCap) caps += ",";
            caps += "\"video\"";
            hasCap = true;
        }
        if (cb_.setMultiOut) {
            if (hasCap) caps += ",";
            caps += "\"multiout\"";
            hasCap = true;
        }
        if (cb_.audioOptionsJson) {
            if (hasCap) caps += ",";
            caps += "\"audio_opts\"";
            hasCap = true;
        }
        if (cb_.updateInstall) {
            if (hasCap) caps += ",";
            caps += "\"update\"";
            hasCap = true;
        }
        if (cb_.openUrl) {
            if (hasCap) caps += ",";
            caps += "\"open_url\"";
            hasCap = true;
        }
        if (measure_) {   // R1: elemzés a mért IR-ből (analysis_request)
            if (hasCap) caps += ",";
            caps += "\"room_analysis\"";
            // R3a: fázis, csoportkésleltetés, minimál- és többletfázis, FDW (analysis_request), valamint a
            // measurement_ir_save / measurement_ir_get "variant": "min_phase" mezője
            caps += ",\"room_phase\"";
            caps += ",\"room_phase_common\"";   // B1: többpontos közös többletfázis (analysis_request excess_common)
            caps += ",\"bass_joint\"";          // Basszus-összhang L2 (analysis_request bass_joint)
            caps += ",\"room_resonances\"";     // analysis_request resonances; measurement_result noise_dbs
            caps += ",\"room_spectrogram\"";    // analysis_request spectrogram
            // U3: ellenőrző mérés (start_measurement "verify": true, verify_* / refine_* mezők). A régebbi motor a
            // "verify" mezőt nem ismeri, és nyers mérésként a nyers pontokat cserélné le; a felület ezért csak ennél kér ilyet.
            caps += ",\"room_verify\"";
            // Basszus-összhang L4: start_measurement "channel": "sum" (csak "verify": true mellett). A régebbi motor
            // a "sum"-ot "both"-ként mérné, ezért a felület csak ennél küldi.
            caps += ",\"measure_sum\"";
            // Részletes korrekció: analysis_request "detailed_correction", measurement_ir_save "variant": "detailed" / "simple"
            caps += ",\"room_detailed\"";
            // 2.1 mélynyomó-illesztés L2 (A út): start_measurement "sub_role", analysis_request "sub_align" / "sub_align_polarity"
            caps += ",\"sub_align\"";
            if (micCal_) caps += ",\"mic_cal_store\"";   // K2: kalibrációtár a motorban (mic_cal_*)
            if (remoteMic_) caps += ",\"remote_mic\"";   // K2: telefonos mérőmikrofon (remote_mic_*, AEMR)
            if (measure_->persists()) caps += ",\"measurement_persist\",\"measurement_archive\"";   // N8 + M1: megőrzés és mérések tára
            hasCap = true;
        }
        // S2: a mélyvágás (set_mono "subsonic") 10–60 Hz között 1 Hz-es lépésben állítható. A régebbi motor csak a
        // 10/15/…/35 értéket fogadja, a többit kikapcsolásnak veszi, ezért a felület csak ennél kínál köztes értéket.
        if (hasCap) caps += ",";
        caps += "\"subsonic_1hz\"";
        hasCap = true;
        if (cb_.getParams && cb_.setParams) {   // S10-M2: közös fázissimítás (set_phase_smooth, state.phase_smooth)
            if (hasCap) caps += ",";
            caps += "\"phase_smooth\"";
            hasCap = true;
        }
        if (cb_.getParams && cb_.setParams) {   // Felharmonikusok (harmonics_json.hpp)
            caps += ",\"harmonics\"";   // az előző elem miatt a lista itt már nem üres
            caps += ",\"compressor\"";   // Kompresszor (compressor_json.hpp)
        }
        if (canLoadProfile()) {   // A9: teljes hanglánc a profilban ("chain" mező, load_profile -> profile_loaded)
            if (hasCap) caps += ",";
            caps += "\"profile_chain\"";
            hasCap = true;
        }
        if (hasIrCurve()) {   // K39: a betöltött szűrő görbéje kérhető (ir_curve_get -> ir_curve)
            if (hasCap) caps += ",";
            caps += "\"ir_curve\"";
            hasCap = true;
        }
        if (hasCap) caps += ",";
        caps += "\"pi_display\",\"spectrum_stereo\",\"spectrum_bands\"";
        if (cb_.changeSource) caps += ",\"spectrum_diff\"";
        hasCap = true;
        caps += "]";
        if (hasCap) {
            s += ",\"caps\":" + caps;
        }
        // Kis kijelző (Pi) állapota: zónák szerkesztése közben is mindig jelen van
        s += ",\"display\":{\"pi\":";
        if (hasPiDisplay()) {
            s += "true,\"pi_machine\":\"" + piMachine_ + "\"";
        } else {
            s += "false";
        }
        s += '}';
        s += ",\"initialized\":";
        s += p.has(kFlagInitialized) ? "true" : "false";
        s += ",\"preamp\":";
        appendFloat(s, p.preampDb, 2);
        s += ",\"modules\":{";
        s += "\"eq\":"; s += p.has(kFlagEq) ? "1" : "0";
        s += ",\"crossfeed\":"; s += p.has(kFlagCrossfeed) ? "1" : "0";
        s += ",\"convolver\":"; s += p.has(kFlagConvolver) ? "1" : "0";
        s += ",\"limiter\":"; s += p.has(kFlagLimiter) ? "1" : "0";
        s += ",\"bass\":"; s += p.has(kFlagBass) ? "1" : "0";
        s += ",\"magic\":"; s += p.has(kFlagMagic) ? "1" : "0";
        s += ",\"mono\":"; s += p.has(kFlagMono) ? "1" : "0";
        s += ",\"autogain\":"; s += p.has(kFlagAutogain) ? "1" : "0";
        s += ",\"outstage\":"; s += p.has(kFlagOutStage) ? "1" : "0";
        s += ",\"loudness\":"; s += p.has(kFlagLoudness) ? "1" : "0";
        s += ",\"stereo\":"; s += p.has(kFlagStereoTools) ? "1" : "0";
        s += ",\"harmonics\":"; s += p.has(kFlagHarmonics) ? "1" : "0";
        s += ",\"compressor\":"; s += p.has(kFlagCompressor) ? "1" : "0";
        s += "},\"crossfeedPreset\":" + std::to_string(p.crossfeedPreset);
        s += ",\"eqMode\":" + std::to_string(p.eqMode);
        s += ",\"eqLowBands\":"; s += p.has(kFlagEqLinearBass) ? "1" : "0";   // mély sávok: 0 pontos, 1 végig lineáris
        s += ",\"decramp\":" + std::to_string(p.eqDecramp);
        // Hangminőség: a fokozat („Egyéni” is), a visszaállítás, és az élő út lefelé léptetett modulmódjai (a mentett
        // eqMode, loudness.mode stb. a fenti mezőkben változatlan). A teljes késleltetés a path.dspMs (statusFields).
        s += ",\"quality\":" + buildQualityJson(p, zoned ? zone : 0);
        s += ",\"crossfeed\":{\"fcut\":"; appendFloat(s, p.crossfeedFcut, 1);
        s += ",\"feed\":"; appendFloat(s, p.crossfeedFeedDb, 2); s += '}';
        s += ",\"limiter\":{\"mode\":" + std::to_string(p.limMode);
        s += ",\"oversampling\":" + std::to_string(p.limOversampling);
        s += ",\"dither\":" + std::to_string(p.limDither);
        s += ",\"threshold\":"; appendFloat(s, p.limThresholdDb, 2);
        s += ",\"lookahead\":"; appendFloat(s, p.limLookaheadMs, 3);
        s += ",\"attack\":"; appendFloat(s, p.limAttackMs, 3);
        s += ",\"release\":"; appendFloat(s, p.limReleaseMs, 3);
        s += ",\"boost\":" + std::to_string(p.limGainBoost);
        s += ",\"stereoLink\":"; appendFloat(s, p.limStereoLink, 1);
        s += ",\"alr\":" + std::to_string(p.limAlr);
        s += ",\"alrAttack\":"; appendFloat(s, p.limAlrAttackMs, 2);
        s += ",\"alrRelease\":"; appendFloat(s, p.limAlrReleaseMs, 1);
        s += ",\"alrKnee\":"; appendFloat(s, p.limAlrKneeDb, 2);
        s += ",\"alrKneeSmooth\":"; appendFloat(s, p.limAlrKneeSmoothDb, 2);
        s += ",\"inputGain\":"; appendFloat(s, p.limInputGainDb, 2);
        s += ",\"outputGain\":"; appendFloat(s, p.limOutputGainDb, 2); s += '}';
        s += ",\"bass\":{\"amount\":"; appendFloat(s, p.bassAmountDb, 2);
        s += ",\"harmonics\":"; appendFloat(s, p.bassHarmonics, 2);
        s += ",\"scope\":"; appendFloat(s, p.bassScopeHz, 1);
        s += ",\"floor\":"; appendFloat(s, p.bassFloorHz, 1);
        s += ",\"blend\":"; appendFloat(s, p.bassBlend, 2);
        s += ",\"floorActive\":" + std::to_string(p.bassFloorActive);
        s += ",\"listen\":" + std::to_string(p.bassListen);
        s += ",\"inputGain\":"; appendFloat(s, p.bassInputGainDb, 2);
        s += ",\"outputGain\":"; appendFloat(s, p.bassOutputGainDb, 2); s += '}';
        s += ",\"convolver\":{\"irWidth\":" + std::to_string(p.convIrWidth);
        s += ",\"autogain\":" + std::to_string(p.convAutogain);
        s += ",\"dry\":"; appendFloat(s, p.convDryDb, 2);
        s += ",\"wet\":"; appendFloat(s, p.convWetDb, 2);
        s += ",\"inputGain\":"; appendFloat(s, p.convInputGainDb, 2);
        s += ",\"outputGain\":"; appendFloat(s, p.convOutputGainDb, 2); s += '}';
        s += ",\"magic\":{\"amount\":"; appendFloat(s, p.magicAmount, 1);
        s += ",\"compare\":" + std::to_string(p.magicCompare);
        s += ",\"character\":" + std::to_string(p.magicCharacter);
        s += ",\"content\":" + std::to_string(p.magicContent) + '}';
        s += ",\"ab\":{\"eq\":" + std::to_string(p.eqCompare) + ",\"conv\":" + std::to_string(p.convCompare) +
             ",\"bass\":" + std::to_string(p.bassCompare) + ",\"mono\":" + std::to_string(p.monoCompare) +
             ",\"loudness\":" + std::to_string(p.loudCompare) + ",\"stereo\":" + std::to_string(p.stCompare) + '}';
        s += ",\"loudness\":{\"volume\":"; appendFloat(s, p.loudVolumeDb, 2);
        s += ",\"inputGain\":"; appendFloat(s, p.loudInputDb, 2);
        s += ",\"outputGain\":"; appendFloat(s, p.loudOutputDb, 2);
        s += ",\"std\":" + std::to_string(p.loudStd);
        s += ",\"mode\":" + std::to_string(p.loudMode);
        s += ",\"hclip\":" + std::to_string(p.loudHclip);
        s += ",\"hclipRange\":"; appendFloat(s, p.loudHclipRangeDb, 1);
        s += ",\"approx\":" + std::to_string(p.loudApprox) + '}';
        s += ",\"stereo\":{\"inputGain\":"; appendFloat(s, p.stInputGainDb, 2);
        s += ",\"outputGain\":"; appendFloat(s, p.stOutputGainDb, 2);
        s += ",\"balanceIn\":"; appendFloat(s, p.stBalanceIn, 2);
        s += ",\"balanceOut\":"; appendFloat(s, p.stBalanceOut, 2);
        s += ",\"softclip\":" + std::to_string(p.stSoftclip);
        s += ",\"mutel\":" + std::to_string(p.stMutel);
        s += ",\"muter\":" + std::to_string(p.stMuter);
        s += ",\"phasel\":" + std::to_string(p.stPhasel);
        s += ",\"phaser\":" + std::to_string(p.stPhaser);
        s += ",\"mode\":" + std::to_string(p.stMode);
        s += ",\"slev\":"; appendFloat(s, p.stSlevDb, 2);
        s += ",\"sbal\":"; appendFloat(s, p.stSbal, 2);
        s += ",\"mlev\":"; appendFloat(s, p.stMlevDb, 2);
        s += ",\"mpan\":"; appendFloat(s, p.stMpan, 2);
        s += ",\"stereoBase\":"; appendFloat(s, p.stStereoBase, 2);
        s += ",\"delay\":"; appendFloat(s, p.stDelayMs, 2);
        s += ",\"scLevel\":"; appendFloat(s, p.stScLevel, 1);
        s += ",\"stereoPhase\":"; appendFloat(s, p.stStereoPhase, 1);
        s += ",\"dry\":"; appendFloat(s, p.stDryDb, 2);
        s += ",\"wet\":"; appendFloat(s, p.stWetDb, 2); s += '}';
        s += ",\"monoBass\":{\"subsonicHz\":" + std::to_string(p.subsonicHz);
        s += ",\"amount\":"; appendFloat(s, p.monoAmount, 1);
        s += ",\"freqHz\":"; appendFloat(s, p.monoFreqHz, 0);
        s += ",\"mode\":" + std::to_string(p.monoMode);
        s += ",\"subMode\":" + std::to_string(p.subsonicMode);
        if (cb_.monoRuntime) {
            const MonoRuntime r = cb_.monoRuntime(zoned ? zone : 0, p);
            if (r.known) {
                s += ",\"modeActive\":" + std::to_string(r.modeActive);
                s += ",\"subModeActive\":" + std::to_string(r.subModeActive);
                s += ",\"latencyMs\":"; appendFloat(s, r.latencyMs, 2);
                s += ",\"subLatencyMs\":"; appendFloat(s, r.subLatencyMs, 2);
            }
        }
        s += '}';
        if (!zoned) s += ",\"phase_smooth\":" + buildPhaseSmoothJson(p);   // csak a fő lánc kaphatja (S10 zár)
        s += ",\"harmonics\":" + harm::stateJson(p);
        s += ",\"compressor\":" + comp::stateJson(p);
        s += ",\"autogain\":{\"target\":"; appendFloat(s, p.agcTargetLufs, 1);
        s += ",\"maxGain\":"; appendFloat(s, p.agcMaxGainDb, 1); s += '}';
        s += ",\"outstage\":{\"delayL\":"; appendFloat(s, p.chDelayMs[0], 2);
        s += ",\"delayR\":"; appendFloat(s, p.chDelayMs[1], 2);
        s += ",\"gainL\":"; appendFloat(s, p.chGainDb[0], 2);
        s += ",\"gainR\":"; appendFloat(s, p.chGainDb[1], 2);
        s += ",\"invertL\":" + std::to_string(p.chInvert[0]) + ",\"invertR\":" + std::to_string(p.chInvert[1]);
        s += ",\"dither\":" + std::to_string(p.ditherMode) + ",\"bits\":" + std::to_string(p.ditherBits) + '}';
        // Van-e IR-tár (régebbi motornál nincs: a felület ilyenkor nem készít IR-profilt)
        if (cb_.loadLibraryIr && cb_.saveLibraryIr) s += ",\"irLibrary\":true";
        if (zoned ? static_cast<bool>(cb_.getZoneIr) : static_cast<bool>(cb_.getIr)) {
            IrData ir = zoned ? cb_.getZoneIr(zone) : cb_.getIr();
            s += ",\"ir\":";
            if (ir.empty()) {
                s += "null";
            } else {
                s += "{\"name\":\"" + jsonEscape(ir.name) + "\",\"id\":\"" + jsonEscape(zoned ? activeIrIds_[zone] : activeIrId_) + "\",\"sr\":" + std::to_string(ir.sampleRate) +
                     ",\"channels\":" + std::to_string(ir.channels()) + ",\"frames\":" + std::to_string(ir.frames());
                if (!zoned && cb_.irFailed && cb_.irFailed()) s += ",\"failed\":true";   // csak hibánál van jelen
                s += ",\"preview\":[";
                const auto pv = ir.preview(400);
                for (size_t i = 0; i < pv.size(); ++i) { if (i) s += ','; appendFloat(s, pv[i], 3); }
                s += "]}";
            }
        }
        s += ",\"eqSplit\":" + std::to_string(p.eqSplit);
        s += ",\"bands\":[";
        const uint32_t n = std::min(p.numBands, kMaxEqBands);
        for (uint32_t i = 0; i < n; ++i) {
            if (i) s += ',';
            const EqBandPod& b = p.bands[i];
            s += "{\"type\":" + std::to_string(b.type) + ",\"mode\":" + std::to_string(b.mode) +
                 ",\"slope\":" + std::to_string(b.slope);
            s += ",\"freq\":"; appendFloat(s, b.freq, 2);
            s += ",\"gain\":"; appendFloat(s, b.gainDb, 2);
            s += ",\"q\":"; appendFloat(s, b.q, 3);
            s += ",\"width\":"; appendFloat(s, b.width, 3);
            s += '}';
        }
        s += ']';
        if (p.eqSplit) {
            s += ",\"bandsR\":[";
            const uint32_t nR = std::min(p.numBandsR, kMaxEqBands);
            for (uint32_t i = 0; i < nR; ++i) {
                if (i) s += ',';
                const EqBandPod& b = p.bandsR[i];
                s += "{\"type\":" + std::to_string(b.type) + ",\"mode\":" + std::to_string(b.mode) +
                     ",\"slope\":" + std::to_string(b.slope);
                s += ",\"freq\":"; appendFloat(s, b.freq, 2);
                s += ",\"gain\":"; appendFloat(s, b.gainDb, 2);
                s += ",\"q\":"; appendFloat(s, b.q, 3);
                s += ",\"width\":"; appendFloat(s, b.width, 3);
                s += '}';
            }
            s += ']';
        }
        s += '}';
        if (cb_.statusFields) {
            std::string extra = cb_.statusFields();
            if (!extra.empty()) {
                s.pop_back(); // remove '}'
                s += ',';
                s += extra;
                s += '}';
            }
        }
        if (cb_.getLanguage) {
            const std::string lang = cb_.getLanguage();
            if (!lang.empty()) {
                s.pop_back();
                s += ",\"language\":\"" + jsonEscape(lang) + "\"}";
            }
        }
        if ((presets || std::strcmp(reason, "full") == 0) && cb_.getPresets) {
            // Mentett EQ profilok (érvényes JSON objektum, változatlanul beágyazva)
            const std::string doc = cb_.getPresets();
            json::Value check;
            if (!doc.empty() && doc.size() <= kBridgeMaxPresetBytes && json::parse(doc, check) &&
                check.type == json::Value::Type::Object) {
                s.pop_back();
                s += ",\"presets\":";
                s += doc;
                s += '}';
            }
        }
        return s;
    }

private:
    void updateClientCountsLocked() {
        clientCount_ = clients_.size();
        size_t rem = 0;
        for (const auto& c : clients_) if (c->remote) ++rem;
        remoteClientCount_ = rem;
    }

    int port_;
    BridgeCallbacks cb_;
    /** Hangminőség: a fokozatváltás előtti állapot kimenetenként (egy lépés), és a FIR-késleltetés rátánkénti tára. */
    struct QualityUndo {
        bool valid = false;
        ParamData fields{};
        bool hasOpts = false;
        audioopt::AudioOptions opts;   // ebből csak a felmintavételezési szűrő mezői állnak vissza (copyUpsampleFilter)
    };
    mutable std::mutex qualityMu_;
    std::array<QualityUndo, multiout::kMaxOutputs> qualityUndo_{};
    mutable uint32_t firCacheSr_ = 0;
    mutable std::string harmLive_;   // spectrum.hx (csak a híd szála)
    mutable std::chrono::steady_clock::time_point harmLiveAt_{};
    mutable liveq::FirLatency firCache_{};
    std::atomic<bool> running_{false};
    std::atomic<size_t> clientCount_{0};
    std::atomic<size_t> remoteClientCount_{0};
    std::thread thread_;
    net::socket_t listener_ = net::kInvalidSocket;
    std::vector<std::unique_ptr<Client>> clients_;
    std::vector<Pending> pending_;
    Client* cur_ = nullptr;             // akinek az üzenetét éppen feldolgozzuk
    bool syncPending_ = false, syncPresets_ = false;
    const Client* syncSource_ = nullptr;
    autoprofile::ProfileDelay profileDelay_;   // a profillal jött csatornakésleltetés előtti állapot (csak a motor futásáig)
    bool qualitySyncPending_ = false;
    Client* qualitySyncClient_ = nullptr;
    int qualitySyncZone_ = 0;
    clock::time_point lastQualityChange_{};
    double lastLiveDelayMs_ = -1.0;     // az utoljára látott liveChainDelayMs (-1: nem ismert; csak a híd szála)
    std::string lastLiveCapSig_;        // az élő korlát utoljára látott döntése (M1b; csak a híd szála)
    bool lastIrFailed_ = false;                    // a kliensekkel közölt state.ir.failed
    bool statusNow_ = false;                       // az állapotüzenet a következő körben megy ki (csak a híd szála)
    uint64_t loadAdvisorRequester_ = 0; // a legutóbbi load_advisor_apply küldőjének sorszáma (0: nincs; csak a híd szála)
    std::string activeIrId_;            // a betöltött IR tárbeli azonosítója (üres: nincs a tárban)
    std::array<std::string, multiout::kMaxOutputs> activeIrIds_{};   // a 2–4. kimenet IR-profiljai
    std::string piMachine_ = "vu";      // a Pi kis kijelzőjén futó gép (csak memóriában, nem mentődik lemezre)
    clock::time_point lastChange_{};
    // hálózati elérés
    bool remoteEnabled_ = false;
    RemoteAtStart remoteAtStart_ = RemoteAtStart::AsSaved;
    bool remoteStartedAsNew_ = false;
    int remotePort_ = kRemotePortFirst;
    int remoteListenPort_ = 0;
    net::socket_t remoteListener_ = net::kInvalidSocket;
    void handleDiscover(const json::Value& msg) {
        if (!cur_) return;
        net::socket_t s = cur_->sock;
        int timeoutMs = static_cast<int>(num(msg, "timeoutMs", 2800.0));
        timeoutMs = std::clamp(timeoutMs, 200, 5000);

        std::lock_guard<std::mutex> lk(discoveryMtx_);
        discoveryWaiters_.push_back(s);
        if (!discoveryRunning_.exchange(true)) {
            if (discoveryWorker_.joinable()) discoveryWorker_.join();
            discoveryWorker_ = std::thread([this, timeoutMs]() {
                // Kivételnél üres találati lista (a meglévő "discovered" alak), és a keresés jelzője visszaáll
                std::string j;
                try {
                auto res = MdnsBrowser::browse(std::chrono::milliseconds(timeoutMs), machineId(), port_);
                j = "{\"type\":\"discovered\",\"engines\":[";
                for (size_t i = 0; i < res.engines.size(); ++i) {
                    if (i) j += ",";
                    const auto& e = res.engines[i];
                    j += "{\"name\":\"" + media::jsonEscape(e.name) +
                         "\",\"host\":\"" + media::jsonEscape(e.host) +
                         "\",\"port\":" + std::to_string(e.port) +
                         ",\"platform\":\"" + (e.txt.count("platform") ? media::jsonEscape(e.txt.at("platform")) : "") +
                         "\",\"addrs\":[";
                    for (size_t a = 0; a < e.addrs.size(); ++a) {
                        if (a) j += ",";
                        j += "\"" + media::jsonEscape(e.addrs[a]) + "\"";
                    }
                    j += "],\"txt\":{";
                    size_t kIdx = 0;
                    for (const auto& kv : e.txt) {
                        if (kIdx++) j += ",";
                        j += "\"" + media::jsonEscape(kv.first) + "\":\"" + media::jsonEscape(kv.second) + "\"";
                    }
                    j += "}}";
                }
                j += "],\"shares\":[";
                for (size_t i = 0; i < res.shares.size(); ++i) {
                    if (i) j += ",";
                    const auto& sh = res.shares[i];
                    j += "{\"kind\":\"" + media::jsonEscape(sh.kind) +
                         "\",\"name\":\"" + media::jsonEscape(sh.name) +
                         "\",\"host\":\"" + media::jsonEscape(sh.host) +
                         "\",\"port\":" + std::to_string(sh.port) +
                         ",\"addrs\":[";
                    for (size_t a = 0; a < sh.addrs.size(); ++a) {
                        if (a) j += ",";
                        j += "\"" + media::jsonEscape(sh.addrs[a]) + "\"";
                    }
                    j += "],\"txt\":{";
                    size_t kIdx = 0;
                    for (const auto& kv : sh.txt) {
                        if (kIdx++) j += ",";
                        j += "\"" + media::jsonEscape(kv.first) + "\":\"" + media::jsonEscape(kv.second) + "\"";
                    }
                    j += "}}";
                }
                j += "]}";
                } catch (const std::exception& e) {
                    logWorkerException("hálózati felderítés", e.what());
                    j = "{\"type\":\"discovered\",\"engines\":[],\"shares\":[]}";
                } catch (...) {
                    logWorkerException("hálózati felderítés", nullptr);
                    j = "{\"type\":\"discovered\",\"engines\":[],\"shares\":[]}";
                }

                {
                    std::lock_guard<std::mutex> lk2(discoveryMtx_);
                    discoveryResult_ = std::move(j);
                    discoveryDone_ = true;
                }
            });
        }
    }

    /**
     * A "discover_streamers" kérés: a "discover"-től független háttérszál; a futó keresés alatt érkező újabb kérés
     * ugyanazt az eredményt kapja.
     */
    void handleDiscoverStreamers(const json::Value& msg) {
        if (!cur_) return;
        const net::socket_t s = cur_->sock;
        const double t = num(msg, "timeoutMs", 3500.0);
        streamer::Options o;
        o.timeoutMs = static_cast<int>(std::isfinite(t) ? std::clamp(t, 1000.0, 6000.0) : 3500.0);
        o.cancel = &streamerCancel_;
        try {
            if (cb_.selfUpnpUdn) o.selfUdns.insert(cb_.selfUpnpUdn());
            std::lock_guard<std::mutex> lk(streamerMtx_);
            if (std::find(streamerWaiters_.begin(), streamerWaiters_.end(), s) == streamerWaiters_.end())
                streamerWaiters_.push_back(s);
            if (streamerRunning_) return;
            if (streamerWorker_.joinable()) streamerWorker_.join();
            streamerWorker_ = std::thread([this, o]() {
                std::string j;
                try {
                    const auto devs = streamer::discoverStreamers(o);
                    if (cb_.streamersFound && !streamerCancel_.load()) cb_.streamersFound(devs);
                    j = bridge_detail::streamersJson(devs, "", cb_.streamerSinkJson);
                } catch (...) {
                    j = bridge_detail::streamersJson({}, "failed");
                }
                std::lock_guard<std::mutex> lk2(streamerMtx_);
                streamerResult_ = std::move(j);
                streamerDone_ = true;
            });
            streamerRunning_ = true;
        } catch (...) {
            {
                std::lock_guard<std::mutex> lk(streamerMtx_);
                streamerWaiters_.erase(std::remove(streamerWaiters_.begin(), streamerWaiters_.end(), s), streamerWaiters_.end());
            }
            sendText(bridge_detail::streamersJson({}, "failed"));
        }
    }

    void progressStreamerDiscovery() {
        if (!streamerDone_.load()) return;
        std::string res;
        std::vector<net::socket_t> waiters;
        {
            std::lock_guard<std::mutex> lk(streamerMtx_);
            res = std::move(streamerResult_);
            waiters.swap(streamerWaiters_);
            streamerDone_ = false;
            streamerRunning_ = false;
        }
        for (net::socket_t s : waiters)
            for (auto& c : clients_)
                // !remote: a közben bontott helyi kliens socket-számát egy távoli kapcsolat is megkaphatta
                if (c->sock == s && !c->dead && !c->remote) queueText(*c, res);
    }

    /** Leállításkor: a keresés megszakítása és megvárása (a híd szála ekkor már nem fut). */
    void stopStreamerDiscovery() {
        streamerCancel_ = true;
        if (streamerWorker_.joinable()) streamerWorker_.join();
        std::lock_guard<std::mutex> lk(streamerMtx_);
        streamerWaiters_.clear();
        streamerResult_.clear();
        streamerDone_ = false;
        streamerRunning_ = false;
    }

    void handleTargetPair(const json::Value& msg) {
        std::string host = msg.get("host") ? msg.get("host")->stringOr("") : "";
        int port = static_cast<int>(num(msg, "port", 47820.0));
        std::string code = msg.get("code") ? msg.get("code")->stringOr("") : "";
        std::string name = msg.get("name") ? msg.get("name")->stringOr("") : "";
        if (host.empty() || code.empty() || port <= 0 || port > 65535) {
            sendText("{\"type\":\"target_pair_result\",\"ok\":false,\"error\":\"invalid_params\"}");
            return;
        }

        net::socket_t clientSock = cur_ ? cur_->sock : net::kInvalidSocket;
        std::string myMachine = machineId();
        std::string myComputer = MdnsAnnouncer::computerName();

        startAsync([this, clientSock, host, port, code, name, myMachine, myComputer]() {
            RemoteTarget outTarget;
            std::string outError;
            bool ok = false;
            try {
                ok = relayManager_.pairTarget(host, port, code, name, myMachine, outTarget, outError, myComputer);
            } catch (const std::exception& e) {   // a kérő a meglévő „nem sikerült” választ kapja
                logWorkerException("párosítás", e.what());
                outError = "failed";
            } catch (...) {
                logWorkerException("párosítás", nullptr);
                outError = "failed";
            }
            std::string res;
            if (ok) {
                res = "{\"type\":\"target_pair_result\",\"ok\":true,\"target\":{\"id\":\"" +
                      media::jsonEscape(outTarget.id) + "\",\"name\":\"" + media::jsonEscape(outTarget.name) +
                      "\",\"host\":\"" + media::jsonEscape(outTarget.host) + "\",\"port\":" +
                      std::to_string(outTarget.port) + ",\"machine\":\"" + media::jsonEscape(outTarget.machine) + "\"}}";
            } else {
                res = "{\"type\":\"target_pair_result\",\"ok\":false,\"error\":\"" + media::jsonEscape(outError) + "\"}";
            }
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            asyncPairResults_.push_back({clientSock, res});
        });
    }

    void progressAsyncDiscovery() {
        if (!discoveryDone_.load()) return;
        std::string res;
        std::vector<net::socket_t> waiters;
        {
            std::lock_guard<std::mutex> lk(discoveryMtx_);
            res = std::move(discoveryResult_);
            waiters = std::move(discoveryWaiters_);
            discoveryWaiters_.clear();
            discoveryDone_ = false;
            discoveryRunning_ = false;
        }
        for (net::socket_t s : waiters) {
            for (auto& c : clients_) {
                if (c->sock == s && !c->dead) {
                    queueText(*c, res);
                }
            }
        }
    }

    void progressAsyncPairing() {
        std::vector<AsyncPairResult> ready;
        std::vector<MinPhaseIrDone> irs;
        std::optional<aqulify::room::MeasureConfig> openedCfg;
        {
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            if (asyncPairResults_.empty() && minPhaseIrDone_.empty() && !pendingMeasureCfg_) return;
            ready.swap(asyncPairResults_);
            irs.swap(minPhaseIrDone_);
            if (pendingMeasureCfg_) {
                openedCfg = std::move(pendingMeasureCfg_);
                pendingMeasureCfg_.reset();
            }
        }
        if (openedCfg) lastMeasureConfig_ = std::move(*openedCfg);
        for (const auto& r : ready) {
            for (auto& c : clients_) {
                if (c->sock == r.sock && !c->dead) {
                    if (r.detailed) c->detailedIrs = r.detailed;
                    queueText(*c, r.json);
                }
            }
        }
        if (!irs.empty()) deliverMinPhaseIrs(irs);
    }

    void progressAsyncRelayConnect() {
        std::vector<AsyncRelayBridge> ready;
        {
            std::lock_guard<std::mutex> lk(asyncRelayMtx_);
            if (pendingRelayBridges_.empty()) return;
            ready.swap(pendingRelayBridges_);
        }
        for (auto& b : ready) {
            relayManager_.addRelayBridge(b.localSock, b.remoteSock, b.targetId, b.leftover);
        }
    }

    RemoteRelayManager relayManager_;
    std::mutex discoveryMtx_;
    std::atomic<bool> discoveryRunning_{false};
    std::atomic<bool> discoveryDone_{false};
    std::vector<net::socket_t> discoveryWaiters_;
    std::string discoveryResult_;
    std::thread discoveryWorker_;
    std::mutex streamerMtx_;
    bool streamerRunning_ = false;             // csak a híd szála (és a leállítás) írja
    std::atomic<bool> streamerDone_{false};
    std::atomic<bool> streamerCancel_{false};
    std::vector<net::socket_t> streamerWaiters_;
    std::string streamerResult_;
    std::thread streamerWorker_;

    struct AsyncPairResult {
        net::socket_t sock;
        std::string json;
        std::shared_ptr<const aqulify::room::DetailedIrs> detailed{};   // a Részletes korrekció válaszához tartozó szűrők
    };
    std::mutex asyncPairMtx_;
    std::vector<AsyncPairResult> asyncPairResults_;   // egy kliensnek szóló, háttérben kész JSON (párosítás, R1-elemzés)
    std::optional<aqulify::room::MeasureConfig> pendingMeasureCfg_;   // M1: megnyitott tárbeli mérés beállítása (híd szálán átvéve)

    struct AsyncRelayBridge {
        net::socket_t localSock;
        net::socket_t remoteSock;
        std::string targetId;
        std::string leftover;
    };
    std::mutex asyncRelayMtx_;
    std::vector<AsyncRelayBridge> pendingRelayBridges_;

    /**
     * Háttérmunkák (párosítás és relay-kapcsolódás egy másik géppel): a híd szála indítja és takarítja őket, a
     * leállítás megvárja mindet, így egyik sem érheti el a hidat a megszűnése után.
     */
    struct AsyncWorker {
        std::thread th;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<AsyncWorker> asyncWorkers_;

    /** Háttérszál kivételének naplózása (nem valós idejű szál); maga a naplózás sem dobhat tovább. */
    static void logWorkerException(const char* where, const char* what) noexcept {
        try {
            std::cerr << "[WS Bridge] " << where << ": kivétel: " << (what ? what : "ismeretlen") << "\n";
        } catch (...) {
        }
    }

    template <class F>
    void startAsync(F&& fn) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        asyncWorkers_.push_back({ std::thread([this, f = std::forward<F>(fn), done]() mutable {
                                      // Kifutó kivétel a szálon std::terminate lenne; a `done` mindig beáll, így a
                                      // híd szála lezárja a szálat (reapAsync)
                                      try {
                                          f();
                                      } catch (const std::exception& e) {
                                          logWorkerException("háttérmunka", e.what());
                                      } catch (...) {
                                          logWorkerException("háttérmunka", nullptr);
                                      }
                                      done->store(true);
                                      waker_.wake();   // a leállítás megvárja a szálat (joinAsync), az ébresztő addig él
                                  }),
                                  done });
    }

    /** A már végzett háttérmunkák szálainak lezárása (a híd szálán). */
    void reapAsync() {
        for (size_t i = 0; i < asyncWorkers_.size();) {
            if (asyncWorkers_[i].done->load()) {
                if (asyncWorkers_[i].th.joinable()) asyncWorkers_[i].th.join();
                asyncWorkers_.erase(asyncWorkers_.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    /** Leállításkor: minden háttérmunka megvárása, a már kész, de át nem adott relay-kapcsolatok bontása. */
    void joinAsync() {
        for (auto& w : asyncWorkers_)
            if (w.th.joinable()) w.th.join();
        asyncWorkers_.clear();
        {
            std::lock_guard<std::mutex> lk(asyncRelayMtx_);
            for (auto& b : pendingRelayBridges_) {
                net::closeSocket(b.localSock);
                net::closeSocket(b.remoteSock);
            }
            pendingRelayBridges_.clear();
        }
        std::lock_guard<std::mutex> lk(asyncPairMtx_);
        asyncPairResults_.clear();
        minPhaseIrDone_.clear();
    }
    MdnsAnnouncer mdnsAnnouncer_;
    static constexpr size_t kMaxPendingPairRequests = 4;
    static constexpr int kPairRequestTimeoutSeconds = 45;
    std::vector<PendingPairRequest> pendingPairRequests_;
    std::vector<RemoteDevice> devices_;
    std::string machineId_;
    std::string pairCode_;
    clock::time_point pairUntil_{};     // eddig párosítható
    int pairFails_ = 0;
    clock::time_point pairLockUntil_{};
    // Headless első beállítás (claim) állapota: 4 jegyű kód, 2 perc ablak, 5 hiba -> 10 perc globális zár
    static constexpr int kClaimCodeWindowSeconds = 120;
    static constexpr int kClaimMaxFails = 5;
    static constexpr int kClaimLockSeconds = 600;
    static constexpr int kClaimStartCooldownSeconds = 30;
    static constexpr int kClaimNoAudioWindowSeconds = 600;
    static constexpr int kClaimSubmitTimeoutSeconds = 15;
    bool headlessMode_ = false;
    bool keyRefusalLogged_ = false;   // csak a híd szála
    bool remoteBrowserLogged_ = false;   // csak a híd szála
    clock::time_point startedAt_{ clock::now() };
    std::string claimCode_;
    clock::time_point claimUntil_{};
    clock::time_point claimLockUntil_{};
    clock::time_point claimLastStart_{};
    int claimFails_ = 0;
    bool claimHasStarted_ = false;
    int claimStartCooldownSec_ = kClaimStartCooldownSeconds;
    // Bluetooth (soros) csatorna: a távirányító tartaléka, ha a Wi-Fi nem stabil (bt_link.hpp)
    bool btEnabled_ = true;
    static constexpr int kBtRefreshSeconds = 30;
    clock::time_point btNextCheck_{};
    bool btReported_ = true;   // az utoljára kiírt állapot: így a sikertelen újrapróbák nem töltik tele a naplót
    btlink::RfcommListener bt_;
    btlink::AuthGate btGate_;
    std::vector<LinePending> linePending_;
    int lineTestPort_ = 0;
    net::socket_t lineTestListener_ = net::kInvalidSocket;

    /** Egy várakozó R1-elemzés: a kérő socketje, a kérés és az IR másolata (a munkaszál a mérőhöz nem nyúl). */
    struct AnalysisJob {
        net::socket_t sock = net::kInvalidSocket;
        int pointId = 0;
        std::string channel, req, step;
        aqulify::room::AnalysisRequest rq;
        std::vector<float> ir;
        double peak = 0.0;
        double sweepSec = 0.0;   // R3a: a pont mérőjelének hossza (a minimálfázis érvényes sávjához)
        std::vector<aqulify::room::FreqPoint> micCal;
        // B1: többpontos közös többletfázis-elemzés ("excess_common") bemenetei (a híd szála csak kimásolja)
        std::vector<aqulify::room::ExcessPointInput> multiIrs;
        // R3a: minimálfázisú IR ("ir_save" / "ir_get"; üres: elemzés). A mentést és a küldést a híd szála végzi.
        std::string irOp;
        std::string irName;
        // Basszus-összhang L2 ("bass_joint"): a páros-számítás és az optimalizálás bemenete (nem üres: ez a feladat)
        std::shared_ptr<aqulify::room::BassJointJob> bass;
        // Részletes korrekció ("detailed_correction"): a bemenet (nem üres: ez a feladat) és a kész szűrők
        std::shared_ptr<aqulify::room::MeasurementSession::DetailedInput> detailed;
        std::shared_ptr<aqulify::room::DetailedIrs> detailedIrs;
        // 2.1 mélynyomó-illesztés L2 ("sub_align" / "sub_align_polarity"): a felvételek pillanatképe és a kérés
        std::shared_ptr<aqulify::room::SubAlignJob> subAlign;
        std::shared_ptr<aqulify::room::SubAlignPolarityJob> subAlignPol;
        aqulify::room::NoiseProfile noise;   // resonances, spectrogram: a pont mérés előtti csendjének elemzése
        std::shared_ptr<std::atomic<bool>> superseded;   // csd: a kliens ugyanerre a pontra és csatornára újabbat kért
    };
    /** A munkaszálon elkészült minimálfázisú IR, amit a híd szála ment el vagy küld el a kérőnek. */
    struct MinPhaseIrDone {
        net::socket_t sock = net::kInvalidSocket;
        int pointId = 0;
        std::string channel, op, name;
        std::vector<float> ir;   // üres: a számolás nem sikerült
    };
    std::vector<MinPhaseIrDone> minPhaseIrDone_;   // asyncPairMtx_ védi
    static constexpr size_t kAnalysisMaxQueued = 8;
    std::mutex analysisMu_;
    std::vector<AnalysisJob> analysisQueue_;
    bool analysisRunning_ = false;
    AnalysisJob runningCsd_;       // a futó "csd" feladat címe és jelzője (az IR nélkül); analysisMu_ védi
    bool bassJointBusy_ = false;   // L2: egyszerre egy "bass_joint" számítás (sorban vagy futóban); analysisMu_ védi
    bool subAlignBusy_ = false;    // 2.1 L2: egyszerre egy "sub_align" / "sub_align_polarity" számítás; analysisMu_ védi

    /** Egy "ir_curve_get" kérés: ki kérte, és a kérés pillanatában érvényes beállítások (a híd szála olvassa ki). */
    struct IrCurveRequest {
        uint64_t serial = 0;
        uint32_t rate = 48000;
        int32_t width = 100;
        bool autogain = false;
    };
    std::mutex irCurveMu_;
    std::vector<IrCurveRequest> irCurveQueue_;                       // irCurveMu_ védi; kliensenként legfeljebb egy
    std::vector<std::pair<uint64_t, std::string>> irCurveReady_;     // irCurveMu_ védi; a kész válaszok a címzettel
    bool irCurveRunning_ = false;                                    // irCurveMu_ védi
    IrCurveCache irCurveCache_;                                      // csak a munkaszál (egyszerre legfeljebb egy fut)
    std::atomic<uint64_t> irCurvesComputed_{0};

    // Az EQ-görbe számoló szála (requestEqResponse); a stop() állítja le, a híd szála után
    std::mutex eqRespMu_;
    std::condition_variable eqRespCv_;
    std::vector<EqRespRequest> eqRespQueue_;                         // eqRespMu_ védi; kliensenként és csatornánként egy
    std::vector<std::pair<uint64_t, std::string>> eqRespReady_;      // eqRespMu_ védi; a kész válaszok a címzettel
    std::thread eqRespThread_;                                       // a híd szála indítja, az első kérésnél
    std::atomic<uint64_t> eqRespComputed_{0};
    std::atomic<uint64_t> testStereoSpectrumCount_{0};

    // Szobamérés és automatikus profilkezelés (E, H feladat)
    // Automatikus profilváltás (auto_profile.hpp): a beállítás, a legutóbb észlelt kimenet és a figyelés üteme
    autoprofile::Config autoProfile_;
    OutputWatch autoWatch_;
    clock::time_point autoLastPoll_{};
    aqulify::room::MeasureConfig lastMeasureConfig_{};
    net::Waker waker_;   // a híd szálának ébresztője: kimenő üzenet, kész számolás, leállítás
    int quickRounds_ = 0;   // csak a híd szála: egymás utáni körök, amelyek alig vártak (waitForWork)
    std::mutex outboxMu_;
    std::vector<std::string> outbox_;
    std::vector<std::pair<uint64_t, std::string>> outboxTo_;       // egyetlen kapcsolatnak (Client::serial)
    std::unique_ptr<aqulify::room::MicCalStore> micCal_;           // K2: kalibrációtár (cb_.micCalDir; nélküle nincs)
    std::shared_ptr<aqulify::room::RemoteMicHub> remoteMic_;       // K2: telefonos mérőmikrofonok (a méréssel együtt él)
    std::unique_ptr<aqulify::room::MeasurementSession> measure_;   // a tagok közül utolsóként: elsőként szűnik meg

    // ---------------------------------------------------------------- a betöltött szűrő görbéje (K39)

public:
    /** Csak a tesztekhez: ennyi görbe számolása futott le (a gyorsítótárból adott válasz nem számít). */
    uint64_t testIrCurvesComputed() const { return irCurvesComputed_.load(); }
    /** Csak a tesztekhez: ennyi EQ-görbe számolása futott le. */
    uint64_t testEqResponsesComputed() const { return eqRespComputed_.load(); }

private:
    /** Van-e betöltöttszűrő-adat, amiből a görbe számolható (mindhárom motorban van). */
    bool hasIrCurve() const { return cb_.getIr && cb_.getParams && cb_.sampleRate; }

    /**
     * "ir_curve_get": a számolás háttérszálon fut, a válasz ("ir_curve") csak a kérőnek megy. Ha a kliens előző kérése
     * még a sorban áll, az új kérés beállításai lépnek a helyére (egy válasz jön). A lánc 384 kHz fölött nem dolgozik,
     * ott a görbe a 384 kHz-es szűrőé.
     */
    void requestIrCurve(uint64_t serial) {
        ParamData p = cb_.getParams();
        sanitizeParams(p);   // a lánc is a határok közé vágott értékekkel építi a kernelt
        const IrCurveRequest rq{ serial, std::min(qualityRate(), audioopt::kMaxDspRate), p.convIrWidth, p.convAutogain != 0 };
        bool start = false;
        {
            std::lock_guard<std::mutex> lk(irCurveMu_);
            auto it = std::find_if(irCurveQueue_.begin(), irCurveQueue_.end(), [&](const auto& q) { return q.serial == serial; });
            if (it != irCurveQueue_.end()) *it = rq;
            else irCurveQueue_.push_back(rq);
            start = !irCurveRunning_;
            irCurveRunning_ = true;
        }
        if (start) startAsync([this] { runIrCurveWorker(); });
    }

    void runIrCurveWorker() {
        for (;;) {
            IrCurveRequest rq;
            {
                std::lock_guard<std::mutex> lk(irCurveMu_);
                if (irCurveQueue_.empty() || !running_) {
                    irCurveQueue_.clear();
                    irCurveRunning_ = false;
                    return;
                }
                rq = irCurveQueue_.front();
                irCurveQueue_.erase(irCurveQueue_.begin());
            }
            IrCurve failed;   // hiba esetén: a szűrő neve és csatornái, pontok nélkül (szűrő nélkül a csatornaszám 0)
            std::string msg;
            try {
                const IrData ir = cb_.getIr();
                failed.name = ir.name;
                failed.channels = ir.channels();
                failed.sampleRate = ir.empty() ? 0 : ir.sampleRate;
                uint64_t computed = 0;
                msg = irCurveJson(irCurveCache_.get(ir, rq.rate, rq.width, rq.autogain, computed));
                irCurvesComputed_ += computed;
            } catch (const std::exception& e) {
                logWorkerException("a szűrő görbéje", e.what());
                msg.clear();
            } catch (...) {
                logWorkerException("a szűrő görbéje", nullptr);
                msg.clear();
            }
            if (msg.empty()) msg = irCurveJson(failed);
            {
                std::lock_guard<std::mutex> lk(irCurveMu_);
                irCurveReady_.emplace_back(rq.serial, std::move(msg));
            }
            waker_.wake();
        }
    }

    static std::string irCurveJson(const IrCurve& c) {
        std::string s = "{\"type\":\"ir_curve\",\"name\":\"" + jsonEscape(c.name) + "\",\"sr\":" + std::to_string(c.sampleRate) +
                        ",\"channels\":" + std::to_string(c.channels);
        auto list = [&](const char* key, const std::vector<float>& v, int decimals) {
            s += ",\"" + std::string(key) + "\":[";
            for (size_t i = 0; i < v.size(); ++i) { if (i) s += ','; appendFloat(s, v[i], decimals); }
            s += ']';
        };
        list("freqs", c.freqs, 2);
        list("left_dbs", c.leftDb, 3);
        list("right_dbs", c.rightDb, 3);
        s += '}';
        return s;
    }

    /** A kész görbék kiküldése a kérőknek (a híd szálán); a közben lecsatlakozott kérőé elvész. */
    void deliverIrCurves() {
        std::vector<std::pair<uint64_t, std::string>> ready;
        {
            std::lock_guard<std::mutex> lk(irCurveMu_);
            if (irCurveReady_.empty()) return;
            ready.swap(irCurveReady_);
        }
        for (const auto& r : ready)
            for (auto& c : clients_)
                if (c->serial == r.first && !c->dead) { queueText(*c, r.second); break; }
    }

    /** K2: mic_cal_* üzenet. Olvasni bárki párosított kliens olvashat; írni csak helyi vagy admin (curIsAdmin). */
    void handleMicCal(const std::string& type, const json::Value& msg) {
        if (!micCal_) {
            sendText("{\"type\":\"mic_cal_error\",\"error\":\"unavailable\"}");
            return;
        }
        const aqulify::room::MicCalReplies r = micCal_->handle(type, msg, curIsAdmin());
        for (const auto& s : r.toRequester) sendText(s);
        for (const auto& s : r.toAll) broadcast(s);
    }

    static bool parseCalPointsIntoConfig(const json::Value* arr, aqulify::room::MeasureConfig& cfg, std::string& errMsg) {
        cfg.micCal.clear();
        if (!arr) return true; // opcionális: nincs megadva
        if (arr->type != json::Value::Type::Array) {
            errMsg = "Érvénytelen kalibrációs formátum.";
            return false;
        }
        std::vector<aqulify::room::FreqPoint> raw;
        raw.reserve(arr->arr.size());
        size_t row = 0;
        for (const auto& item : arr->arr) {
            ++row;
            if (item.type != json::Value::Type::Object) continue;
            float f = static_cast<float>(num(item, "freq", 0.0));
            float db = static_cast<float>(num(item, "db", 0.0));
            float phase = static_cast<float>(num(item, "phase", 0.0));
            if (!std::isfinite(f) || !std::isfinite(db) || f < 10.0f || f > 30000.0f || std::abs(db) > 30.0f) {
                errMsg = "A mikrofon-kalibráció " + std::to_string(row) +
                         ". pontja érvénytelen (10 Hz - 30 kHz, |dB| <= 30).";
                return false;
            }
            raw.push_back({ f, db, std::isfinite(phase) ? phase : 0.0f });
        }
        if (raw.empty()) return true;
        // Rendezés frekvencia szerint és azonos frekvenciák összevonása (átlag)
        std::sort(raw.begin(), raw.end(), [](const auto& a, const auto& b) { return a.freq < b.freq; });
        std::vector<aqulify::room::FreqPoint> pts;
        pts.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ) {
            size_t j = i + 1;
            double sumDb = raw[i].magDb;
            double sumPh = raw[i].phaseDeg;
            const float eps = std::max(1e-4f, raw[i].freq * 1e-6f);
            while (j < raw.size() && std::fabs(raw[j].freq - raw[i].freq) <= eps) {
                sumDb += raw[j].magDb;
                sumPh += raw[j].phaseDeg;
                ++j;
            }
            const double cnt = static_cast<double>(j - i);
            pts.push_back({ raw[i].freq, static_cast<float>(sumDb / cnt), static_cast<float>(sumPh / cnt) });
            i = j;
        }
        if (pts.size() < 3) {
            errMsg = "Túl kevés egyedi kalibrációs pont (minimum 3 szükséges).";
            return false;
        }
        cfg.micCal = std::move(pts);
        return true;
    }

    static void parseTargetAndSmoothingIntoConfig(const json::Value& msg, aqulify::room::MeasureConfig& mcfg) {
        if (const json::Value* tgt = msg.get("target")) {
            std::string t = tgt->stringOr("room_balanced");
            if (t == "channel_match") t = "room_balanced";
            mcfg.targetType = t;
        }
        const json::Value* bassV = msg.get("target_bass_db");
        const json::Value* trebV = msg.get("target_treble_db");
        const json::Value* kneeV = msg.get("target_knee_hz");
        if (bassV || trebV || kneeV) {
            mcfg.customTargetParams = true;
            if (bassV) mcfg.targetBassDb = std::clamp(static_cast<float>(bassV->numberOr(4.0)), -6.0f, 10.0f);
            if (trebV) mcfg.targetTrebleDb = std::clamp(static_cast<float>(trebV->numberOr(-3.0)), -6.0f, 3.0f);
            if (kneeV) mcfg.targetKneeHz = std::clamp(static_cast<float>(kneeV->numberOr(160.0)), 60.0f, 250.0f);
        }
        if (const json::Value* sm = msg.get("smoothing")) {
            if (sm->type == json::Value::Type::String && sm->stringOr("") == "var") {
                mcfg.smoothingFraction = -1;
            } else {
                const int sv = static_cast<int>(sm->numberOr(6.0));
                mcfg.smoothingFraction = (sv < 0) ? -1 : std::clamp(sv, 1, 24);
            }
        }
    }

    void handleStartMeasurement(const json::Value& msg, bool remote) {
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"auth\",\"error\":\"UNAUTHORIZED\",\"message\":\"A mérés csak a helyi gépről vagy adminisztrátortól indítható.\"}");
            return;
        }

        const float levelDb = std::clamp(static_cast<float>(num(msg, "level_db", -20.0)), -60.0f, -6.0f);
        const std::string channel = msg.get("channel") ? msg.get("channel")->stringOr("both") : "both";
        const std::string inputDev = msg.get("input_device") ? msg.get("input_device")->stringOr("") : "";
        const bool append = msg.get("append") && msg.get("append")->b;
        // U1: opcionális "verify": true – ellenőrző mérés a korrekcióval. A régi kliens nem küldi: a mérés a régi.
        const bool verify = msg.get("verify") && msg.get("verify")->b;
        // 2.1 L2 (A út): opcionális "sub_role" ("mains" | "sub" | "together_0" | "together_180"). A régi kliens nem küldi.
        const std::string subRole = msg.get("sub_role") ? msg.get("sub_role")->stringOr("") : "";
        // Basszus-összhang L4 (caps "measure_sum"): "sum" = a két hangszóró együtt, csak ellenőrző mérésként (sub_role nélkül)
        const bool sum = channel == "sum";
        if (sum && !verify && subRole.empty()) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"BAD_PARAMS\",\"message\":\"Az összeg-mérés csak ellenőrző mérésként indítható.\"}");
            return;
        }

        aqulify::room::MeasureConfig mcfg{};
        mcfg.channel = channel;
        mcfg.levelDb = levelDb;
        mcfg.durationSec = std::clamp(static_cast<float>(num(msg, "duration", 3.0)), 0.5f, 15.0f);
        // R0: opcionális mezők; a régi kliens nem küldi őket, ilyenkor a mérés a régi
        if (msg.get("tail_sec")) {
            mcfg.tailSec = std::clamp(static_cast<float>(num(msg, "tail_sec", 1.5)),
                                      static_cast<float>(aqulify::room::MeasurementSession::kTailSec),
                                      static_cast<float>(aqulify::room::MeasurementSession::kMaxTailSec));
        }
        mcfg.keepIr = msg.get("keep_ir") && msg.get("keep_ir")->b;
        // S3 L3: opcionális "remove_hum": true – a hálózati brumm kivonása (a régi kliens nem küldi)
        mcfg.removeHum = msg.get("remove_hum") && msg.get("remove_hum")->b;
        parseTargetAndSmoothingIntoConfig(msg, mcfg);
        std::string calErr;
        if (!parseCalPointsIntoConfig(msg.get("cal_points"), mcfg, calErr)) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"calibration\",\"error\":\"INVALID_CAL\",\"message\":\"" +
                     media::jsonEscape(calErr) + "\"}");
            return;
        }
        // K2: kalibrációtár: a cal_points az elsőbb; különben cal_id, különben a bemenet kötése (mic_cal_store.hpp)
        if (!msg.get("cal_points")) {
            if (micCal_) {
                if (!micCal_->applyToMeasureConfig(msg, inputDev, mcfg, calErr)) {
                    sendText("{\"type\":\"measurement_error\",\"step_id\":\"calibration\",\"error\":\"INVALID_CAL\",\"message\":\"" +
                             media::jsonEscape(calErr) + "\"}");
                    return;
                }
            } else if (msg.get("cal_id") && msg.get("cal_id")->type != json::Value::Type::Null) {
                sendText("{\"type\":\"measurement_error\",\"step_id\":\"calibration\",\"error\":\"INVALID_CAL\",\"message\":\"A kalibrációtár ezen a gépen nem érhető el.\"}");
                return;
            }
        }
        {
            // L4: az összeg-mérés után a csúszkás újraszámolás a nyers pontok csatornájával megy tovább (a "sum" csak
            // ennek az ellenőrző mérésnek az eredményében szerepel)
            const std::string baseChannel = lastMeasureConfig_.channel;
            lastMeasureConfig_ = mcfg;
            if (sum) lastMeasureConfig_.channel = baseChannel;
        }

        if (!measure_) {
            // Szigorú szabály: a termékkódban NEM lehet hamis szimuláció!
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"NOT_IMPLEMENTED\",\"message\":\"A mikrofonos mérés ezen a gépen még nem érhető el.\"}");
            return;
        }
        std::string err;
        if (!measure_->startMeasurement(mcfg, inputDev, err, append, verify, subRole)) {
            if (err == "NO_POINTS") {
                sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"NO_POINTS\",\"message\":\"Az ellenőrző méréshez előbb korrekció nélküli mérés kell.\"}");
                return;
            }
            if (err == "LEVEL_CHECK_REQUIRED") {
                sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"LEVEL_CHECK_REQUIRED\",\"message\":\"A 2.1 illesztés előtt szintpróba szükséges.\"}");
                return;
            }
            if (err == "ENV_CHANGED") {
                sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"ENV_CHANGED\",\"message\":\"A kimenet, a mintavétel vagy a mikrofon megváltozott a felvételek között.\"}");
                return;
            }
            if (err == "BAD_PARAMS") {
                sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"BAD_PARAMS\",\"message\":\"Érvénytelen mérési paraméterek.\"}");
                return;
            }
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"measuring\",\"error\":\"BUSY\",\"message\":\"Már fut egy mérés vagy szintpróba.\"}");
            return;
        }
        sendText("{\"type\":\"measurement_started\",\"channel\":\"" + media::jsonEscape(channel) + "\",\"level_db\":" + std::to_string(levelDb) +
                 (verify ? ",\"verify\":true" : "") +
                 (subRole.empty() ? "" : ",\"sub_role\":\"" + media::jsonEscape(subRole) + "\"") + "}");
    }

    /**
     * A mért IR-ek (R0): "measurement_ir_save" (a konvolver IR-tárába, felülírás nélkül), "measurement_ir_get"
     * (bináris "AEIR" keret csak a kérőnek), "measurement_response_get" (komplex frekvenciamenet). Jogosultság: mint
     * a mérésnél (helyi gép vagy admin). Hibánál measurement_error kóddal; kész mondatot nem küldünk.
     */
    void handleMeasurementIr(const std::string& type, const json::Value& msg, bool remote) {
        const std::string step = type == "measurement_ir_save" ? "ir_save"
                               : type == "measurement_ir_get" ? "ir_get" : "ir_response";
        const int pointId = static_cast<int>(num(msg, "point_id", 0.0));
        const std::string ch = msg.get("channel") ? msg.get("channel")->stringOr("") : "";
        // R3a: "variant": "min_phase" – a megtartott IR minimálfázisú változata (csak mentésnél és letöltésnél)
        const std::string variant = msg.get("variant") ? msg.get("variant")->stringOr("") : "";
        const bool minPhase = variant == "min_phase";
        // Részletes korrekció: "variant": "detailed" | "simple" – a kliens utolsó detailed_correction válaszának szűrője
        const bool detailed = type == "measurement_ir_save" && (variant == "detailed" || variant == "simple");
        auto fail = [&](const char* code) {
            sendText(measurementIrErrorJson(step, code, pointId, ch, minPhase || detailed ? variant : std::string()));
        };
        if (remote && !curIsAdmin()) { fail("UNAUTHORIZED"); return; }
        if (!measure_) { fail("NOT_IMPLEMENTED"); return; }
        if (detailed) { saveDetailedIr(msg, pointId, ch, variant); return; }
        if (!variant.empty() && (!minPhase || type == "measurement_response_get")) { fail("INVALID_PARAMS"); return; }
        if (ch != "left" && ch != "right" && ch != "mono") { fail("IR_NOT_FOUND"); return; }
        if (type == "measurement_response_get") {
            const std::string j = measure_->responseJson(pointId, ch, lastMeasureConfig_.micCal);
            if (j.empty()) fail("IR_NOT_FOUND");
            else sendText(j);
            return;
        }
        aqulify::room::MeasurementSession::StoredIr s;
        if (!measure_->getIr(pointId, ch, s)) { fail("IR_NOT_FOUND"); return; }
        // A sima export a régi kezdettől indul (irExportStart); a hosszkorlát ehhez a kezdethez mér, mint régen.
        // A minimálfázisú változat a teljes tárolt IR-ből számol (a hosszabb elő-részből pontosabb a basszus).
        const size_t exportFrom = minPhase ? size_t{0} : aqulify::room::MeasurementSession::irExportStart(s);
        if (s.ir.size() > kBridgeMaxIrFrames + exportFrom) s.ir.resize(kBridgeMaxIrFrames + exportFrom);
        // A soros (Bluetooth) kliens csak szöveget kaphat
        if (type == "measurement_ir_get" && cur_ && cur_->line) { fail("IR_BINARY_UNSUPPORTED"); return; }
        if (type == "measurement_ir_save" && (!cb_.loadLibraryIr || !cb_.saveLibraryIr)) { fail("NOT_IMPLEMENTED"); return; }
        const std::string name = measuredIrName(msg);

        if (minPhase) {
            // A minimálfázisú IR számolása (több nagy FFT) az elemző munkaszálon fut; a mentést / küldést utána a híd
            // szála végzi (progressAsyncPairing), csak a kérőnek.
            if (!cur_) { fail("NOT_IMPLEMENTED"); return; }
            AnalysisJob job;
            job.sock = cur_->sock;
            job.pointId = pointId;
            job.channel = ch;
            job.step = step;
            job.irOp = step;
            job.irName = name;
            job.ir = std::move(s.ir);
            job.peak = s.peak;
            job.sweepSec = s.sweepSec;
            if (!enqueueAnalysisJob(std::move(job))) fail("BUSY");
            return;
        }

        IrData ir;
        ir.sampleRate = aqulify::room::MeasurementSession::kRate;
        // Az export a régi kezdettel (10 ms a csúcs előtt): a hosszabb tárolt elő-rész csak az elemzésé, így a
        // mentett vagy letöltött IR (pl. konvolverbe töltve) nem kap új előkésleltetést.
        // (A hosszkorlát fent a vágás előtt fut; a vágás utáni hossz így legfeljebb annyi, mint régen.)
        if (exportFrom > 0) s.ir.erase(s.ir.begin(), s.ir.begin() + static_cast<std::ptrdiff_t>(exportFrom));
        ir.left = std::move(s.ir);
        if (type == "measurement_ir_get") {
            ir.name = "aqmeas:" + std::to_string(pointId) + ":" + ch;
            sendFrame(0x2, encodeIrMessage(ir));
            return;
        }
        ir.name = name.empty() ? "aqmeas-" + std::to_string(pointId) + "-" + ch : name;
        sendText(storeMeasuredIrJson(ir, pointId, ch, ""));
    }

    /** A mentett IR neve: a felület adja (fordítva); vezérlőkarakter nélkül, legfeljebb 120 bájt, UTF-8 karakterhatáron vágva. */
    static std::string measuredIrName(const json::Value& msg) {
        std::string name;
        for (unsigned char c : (msg.get("name") ? msg.get("name")->stringOr("") : std::string()))
            if (c >= 0x20 && c != 0x7f) name.push_back(static_cast<char>(c));
        if (name.size() > 120) {
            size_t cut = 120;
            while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut;
            name.resize(cut);
        }
        return name;
    }

    /**
     * Részletes korrekció: a kliens utolsó "detailed_correction" válaszához tartozó szűrő mentése (sztereó IR). Pontosan
     * az kerül a tárba, amit a kliens lát: új számítás nincs. Hiba: IR_NOT_FOUND (nincs ilyen válasz: előbb kérni
     * kell), NOT_ENOUGH_POINTS (a "detailed" ennyi pontból nem választható).
     */
    void saveDetailedIr(const json::Value& msg, int pointId, const std::string& ch, const std::string& variant) {
        auto fail = [&](const char* code) { sendText(measurementIrErrorJson("ir_save", code, pointId, ch, variant)); };
        if (!cb_.loadLibraryIr || !cb_.saveLibraryIr) { fail("NOT_IMPLEMENTED"); return; }
        const auto irs = cur_ ? cur_->detailedIrs : nullptr;
        if (!irs || irs->simple[0].empty()) { fail("IR_NOT_FOUND"); return; }
        if (variant == "detailed" && !irs->enoughPoints) { fail("NOT_ENOUGH_POINTS"); return; }
        const auto& src = variant == "detailed" ? irs->detailed : irs->simple;
        IrData ir;
        ir.sampleRate = irs->rate;
        ir.left = src[0];
        ir.right = src[1];
        ir.name = measuredIrName(msg);
        if (ir.name.empty()) ir.name = "aqmeas-" + variant;
        sendText(storeMeasuredIrJson(ir, pointId, "both", variant));
    }

    /** measurement_error egy IR-műveletre (R0; a "variant" mezővel, ha a kérésben ismert változat volt). */
    static std::string measurementIrErrorJson(const std::string& step, const char* code, int pointId,
                                              const std::string& ch, const std::string& variant) {
        return "{\"type\":\"measurement_error\",\"step_id\":\"" + step + "\",\"error\":\"" + code +
               "\",\"point_id\":" + std::to_string(pointId) + ",\"channel\":\"" + media::jsonEscape(ch) + "\"" +
               (variant.empty() ? "" : ",\"variant\":\"" + variant + "\"") + ",\"message\":\"\"}";
    }

    /** IR mentése a konvolver tárába felülírás nélkül; a válasz (measurement_ir_saved vagy measurement_error) JSON-ja. */
    std::string storeMeasuredIrJson(const IrData& ir, int pointId, const std::string& ch, const std::string& variant) {
        bool wrote = false;
        const std::string id = storeIrUnique(ir, cb_.loadLibraryIr, cb_.saveLibraryIr, wrote);
        if (!wrote) keepStoredIr(id);   // a motor korábban magától tette el: mostantól a felhasználóé
        if (id.empty()) return measurementIrErrorJson("ir_save", "IR_STORE_FAILED", pointId, ch, variant);
        return "{\"type\":\"measurement_ir_saved\",\"point_id\":" + std::to_string(pointId) + ",\"channel\":\"" + ch +
               "\"" + (variant.empty() ? "" : ",\"variant\":\"" + variant + "\"") + ",\"id\":\"" + id + "\",\"sr\":" +
               std::to_string(ir.sampleRate) + ",\"frames\":" + std::to_string(ir.frames()) +
               ",\"existed\":" + (wrote ? "false" : "true") + "}";
    }

    /**
     * Elemzés vagy minimálfázisú IR a munkaszál sorába; false: tele a sor (BUSY). A híd szálán hívandó.
     * "csd": ugyanannak a kliensnek ugyanarra a pontra és csatornára szóló korábbi kérését az új kiváltja, akár sorban
     * áll, akár fut (a sűrű vízesés lassú gépen másodpercekig is számolódhat). A kiváltott kérés válasza SUPERSEDED.
     */
    bool enqueueAnalysisJob(AnalysisJob&& job) {
        bool queued = false, start = false;
        std::vector<AnalysisJob> dropped;
        {
            std::lock_guard<std::mutex> lk(analysisMu_);
            const bool csd = job.superseded != nullptr;
            auto older = [&](const AnalysisJob& j) {
                return csd && j.superseded && j.sock == job.sock && j.pointId == job.pointId && j.channel == job.channel;
            };
            for (auto it = analysisQueue_.begin(); it != analysisQueue_.end();) {
                if (!older(*it)) { ++it; continue; }
                dropped.push_back(std::move(*it));
                it = analysisQueue_.erase(it);
            }
            // L2: egyszerre egy "bass_joint" és egyszerre egy "sub_align" (a második BUSY); a jelzőt a munkaszál törli
            const bool isSubAlign = job.subAlign || job.subAlignPol;
            const bool bassBlocked = job.bass && bassJointBusy_;
            const bool subAlignBlocked = isSubAlign && subAlignBusy_;
            if (!bassBlocked && !subAlignBlocked && analysisQueue_.size() < kAnalysisMaxQueued) {
                if (job.bass) bassJointBusy_ = true;
                if (isSubAlign) subAlignBusy_ = true;
                if (older(runningCsd_)) runningCsd_.superseded->store(true);
                analysisQueue_.push_back(std::move(job));
                queued = true;
                start = !analysisRunning_;
                analysisRunning_ = true;
            }
        }
        for (const auto& d : dropped) sendText(analysisErrorJson(d.step, "SUPERSEDED", d.pointId, d.channel, d.rq.kind, d.req));
        if (start) startAsync([this] { runAnalysisWorker(); });   // a híd szálán (az asyncWorkers_ csak itt változik)
        return queued;
    }

    /** A munkaszálon elkészült minimálfázisú IR-ek mentése / küldése a kérőnek (a híd szálán). */
    void deliverMinPhaseIrs(std::vector<MinPhaseIrDone>& ready) {
        for (auto& d : ready) {
            Client* target = nullptr;
            for (auto& c : clients_)
                if (c->sock == d.sock && !c->dead) target = c.get();
            if (!target) continue;
            if (d.ir.empty()) {
                queueText(*target, measurementIrErrorJson(d.op, "ANALYSIS_FAILED", d.pointId, d.channel, "min_phase"));
                continue;
            }
            IrData ir;
            ir.sampleRate = aqulify::room::MeasurementSession::kRate;
            ir.left = std::move(d.ir);
            if (d.op == "ir_get") {
                ir.name = "aqmeas:" + std::to_string(d.pointId) + ":" + d.channel + ":min_phase";
                queueFrame(*target, 0x2, encodeIrMessage(ir));
            } else {
                ir.name = d.name.empty() ? "aqmeas-" + std::to_string(d.pointId) + "-" + d.channel + "-minphase" : d.name;
                queueText(*target, storeMeasuredIrJson(ir, d.pointId, d.channel, "min_phase"));
            }
        }
    }

    static std::string analysisErrorJson(const std::string& step, const char* code, int pointId, const std::string& ch,
                                         const std::string& kind, const std::string& req) {
        std::string j = "{\"type\":\"measurement_error\",\"step_id\":\"" + step + "\",\"error\":\"" + code +
                        "\",\"point_id\":" + std::to_string(pointId) + ",\"channel\":\"" + media::jsonEscape(ch) +
                        "\",\"kind\":\"" + kind + "\"";
        if (!req.empty()) j += ",\"req\":\"" + req + "\"";
        return j + ",\"message\":\"\"}";
    }

    /**
     * R1: elemzés a megtartott, mért IR-ből: "analysis_request" {point_id, channel, kind, …} → "analysis_result"
     * csak a kérőnek (room/room_analysis.hpp). A híd szála csak ellenőriz és kimásolja az IR-t; a számítás az elemző
     * munkaszálon fut, a kérések sorban (legfeljebb kAnalysisMaxQueued várhat, fölötte BUSY). Jogosultság: mint a
     * mérésnél (helyi gép vagy admin). Hiba: measurement_error, step_id "analysis_<kind>" (ismeretlen kindnál
     * "analysis_request"), error: UNAUTHORIZED | INVALID_KIND | INVALID_PARAMS | NOT_IMPLEMENTED | IR_NOT_FOUND |
     * BUSY | ANALYSIS_FAILED | SUPERSEDED (csd: újabb kérés váltotta ki); kész mondatot nem küldünk (a felület fordít).
     */
    void handleAnalysisRequest(const json::Value& msg, bool remote) {
        const int pointId = static_cast<int>(std::clamp(num(msg, "point_id", 0.0), -1e9, 1e9));
        const std::string ch = msg.get("channel") ? msg.get("channel")->stringOr("") : "";
        std::string kind = msg.get("kind") ? msg.get("kind")->stringOr("") : "";
        if (!aqulify::room::isAnalysisKind(kind)) kind.clear();
        // A kérés saját azonosítója (változatlanul visszakapja): [A-Za-z0-9_-], legfeljebb 32 karakter, különben elhagyjuk
        std::string req = msg.get("req") ? msg.get("req")->stringOr("") : "";
        if (req.size() > 32 || !std::all_of(req.begin(), req.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '_' || c == '-';
            }))
            req.clear();
        const std::string step = kind.empty() ? "analysis_request" : "analysis_" + kind;
        auto fail = [&](const char* code) { sendText(analysisErrorJson(step, code, pointId, ch, kind, req)); };
        if (remote && !curIsAdmin()) { fail("UNAUTHORIZED"); return; }
        if (kind.empty()) { fail("INVALID_KIND"); return; }
        if (!measure_ || !cur_) { fail("NOT_IMPLEMENTED"); return; }
        if (kind == "bass_joint") { handleBassJointRequest(msg, pointId, ch, req, step); return; }
        if (kind == "detailed_correction") { handleDetailedRequest(msg, pointId, ch, req, step); return; }
        if (kind == "sub_align") { handleSubAlignRequest(msg, pointId, ch, req, step); return; }
        if (kind == "sub_align_polarity") { handleSubAlignPolarityRequest(msg, pointId, ch, req, step); return; }
        if (ch != "left" && ch != "right" && ch != "mono") { fail("IR_NOT_FOUND"); return; }

        AnalysisJob job;
        job.rq.kind = kind;
        if (kind == "acoustics") {
            const std::string bands = msg.get("bands") ? msg.get("bands")->stringOr("octave") : "octave";
            if (bands != "octave" && bands != "third") { fail("INVALID_PARAMS"); return; }
            job.rq.third = bands == "third";
        } else if (kind == "etc" || kind == "step") {
            job.rq.lenMs = num(msg, "ms", 0.0);   // 0: alapérték; a határokra a room_analysis vág
        } else if (aqulify::room::isPhaseKind(kind)) {
            // R3a: window_ms 0 (vagy hiányzik) = a teljes IR; egyébként 5..2000 ms-ra vágva
            const double w = num(msg, "window_ms", 0.0);
            job.rq.windowMs = std::isfinite(w) && w > 0.0
                                  ? std::clamp(w, aqulify::room::kPhaseWindowMinMs, aqulify::room::kPhaseWindowMaxMs)
                                  : 0.0;
        } else if (kind == "fdw") {
            const double cyc = num(msg, "cycles", aqulify::room::kFdwDefaultCycles);
            job.rq.cycles = std::isfinite(cyc) ? std::clamp(cyc, aqulify::room::kFdwMinCycles, aqulify::room::kFdwMaxCycles)
                                               : aqulify::room::kFdwDefaultCycles;
        } else if (kind == "excess_common") {
            // B1: közös többletfázis több korrekció nélküli pontból (cycles, band_lo, band_hi, point_ids opcionális)
            const double cyc = num(msg, "cycles", aqulify::room::kExcessDefaultCycles);
            job.rq.cycles = std::isfinite(cyc) ? std::clamp(cyc, aqulify::room::kFdwMinCycles, aqulify::room::kFdwMaxCycles)
                                               : aqulify::room::kExcessDefaultCycles;
            const double bLo = num(msg, "band_lo", aqulify::room::kExcessDefaultBandLoHz);
            const double bHi = num(msg, "band_hi", aqulify::room::kExcessDefaultBandHiHz);
            if (!std::isfinite(bLo) || !std::isfinite(bHi)) { fail("INVALID_PARAMS"); return; }
            job.rq.excessBandLoHz =
                std::clamp(bLo, aqulify::room::kExcessMinBandLoHz, aqulify::room::kExcessMaxBandHiHz);
            job.rq.excessBandHiHz =
                std::clamp(bHi, aqulify::room::kExcessMinBandLoHz, aqulify::room::kExcessMaxBandHiHz);
            if (!(job.rq.excessBandHiHz > job.rq.excessBandLoHz)) { fail("INVALID_PARAMS"); return; }
            std::vector<int> filterIds;
            if (const json::Value* pids = msg.get("point_ids")) {
                if (pids->type != json::Value::Type::Array) { fail("INVALID_PARAMS"); return; }
                for (const auto& e : pids->arr) {
                    if (e.type != json::Value::Type::Number || !std::isfinite(e.num) || e.num < 1.0 || e.num > 1e9) {
                        fail("INVALID_PARAMS");
                        return;
                    }
                    const int id = static_cast<int>(e.num);
                    if (std::find(filterIds.begin(), filterIds.end(), id) == filterIds.end())
                        filterIds.push_back(id);
                }
            }
            auto items = measure_->getPointIrs(ch, filterIds);
            if (items.size() < aqulify::room::kExcessMinPoints) { fail("NOT_ENOUGH_POINTS"); return; }
            job.sock = cur_->sock;
            job.pointId = pointId;
            job.channel = ch;
            job.req = req;
            job.step = step;
            job.multiIrs.reserve(items.size());
            for (auto& it : items) {
                job.multiIrs.push_back({ it.pointId, std::move(it.ir.ir), it.ir.peak, it.ir.sweepSec });
            }
            if (!enqueueAnalysisJob(std::move(job))) fail("BUSY");
            return;
        } else if (kind == "spectrogram") {
            // Minden mező elhagyható; a határokra (a cellák számára is) a computeSpectrogram vág
            auto& c = job.rq.spec;
            c.rangeMs = num(msg, "range_ms", c.rangeMs);
            c.fMin = std::clamp(num(msg, "f_min", c.fMin), 10.0, 20000.0);
            c.fMax = std::clamp(num(msg, "f_max", c.fMax), 10.0, 20000.0);
            c.slices = static_cast<int>(std::clamp(num(msg, "slices", c.slices), 1.0, double(aqulify::room::kSpecMaxSlices)));
            c.points = static_cast<int>(std::clamp(num(msg, "points", c.points), 1.0, double(aqulify::room::kSpecMaxPoints)));
            if (!std::isfinite(c.rangeMs) || !(c.fMax >= 1.5 * c.fMin)) { fail("INVALID_PARAMS"); return; }
        } else if (kind == "csd") {
            auto& c = job.rq.csd;
            c.startMs = std::clamp(num(msg, "start_ms", 0.0), -20.0, 1000.0);
            c.rangeMs = std::clamp(num(msg, "range_ms", 300.0), 0.0, 2000.0);
            c.slices = static_cast<int>(std::clamp(num(msg, "slices", 30.0), 1.0, double(aqulify::room::kCsdMaxSlices)));
            c.windowMs = std::clamp(num(msg, "window_ms", 300.0), 5.0, 1000.0);
            c.fMin = std::clamp(num(msg, "f_min", 20.0), 10.0, 20000.0);
            c.fMax = std::clamp(num(msg, "f_max", 20000.0), 10.0, 20000.0);
            c.points = static_cast<int>(std::clamp(num(msg, "points", 200.0), 10.0, double(aqulify::room::kCsdMaxPoints)));
            if (!(c.fMax >= 1.5 * c.fMin)) { fail("INVALID_PARAMS"); return; }
            job.superseded = std::make_shared<std::atomic<bool>>(false);
        }   // resonances: nincs saját mezője
        aqulify::room::MeasurementSession::StoredIr s;
        if (!measure_->getIr(pointId, ch, s, kind == "resonances" || kind == "spectrogram" ? &job.noise : nullptr)) { fail("IR_NOT_FOUND"); return; }
        job.sock = cur_->sock;
        job.pointId = pointId;
        job.channel = ch;
        job.req = req;
        job.step = step;
        job.ir = std::move(s.ir);
        job.peak = s.peak;
        job.sweepSec = s.sweepSec;
        job.micCal = lastMeasureConfig_.micCal;
        if (!enqueueAnalysisJob(std::move(job))) fail("BUSY");
    }

    /**
     * Basszus-összhang L2: "analysis_request" kind "bass_joint" {point_ids?, f_lo?, f_hi?, max_bands?, max_boost_db?,
     * mode?: "auto" | "min_phase" | "linear_phase"} → "analysis_result" kind "bass_joint" (room/bass_joint_json.hpp).
     * A mono-keverés, a mélyvágás, a mintavétel és a decramp a futó beállításból jön; a célgörbe a legutóbbi mérésé.
     * A híd szála csak ellenőriz és a nyers IR-párokat másolja ki; a számítás a munkaszálon fut. Egyszerre egy ilyen
     * kérés lehet (a második: BUSY). Hiba (measurement_error, step_id "analysis_bass_joint"): BAD_PARAMS (rossz mező),
     * BUSY, illetve a számítás kódja: NO_POINTS | TOO_FEW_POINTS | BAD_POINT (point_id: a hibás pont) | GRID_MISMATCH |
     * BAD_TARGET.
     */
    void handleBassJointRequest(const json::Value& msg, int pointId, const std::string& ch, const std::string& req,
                                const std::string& step) {
        const std::string kind = "bass_joint";
        auto fail = [&](const char* code) { sendText(analysisErrorJson(step, code, pointId, ch, kind, req)); };
        namespace rm = aqulify::room;
        auto job = std::make_shared<rm::BassJointJob>();
        rm::BassJointConfig& c = job->cfg;
        // Elhagyható számmezők: ha jelen van, szám kell (különben BAD_PARAMS); a határokat az optimalizáló ellenőrzi
        auto optNum = [&](const char* key, double def, bool& ok) {
            const json::Value* v = msg.get(key);
            if (!v) return def;
            if (v->type != json::Value::Type::Number || !std::isfinite(v->num)) ok = false;
            return v->num;
        };
        bool ok = true;
        c.fLo = optNum("f_lo", 20.0, ok);
        c.fHi = optNum("f_hi", 250.0, ok);
        const double mb = optNum("max_bands", 30.0, ok);
        c.maxBoostDb = optNum("max_boost_db", 6.0, ok);
        if (!ok || mb != std::floor(mb) || mb < 1.0 || mb > 30.0 || c.fHi > rm::kBassPairFMaxHz || c.fLo < rm::kBassPairFMinHz) {
            fail("BAD_PARAMS");
            return;
        }
        c.maxSections = static_cast<int>(mb);
        if (const json::Value* m = msg.get("mode")) {
            const std::string s = m->stringOr("");
            if (s == "auto") c.mode = rm::BassPlayMode::Auto;
            else if (s == "min_phase") c.mode = rm::BassPlayMode::MinPhase;
            else if (s == "linear_phase") c.mode = rm::BassPlayMode::LinearPhase;
            else { fail("BAD_PARAMS"); return; }
        }
        if (const json::Value* pids = msg.get("point_ids")) {
            if (pids->type != json::Value::Type::Array) { fail("BAD_PARAMS"); return; }
            for (const auto& e : pids->arr) {
                if (e.type != json::Value::Type::Number || !std::isfinite(e.num) || e.num < 1.0 || e.num > 1e9) {
                    fail("BAD_PARAMS");
                    return;
                }
                const int id = static_cast<int>(e.num);
                if (std::find(job->requestedIds.begin(), job->requestedIds.end(), id) == job->requestedIds.end())
                    job->requestedIds.push_back(id);
            }
        }
        // A futó beállításból: mono-keverés, mélyvágás, EQ-túlmintavételezés, EQ-mód; a mintavétel a motoré
        const ParamData p = cb_.getParams ? cb_.getParams() : ParamData{};
        c.sampleRate = cb_.sampleRate ? cb_.sampleRate() : 48000.0;
        if (!(c.sampleRate >= 8000.0)) c.sampleRate = 48000.0;
        c.decramp = rm::bassDecrampFactor(p.eqDecramp, c.sampleRate);
        c.subsonicHz = p.subsonicHz > 0 ? static_cast<double>(p.subsonicHz) : 0.0;
        c.mono.on = p.has(kFlagMono) && p.monoAmount > 0.0f;
        c.mono.amount = c.mono.on ? std::clamp(static_cast<double>(p.monoAmount) / 100.0, 0.0, 1.0) : 0.0;
        c.mono.freqHz = std::clamp(static_cast<double>(p.monoFreqHz), 40.0, 250.0);
        c.mono.fir = p.monoMode != 0;
        job->currentEqMode = p.eqMode;
        job->micCal = lastMeasureConfig_.micCal;
        job->targetCfg = lastMeasureConfig_;
        job->targetCfg.micCal.clear();
        if (rm::isPreserveTarget(job->targetCfg)) job->preserveRef = measure_->preserveReference();
        job->raws = measure_->bassPairInputs(job->requestedIds);   // csak másolás a zár alatt

        AnalysisJob aj;
        aj.sock = cur_->sock;
        aj.pointId = pointId;
        aj.channel = ch;
        aj.req = req;
        aj.step = step;
        aj.rq.kind = kind;
        aj.bass = std::move(job);
        if (!enqueueAnalysisJob(std::move(aj))) fail("BUSY");
    }

    /**
     * 2.1 mélynyomó-illesztés L2 (A út): "analysis_request" kind "sub_align" {max_hz?: 40..120 (alap 70),
     * current_cutoff_hz?: 0 | 30..250 (alap 0 = becsüld), current_slope_db_per_oct?: 12 | 24 | 48 (alap 12),
     * sub_slopes?: a mélynyomón beállítható meredekségek, pl. [12, 24] (alap [12]), target?...} → "analysis_result" kind "sub_align"
     * (room/sub_align_json.hpp). A számítás az elemző munkaszálon fut, egyszerre egy kérés (a második: BUSY).
     */
    void handleSubAlignRequest(const json::Value& msg, int pointId, const std::string& ch, const std::string& req,
                               const std::string& step) {
        const std::string kind = "sub_align";
        auto fail = [&](const char* code) { sendText(analysisErrorJson(step, code, pointId, ch, kind, req)); };
        namespace rm = aqulify::room;
        auto optNum = [&](const char* key, double def, bool& ok) {
            const json::Value* v = msg.get(key);
            if (!v) return def;
            if (v->type != json::Value::Type::Number || !std::isfinite(v->num)) ok = false;
            return v->num;
        };
        bool ok = true;
        const double maxHz = optNum("max_hz", rm::kSubAlignDefaultMaxFcHz, ok);
        const double curFc = optNum("current_cutoff_hz", 0.0, ok);
        if (!ok || maxHz < rm::kSubAlignReqMinMaxHz || maxHz > rm::kSubAlignReqMaxMaxHz ||
            curFc < 0.0 || (curFc > 0.0 && (curFc < 30.0 || curFc > 250.0))) {
            fail("BAD_PARAMS");
            return;
        }
        const double curSlope = optNum("current_slope_db_per_oct", 12.0, ok);
        std::vector<int> slopes;
        auto isSlope = [](double v) { return v == 12.0 || v == 24.0 || v == 48.0; };
        if (const json::Value* list = msg.get("sub_slopes")) {
            if (list->type != json::Value::Type::Array || list->arr.empty() || list->arr.size() > 3) ok = false;
            else
                for (const auto& v : list->arr) {
                    if (v.type != json::Value::Type::Number || !isSlope(v.num)) { ok = false; break; }
                    const int s = static_cast<int>(v.num);
                    if (std::find(slopes.begin(), slopes.end(), s) == slopes.end()) slopes.push_back(s);
                }
        } else {
            slopes = { 12 };
        }
        if (!ok || !isSlope(curSlope)) {
            fail("BAD_PARAMS");
            return;
        }
        auto job = std::make_shared<rm::SubAlignJob>();
        job->currentSlopeDbPerOct = static_cast<int>(curSlope);
        job->subSlopes = std::move(slopes);
        job->maxHz = maxHz;
        job->currentCutoffHz = curFc;
        job->sampleRate = cb_.sampleRate ? cb_.sampleRate() : 48000.0;
        if (!(job->sampleRate >= 8000.0)) job->sampleRate = 48000.0;
        job->targetCfg = lastMeasureConfig_;
        job->targetCfg.micCal.clear();
        parseTargetAndSmoothingIntoConfig(msg, job->targetCfg);
        job->snap = measure_->subAlignSnapshot();

        AnalysisJob aj;
        aj.sock = cur_->sock;
        aj.pointId = pointId;
        aj.channel = ch;
        aj.req = req;
        aj.step = step;
        aj.rq.kind = kind;
        aj.subAlign = std::move(job);
        if (!enqueueAnalysisJob(std::move(aj))) fail("BUSY");
    }

    /**
     * 2.1 mélynyomó-illesztés L2 (A út): 0° / 180° polaritás-döntés két együtt mért felvételből ("together_0",
     * "together_180"). "analysis_request" kind "sub_align_polarity" {crossover_hz?: 20..250 (alap 70)} →
     * "analysis_result" kind "sub_align_polarity" (decision: "deg0" | "deg180" | "undecided", diff_db).
     */
    void handleSubAlignPolarityRequest(const json::Value& msg, int pointId, const std::string& ch, const std::string& req,
                                       const std::string& step) {
        const std::string kind = "sub_align_polarity";
        auto fail = [&](const char* code) { sendText(analysisErrorJson(step, code, pointId, ch, kind, req)); };
        namespace rm = aqulify::room;
        double fc = rm::kSubAlignDefaultMaxFcHz;
        if (const json::Value* v = msg.get("crossover_hz")) {
            if (v->type != json::Value::Type::Number || !std::isfinite(v->num) || v->num < 20.0 || v->num > 250.0) {
                fail("BAD_PARAMS");
                return;
            }
            fc = v->num;
        }
        auto job = std::make_shared<rm::SubAlignPolarityJob>();
        job->crossoverHz = fc;
        job->snap = measure_->subAlignSnapshot();

        AnalysisJob aj;
        aj.sock = cur_->sock;
        aj.pointId = pointId;
        aj.channel = ch;
        aj.req = req;
        aj.step = step;
        aj.rq.kind = kind;
        aj.subAlignPol = std::move(job);
        if (!enqueueAnalysisJob(std::move(aj))) fail("BUSY");
    }

    /**
     * Részletes korrekció: "analysis_request" kind "detailed_correction" {point_ids?} → "analysis_result" "detailed"
     * objektummal (room/detailed_json.hpp). A cél, a simítás és a kalibráció a legutóbbi mérésé. A híd szála csak
     * ellenőriz és másol. Hiba (measurement_error, step_id "analysis_detailed_correction"): INVALID_PARAMS (rossz
     * point_ids), NO_POINTS | BAD_POINT (point_id: a hibás pont) | IR_NOT_FOUND (MeasurementSession::detailedInput),
     * BUSY, ANALYSIS_FAILED.
     */
    void handleDetailedRequest(const json::Value& msg, int pointId, const std::string& ch, const std::string& req,
                               const std::string& step) {
        const std::string kind = "detailed_correction";
        auto fail = [&](const char* code, int id) { sendText(analysisErrorJson(step, code, id, ch, kind, req)); };
        std::vector<int> ids;
        if (const json::Value* pids = msg.get("point_ids")) {
            if (pids->type != json::Value::Type::Array) { fail("INVALID_PARAMS", pointId); return; }
            for (const auto& e : pids->arr) {
                if (e.type != json::Value::Type::Number || !std::isfinite(e.num) || e.num < 1.0 || e.num > 1e9) {
                    fail("INVALID_PARAMS", pointId);
                    return;
                }
                ids.push_back(static_cast<int>(e.num));
            }
        }
        AnalysisJob job;
        job.detailed = std::make_shared<aqulify::room::MeasurementSession::DetailedInput>();
        std::string err;
        int bad = 0;
        if (!measure_->detailedInput(ids, lastMeasureConfig_, *job.detailed, err, bad)) {
            fail(err.c_str(), bad ? bad : pointId);
            return;
        }
        job.sock = cur_->sock;
        job.pointId = pointId;
        job.channel = ch;
        job.req = req;
        job.step = step;
        job.rq.kind = kind;
        if (!enqueueAnalysisJob(std::move(job))) fail("BUSY", pointId);
    }

public:
    /**
     * Csak a tesztekhez (test_core): ha > 0, az elemző munkaszál a következő feladat számítása előtt kivételt dob (és
     * eggyel csökkenti). Alapértéke 0, a kiadott kód soha nem állítja, így ott hatástalan (egy atomi olvasás
     * feladatonként, nem valós idejű szálon).
     */
    static inline std::atomic<int> testAnalysisThrows{0};
    /** Csak a tesztekhez: ha > 0, minden elemző feladat ennyi ms-ot vár a számítás előtt (alapérték 0, hatástalan). */
    static inline std::atomic<int> testAnalysisDelayMs{0};

private:
    /** A „bass_joint” és „sub_align” foglaltsági jelzőjét a feladat végén mindig visszaállítja, kivétel esetén is (RAII). */
    struct BassBusyReset {
        WebSocketBridge* self;
        bool bass;
        bool subAlign;
        ~BassBusyReset() {
            if (!bass && !subAlign) return;
            std::lock_guard<std::mutex> lk(self->analysisMu_);
            if (bass) self->bassJointBusy_ = false;
            if (subAlign) self->subAlignBusy_ = false;
        }
    };

    /**
     * Egy elemző feladat kiszámítása. Visszaadja a kérőnek szóló választ; üres, ha az eredmény más úton megy (a
     * minimálfázisú IR-t a híd szála menti vagy küldi). Dobhat kivételt; a hívó (`runAnalysisWorker`) kezeli.
     */
    std::string computeAnalysisJob(AnalysisJob& job) {
        if (const int ms = testAnalysisDelayMs.load(std::memory_order_relaxed); ms > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        if (testAnalysisThrows.load(std::memory_order_relaxed) > 0 && testAnalysisThrows.fetch_sub(1) > 0)
            throw std::runtime_error("teszt: szándékos kivétel az elemző munkaszálon");
        if (job.bass) {   // L2: Basszus-összhang (L0 páros + L1 optimalizáló) a munkaszálon
            std::string code;
            int badId = 0;
            std::string res = aqulify::room::runBassJointJob(*job.bass, job.pointId, job.channel, job.req, code, badId);
            if (res.empty())
                res = analysisErrorJson(job.step, code.empty() ? "ANALYSIS_FAILED" : code.c_str(),
                                        badId ? badId : job.pointId, job.channel, job.rq.kind, job.req);
            return res;
        }
        if (job.subAlign) {   // 2.1 L2: mélynyomó-illesztés (A út) a munkaszálon
            std::string code;
            std::string res = aqulify::room::runSubAlignJob(*job.subAlign, job.pointId, job.channel, job.req, code);
            if (res.empty())
                res = analysisErrorJson(job.step, code.empty() ? "ANALYSIS_FAILED" : code.c_str(),
                                        job.pointId, job.channel, job.rq.kind, job.req);
            return res;
        }
        if (job.subAlignPol) {   // 2.1 L2: 0° / 180° polaritás-döntés a munkaszálon
            std::string code;
            std::string res = aqulify::room::runSubAlignPolarityJob(*job.subAlignPol, job.pointId, job.channel, job.req, code);
            if (res.empty())
                res = analysisErrorJson(job.step, code.empty() ? "ANALYSIS_FAILED" : code.c_str(),
                                        job.pointId, job.channel, job.rq.kind, job.req);
            return res;
        }
        if (job.detailed) {   // Részletes korrekció
            aqulify::room::DetailedIrs irs;
            std::string res = aqulify::room::runDetailedJob(*job.detailed, job.pointId, job.channel, job.req,
                                                            [this] { return !running_.load(); }, irs);
            if (res.empty()) return analysisErrorJson(job.step, "ANALYSIS_FAILED", job.pointId, job.channel, job.rq.kind, job.req);
            job.detailedIrs = std::make_shared<aqulify::room::DetailedIrs>(std::move(irs));
            return res;
        }
        if (!job.irOp.empty()) {   // R3a: minimálfázisú IR; a mentés / küldés a híd szálán
            MinPhaseIrDone d;
            d.sock = job.sock;
            d.pointId = job.pointId;
            d.channel = job.channel;
            d.op = job.irOp;
            d.name = job.irName;
            d.ir = aqulify::room::minimumPhaseIr(job.ir, aqulify::room::MeasurementSession::kRate,
                                                 aqulify::room::sweepValidBand(job.sweepSec));
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            minPhaseIrDone_.push_back(std::move(d));
            return std::string();
        }
        if (job.rq.kind == "excess_common") {   // B1: többpontos közös többletfázis a munkaszálon
            aqulify::room::ExcessCommonParams ep;
            ep.cycles = job.rq.cycles;
            ep.bandLoHz = job.rq.excessBandLoHz;
            ep.bandHiHz = job.rq.excessBandHiHz;
            const aqulify::room::ExcessCommonResult er =
                aqulify::room::computeExcessCommon(job.multiIrs, aqulify::room::MeasurementSession::kRate, ep);
            std::string res = er.ok
                                  ? aqulify::room::excessCommonResultJson(
                                        er, job.pointId, job.channel, job.req, aqulify::room::MeasurementSession::kRate)
                                  : std::string();
            if (res.empty()) {
                const char* code = er.notEnoughPoints ? "NOT_ENOUGH_POINTS" : "ANALYSIS_FAILED";
                res = analysisErrorJson(job.step, code, job.pointId, job.channel, job.rq.kind, job.req);
            }
            return res;
        }
        std::string res = aqulify::room::analysisResultJson(job.rq, job.pointId, job.channel, job.req, job.ir, job.peak,
                                                            aqulify::room::MeasurementSession::kRate, job.micCal,
                                                            job.sweepSec, &job.noise, [&] {
                                                                return !running_.load() || (job.superseded && job.superseded->load());
                                                            });
        if (res.empty())
            res = analysisErrorJson(job.step, job.superseded && job.superseded->load() ? "SUPERSEDED" : "ANALYSIS_FAILED", job.pointId, job.channel, job.rq.kind, job.req);
        return res;
    }

    /**
     * Kivétel után a kérő a meglévő hibaválaszt kapja: elemzésnél `measurement_error` "ANALYSIS_FAILED", a
     * minimálfázisú IR-nél az üres IR (a híd szála a meglévő „nem sikerült” választ küldi). A hiba a naplóba kerül.
     */
    void failAnalysisJob(const AnalysisJob& job, const char* what) {
        try {
            std::cerr << "[WS Bridge] Elemző munkaszál: kivétel ("
                      << (job.bass ? "bass_joint" : (job.subAlign ? "sub_align" : (job.subAlignPol ? "sub_align_polarity" : job.rq.kind)))
                      << ", pont " << job.pointId << "): " << (what ? what : "ismeretlen") << "\n";
            if (!job.irOp.empty()) {
                MinPhaseIrDone d;
                d.sock = job.sock;
                d.pointId = job.pointId;
                d.channel = job.channel;
                d.op = job.irOp;
                d.name = job.irName;
                std::lock_guard<std::mutex> lk(asyncPairMtx_);
                minPhaseIrDone_.push_back(std::move(d));
                return;
            }
            std::string res = analysisErrorJson(job.step, "ANALYSIS_FAILED", job.pointId, job.channel, job.rq.kind, job.req);
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            asyncPairResults_.push_back({ job.sock, std::move(res) });
        } catch (...) {
            // Már a hibaválasz sem készült el (pl. elfogyott a memória): a szál ettől még nem állhat le
        }
    }

    /** Az elemző munkaszál: a sor kiürüléséig dolgozik; az eredmény a kérő socketjére megy (a híd szála küldi). */
    void runAnalysisWorker() {
        for (;;) {
            AnalysisJob job;
            {
                std::lock_guard<std::mutex> lk(analysisMu_);
                if (analysisQueue_.empty() || !running_) {
                    analysisQueue_.clear();
                    analysisRunning_ = false;
                    bassJointBusy_ = false;
                    subAlignBusy_ = false;
                    return;
                }
                job = std::move(analysisQueue_.front());
                analysisQueue_.erase(analysisQueue_.begin());
                runningCsd_.sock = job.sock;
                runningCsd_.pointId = job.pointId;
                runningCsd_.channel = job.channel;
                runningCsd_.superseded = job.superseded;
            }
            std::string res;
            bool ok = false;
            {
                // A jelző a válasz sorba állítása előtt áll vissza (mint eddig): a válasz után jövő kérés már futhat
                BassBusyReset busy{ this, static_cast<bool>(job.bass), static_cast<bool>(job.subAlign || job.subAlignPol) };
                try {
                    res = computeAnalysisJob(job);
                    ok = true;
                } catch (const std::exception& e) {
                    failAnalysisJob(job, e.what());
                } catch (...) {
                    failAnalysisJob(job, nullptr);
                }
            }
            if (!ok || res.empty()) continue;
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            asyncPairResults_.push_back({ job.sock, std::move(res), std::move(job.detailedIrs) });
        }
    }

    void handleRecomputeMeasurement(const json::Value& msg) {
        if (!measure_) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"analysis\",\"error\":\"NOT_IMPLEMENTED\",\"message\":\"A mikrofonos mérés ezen a gépen még nem érhető el.\"}");
            return;
        }
        aqulify::room::MeasureConfig mcfg = lastMeasureConfig_;
        parseTargetAndSmoothingIntoConfig(msg, mcfg);
        lastMeasureConfig_ = mcfg;
        std::string err;
        if (!measure_->recompute(mcfg, err)) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"analysis\",\"error\":\"" + media::jsonEscape(err) +
                     "\",\"message\":\"Nincs újraszámolható mérési pont.\"" +
                     (err == "NO_POINTS" ? measure_->saveStateJson(true) : std::string()) + "}");
        }
    }

    /**
     * N8: a törlés a lemezről is végleges, ezért csak a helyi gép vagy adminisztrátori jogú telefon kérheti; ugyanaz az
     * ellenőrzés és hibakód, mint a mérés indításánál. false: a hibaválasz már kiment.
     */
    bool measureDeleteAllowed(bool remote) {
        if (!remote || curIsAdmin()) return true;
        sendText("{\"type\":\"measurement_error\",\"step_id\":\"auth\",\"error\":\"UNAUTHORIZED\",\"message\":\"Mérést törölni csak a helyi gépről vagy adminisztrátorként lehet.\"}");
        return false;
    }

    void handleDeleteMeasurementPoint(const json::Value& msg) {
        if (!measure_) return;
        const int pointId = static_cast<int>(num(msg, "point_id", 0.0));
        aqulify::room::MeasureConfig mcfg = lastMeasureConfig_;
        parseTargetAndSmoothingIntoConfig(msg, mcfg);
        lastMeasureConfig_ = mcfg;
        std::string err;
        if (!measure_->deletePoint(pointId, mcfg, err)) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"analysis\",\"error\":\"" + media::jsonEscape(err) +
                     "\",\"message\":\"A törölni kívánt mérési pont nem található.\"}");
        }
    }

    /** M1: a mérések tárának WS-kérései (minden lemezművelet a mentőszálon fut, a híd szála nem vár lemezre). */
    void handleMeasurementArchive(const std::string& type, const json::Value& msg, bool remote) {
        using aqulify::room::ArchiveError;
        using aqulify::room::MeasurementArchive;
        const auto opOf = [&]() -> const char* {
            if (type == "measurement_archive_list") return "list";
            if (type == "measurement_archive_save") return "save";
            if (type == "measurement_archive_open") return "open";
            if (type == "measurement_archive_rename") return "rename";
            if (type == "measurement_archive_delete") return "delete";
            if (type == "measurement_archive_curve") return "curve";
            return "";
        };
        const char* op = opOf();
        const json::Value* idVal = msg.get("id");
        const std::string idStr = (idVal && idVal->type == json::Value::Type::String) ? idVal->str : std::string();

        // Törölni és átnevezni csak a helyi gépről és admin telefonról lehet (mint a measurement_delete_point)
        if ((type == "measurement_archive_rename" || type == "measurement_archive_delete") && remote && !curIsAdmin()) {
            sendText(MeasurementArchive::errorJson(op, idStr, ArchiveError::Unauthorized));
            return;
        }
        if (!measure_ || !measure_->persists()) {
            sendText(MeasurementArchive::errorJson(op, idStr, ArchiveError::Failed));
            return;
        }

        const net::socket_t sock = cur_ ? cur_->sock : net::kInvalidSocket;
        auto replyTo = [this, sock](const std::string& json) {
            if (sock == net::kInvalidSocket) return;
            std::lock_guard<std::mutex> lk(asyncPairMtx_);
            asyncPairResults_.push_back({ sock, json });
        };

        if (type == "measurement_archive_list") {
            measure_->archiveList(std::move(replyTo));
            return;
        }
        if (type == "measurement_archive_save") {
            std::string name;
            if (const json::Value* nv = msg.get("name")) {
                if (nv->type == json::Value::Type::String) name = nv->str;
                else if (nv->type != json::Value::Type::Null) {
                    sendText(MeasurementArchive::errorJson(op, "", ArchiveError::BadParams));
                    return;
                }
            }
            measure_->archiveSave(name, lastMeasureConfig_, std::move(replyTo));
            return;
        }
        if (type == "measurement_archive_open") {
            if (!idVal || idVal->type != json::Value::Type::String) {
                sendText(MeasurementArchive::errorJson(op, "", ArchiveError::BadParams));
                return;
            }
            measure_->archiveOpen(idStr, std::move(replyTo), [this](const aqulify::room::MeasureConfig& cfg) {
                std::lock_guard<std::mutex> lk(asyncPairMtx_);
                pendingMeasureCfg_ = cfg;
            });
            return;
        }
        if (type == "measurement_archive_rename") {
            const json::Value* nv = msg.get("name");
            if (!idVal || idVal->type != json::Value::Type::String || !nv || nv->type != json::Value::Type::String) {
                sendText(MeasurementArchive::errorJson(op, idStr, ArchiveError::BadParams));
                return;
            }
            measure_->archiveRename(idStr, nv->str, std::move(replyTo));
            return;
        }
        if (type == "measurement_archive_delete") {
            if (!idVal || idVal->type != json::Value::Type::String) {
                sendText(MeasurementArchive::errorJson(op, "", ArchiveError::BadParams));
                return;
            }
            measure_->archiveDelete(idStr, std::move(replyTo));
            return;
        }
        if (type == "measurement_archive_curve") {
            if (!idVal || idVal->type != json::Value::Type::String) {
                sendText(MeasurementArchive::errorJson(op, "", ArchiveError::BadParams));
                return;
            }
            const json::Value* rv = msg.get("req");
            const std::string reqStr = (rv && rv->type == json::Value::Type::String) ? rv->str : std::string();
            measure_->archiveCurve(idStr, reqStr, std::move(replyTo));
            return;
        }
    }

    void handleStartLevelCheck(const json::Value& msg, bool remote) {
        if (remote && !curIsAdmin()) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"auth\",\"error\":\"UNAUTHORIZED\",\"message\":\"A mérés csak a helyi gépről vagy adminisztrátortól indítható.\"}");
            return;
        }
        if (!measure_) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"level_check\",\"error\":\"NOT_IMPLEMENTED\",\"message\":\"A mikrofonos mérés ezen a gépen még nem érhető el.\"}");
            return;
        }
        const float levelDb = std::clamp(static_cast<float>(num(msg, "level_db", -20.0)), -60.0f, -6.0f);
        const std::string channel = msg.get("channel") ? msg.get("channel")->stringOr("both") : "both";
        const std::string inputDev = msg.get("input_device") ? msg.get("input_device")->stringOr("") : "";
        std::string err;
        if (!measure_->startLevelCheck(inputDev, levelDb, channel, err)) {
            sendText("{\"type\":\"measurement_error\",\"step_id\":\"level_check\",\"error\":\"BUSY\",\"message\":\"Már fut egy mérés vagy szintpróba.\"}");
            return;
        }
        sendText("{\"type\":\"level_check_started\"}");
    }

    /**
     * K2: telefonos mérőmikrofon küldhet-e (terv 7.5): csak Wi-Fi-s (nem soros / Bluetooth), párosított (nem a
     * helyi gép, nem első beállítás alatt) és admin vagy tulajdonos jogú telefon. Az élesítést a hub nézi.
     */
    bool remoteMicClientOk(const Client& c) const {
        return c.remote && !c.line && !c.claimPending && !c.deviceId.empty() && isClientAdmin(c);
    }

    /** K2: remote_mic_announce / remote_mic_ready / remote_mic_level a telefontól. */
    void handleRemoteMic(const std::string& type, const json::Value& msg) {
        if (!remoteMic_ || !cur_) return;
        if (!remoteMicClientOk(*cur_)) {
            sendText("{\"type\":\"remote_mic_done\",\"ok\":false,\"error\":\"unauthorized\"}");
            return;
        }
        if (type == "remote_mic_announce") {
            const std::string err = remoteMic_->announce(cur_->serial, cur_->deviceId, msg);
            if (!err.empty()) {
                sendText("{\"type\":\"remote_mic_done\",\"ok\":false,\"error\":\"" + err + "\"}");
                return;
            }
            // A felületek a frissített bemenetlistát kapják (a telefonos elemekkel)
            if (measure_) broadcast(measure_->listInputsJson());
            return;
        }
        std::string reply;
        if (type == "remote_mic_ready") reply = remoteMic_->onReady(cur_->serial, msg);
        else if (type == "remote_mic_level") reply = remoteMic_->onLevel(cur_->serial, msg);
        if (!reply.empty()) sendText(reply);
    }

    /** K2: start_mic_path_test (input_device, channel, level_db) → háttérben, az eredmény mic_path_result. */
    void handleStartMicPathTest(const json::Value& msg, bool remote) {
        const std::string inputDev = msg.get("input_device") ? msg.get("input_device")->stringOr("") : "";
        const std::string key = aqulify::room::RemoteMicHub::micKeyOf(inputDev);
        auto fail = [&](const char* reason) {
            sendText("{\"type\":\"mic_path_result\",\"mic_key\":\"" + media::jsonEscape(key) +
                     "\",\"ok\":false,\"checks\":{},\"reason\":\"" + reason + "\",\"suggest_input\":null}");
        };
        if (remote && !curIsAdmin()) { fail("unauthorized"); return; }
        if (!measure_ || !remoteMic_) { fail("not_supported"); return; }
        if (key.empty()) { fail("no_device"); return; }
        const float levelDb = std::clamp(static_cast<float>(num(msg, "level_db", -20.0)), -60.0f, -6.0f);
        const std::string channel = msg.get("channel") ? msg.get("channel")->stringOr("both") : "both";
        std::string err;
        if (!measure_->startMicPathTest(inputDev, channel, levelDb, err)) fail("busy");
    }

    /** K2: a hub telefonnak szóló üzenetei (remote_mic_prepare / stop / done) a címzett kliensnek, sorszám szerint. */
    void drainRemoteMic() {
        if (!remoteMic_) return;
        for (const auto& m : remoteMic_->takeOutbound()) {
            for (auto& c : clients_) {
                if (c->serial == m.first) { queueText(*c, m.second); break; }
            }
        }
    }

    void drainOutbox() {
        std::vector<std::string> out;
        std::vector<std::pair<uint64_t, std::string>> to;
        {
            std::lock_guard<std::mutex> lk(outboxMu_);
            if (outbox_.empty() && outboxTo_.empty()) return;
            out.swap(outbox_);
            to.swap(outboxTo_);
        }
        for (const auto& [serial, s] : to)
            for (auto& c : clients_)
                if (c->serial == serial) queueText(*c, s);
        for (const auto& s : out) broadcast(s);
    }

    void handleApplyMeasurement(const json::Value& msg) {
        if (!cb_.getParams || !cb_.setParams) return;
        std::string ch = msg.get("channel") ? msg.get("channel")->stringOr("both") : "both";
        int xoverBand = msg.get("xover_band") ? static_cast<int>(num(msg, "xover_band", -1.0)) : -1;
        float delayMs = static_cast<float>(num(msg, "delay_ms", 0.0));
        bool invert = msg.get("invert") && msg.get("invert")->b;

        auto parseMeasBands = [&](const json::Value* arr, std::vector<EqBandPod>& out) {
            if (!arr || arr->type != json::Value::Type::Array) return;
            for (const auto& item : arr->arr) {
                if (item.type == json::Value::Type::Object) {
                    EqBandPod bd{};
                    bd.type = static_cast<int32_t>(num(item, "type", 1.0));
                    bd.mode = static_cast<int32_t>(EqFilterMode::RlcBt);
                    bd.freq = static_cast<float>(num(item, "freq", 1000.0));
                    bd.gainDb = static_cast<float>(num(item, "gainDb", 0.0));
                    bd.q = static_cast<float>(num(item, "q", 1.0));
                    // U2: opcionális mode / slope / width (a finomítás refine_bands listája küldi, hogy a nem állított
                    // kézi sávok változatlanul térjenek vissza). A régi kliens nem küldi: RLC BT, x1, mint eddig.
                    if (item.get("mode"))
                        bd.mode = std::clamp(static_cast<int32_t>(num(item, "mode", 0.0)), 0, kEqFilterModeCount - 1);
                    if (item.get("slope")) bd.slope = std::clamp(static_cast<int32_t>(num(item, "slope", 0.0)), 0, 3);
                    if (item.get("width")) bd.width = std::clamp(static_cast<float>(num(item, "width", 4.0)), 0.0f, 12.0f);
                    out.push_back(bd);
                }
            }
        };

        std::vector<EqBandPod> newBands;
        parseMeasBands(msg.get("bands"), newBands);
        const json::Value* bRArr = msg.get("bands_r");
        const bool hasBandsR = (bRArr && bRArr->type == json::Value::Type::Array);
        const json::Value* spV = msg.get("split");
        const bool wantSplit = !spV || spV->b || spV->numberOr(0.0) != 0.0;
        const bool applyBothSplit = hasBandsR && wantSplit;
        std::vector<EqBandPod> newBandsR;
        if (applyBothSplit) parseMeasBands(bRArr, newBandsR);

        if (xoverBand >= 0) {
            if (!cb_.getMultiOut || !cb_.setWayEq || !cb_.multiOutStatus) {
                sendText("{\"type\":\"measurement_error\",\"error\":\"NOT_SUPPORTED\"}");
                return;
            }
            const auto mcfg = cb_.getMultiOut();
            if (xoverBand >= mcfg.numOutputs || xoverBand >= multiout::kMaxOutputs) {
                sendText("{\"type\":\"measurement_error\",\"error\":\"NOT_SUPPORTED\"}");
                return;
            }
            multiout::WayEq w{};
            w.on = true;
            w.numBands = static_cast<int32_t>(std::min<size_t>(newBands.size(), multiout::kMaxWayBands));
            for (int32_t i = 0; i < w.numBands; ++i) {
                auto bd = newBands[i];
                if (bd.type != static_cast<int32_t>(EqBandType::Bell) &&
                    bd.type != static_cast<int32_t>(EqBandType::LoShelf) &&
                    bd.type != static_cast<int32_t>(EqBandType::HiShelf)) {
                    bd.type = static_cast<int32_t>(EqBandType::Bell);
                }
                // Az utak EQ-ja RBJ harangot szólaltat meg (multi_output.hpp, eqBand), a javaslat Q-ja viszont a motor
                // fő EQ-jának (RLC BT) Q-ja: az azonos görbéhez átszámítjuk.
                if (bd.type == static_cast<int32_t>(EqBandType::Bell) &&
                    bd.mode == static_cast<int32_t>(EqFilterMode::RlcBt)) {
                    bd.q = static_cast<float>(aqulify::room::bellQEngineToRbj(std::max(0.0f, bd.q), bd.gainDb));
                }
                w.bands[i] = bd;
            }
            multiout::sanitizeWayEq(w);
            cb_.setWayEq(xoverBand, w);
            broadcast("{\"type\":\"multiout\",\"status\":" + cb_.multiOutStatus() + "}");
        } else {
            ParamData p = cb_.getParams();
            p.set(kFlagInitialized, true);
            p.set(kFlagEq, true);
            if (const json::Value* preV = msg.get("preamp_db")) {
                p.preampDb = std::clamp(static_cast<float>(preV->numberOr(0.0)), -36.0f, 12.0f);
            } else {
                // Ha a kliens nem küldött külön preamp_db-t, legalább az összegzett pozitív emelést kompenzáljuk
                // (csatornánkénti módban a két csatorna csúcsa közül a nagyobbal).
                auto peakOf = [](const std::vector<EqBandPod>& bs) {
                    float pk = 0.0f;
                    for (int i = 0; i <= 200; ++i) {
                        const float f = static_cast<float>(20.0 * std::pow(1000.0, static_cast<double>(i) / 200.0));
                        float sum = 0.0f, sumHi = 0.0f;   // 48 kHz-en és a legnagyobb mintavételen
                        for (const auto& bd : bs) {
                            // A javaslat harangja RLC BT: a motor képletével. A más módú kézi harang (a refine_bands
                            // hozhatja) Q-ja nem a motor RLC-Q-ja, arra marad a szokásos (RBJ) képlet.
                            const aqulify::room::AutoEqBand ab{ bd.type, bd.freq, bd.gainDb, bd.q };
                            const bool rbj = bd.type == static_cast<int32_t>(EqBandType::Bell) &&
                                             bd.mode != static_cast<int32_t>(EqFilterMode::RlcBt);
                            sum += rbj ? aqulify::room::evalRbjBellDb(ab, f) : aqulify::room::evalFilterDb(ab, f);
                            sumHi += rbj ? aqulify::room::evalRbjBellDb(ab, f)
                                         : aqulify::room::evalFilterDb(ab, f, aqulify::room::kAutoEqHighSampleRate);
                        }
                        pk = std::max({ pk, sum, sumHi });
                    }
                    return pk;
                };
                float maxPos = peakOf(newBands);
                if (applyBothSplit) maxPos = std::max(maxPos, peakOf(newBandsR));
                if (maxPos > 0.05f && p.preampDb > -maxPos) {
                    p.preampDb = std::clamp(-maxPos, -36.0f, 0.0f);
                }
            }
            if (ch == "left") {
                if (!p.eqSplit) {
                    // Előtte nem volt split: a korábbi közös sávok átmásolása a jobb csatornára (ne maradjon elavult)
                    p.numBandsR = std::min(p.numBands, kMaxEqBands);
                    for (uint32_t i = 0; i < p.numBandsR; ++i) p.bandsR[i] = p.bands[i];
                }
                p.eqSplit = 1;
                p.numBands = static_cast<uint32_t>(std::min<size_t>(newBands.size(), kMaxEqBands));
                for (uint32_t i = 0; i < p.numBands; ++i) p.bands[i] = newBands[i];
                p.chDelayMs[0] = std::clamp(delayMs, 0.0f, 50.0f);
                p.chInvert[0] = invert ? 1 : 0;
            } else if (ch == "right") {
                // Ha előtte nem volt split, a korábbi közös sávok már p.bands-ban (bal) vannak
                p.eqSplit = 1;
                p.numBandsR = static_cast<uint32_t>(std::min<size_t>(newBands.size(), kMaxEqBands));
                for (uint32_t i = 0; i < p.numBandsR; ++i) p.bandsR[i] = newBands[i];
                p.chDelayMs[1] = std::clamp(delayMs, 0.0f, 50.0f);
                p.chInvert[1] = invert ? 1 : 0;
            } else {
                if (applyBothSplit) {
                    p.eqSplit = 1;
                    p.numBands = static_cast<uint32_t>(std::min<size_t>(newBands.size(), kMaxEqBands));
                    for (uint32_t i = 0; i < p.numBands; ++i) p.bands[i] = newBands[i];
                    p.numBandsR = static_cast<uint32_t>(std::min<size_t>(newBandsR.size(), kMaxEqBands));
                    for (uint32_t i = 0; i < p.numBandsR; ++i) p.bandsR[i] = newBandsR[i];
                } else {
                    p.eqSplit = 0;
                    p.numBands = static_cast<uint32_t>(std::min<size_t>(newBands.size(), kMaxEqBands));
                    for (uint32_t i = 0; i < p.numBands; ++i) p.bands[i] = newBands[i];
                }
                p.chDelayMs[0] = std::clamp(delayMs, 0.0f, 50.0f);
                p.chDelayMs[1] = p.chDelayMs[0];
                p.chInvert[0] = invert ? 1 : 0;
                p.chInvert[1] = invert ? 1 : 0;
            }
            cb_.setParams(p);
        }

        sendText("{\"type\":\"measurement_applied\",\"ok\":true}");
        sendText(buildStateMessage());
    }

    void handleListAudioDevices() {
        // A valódi bemenetek (a felület az első helyre „Alapértelmezett” elemet tesz); mérés nélkül üres lista
        if (measure_) sendText(measure_->listInputsJson());
        else sendText("{\"type\":\"audio_devices\",\"inputs\":[],\"available\":false}");
    }

    std::string autoProfileConfigMessage() const {
        return "{\"type\":\"auto_profile_config\"," + autoprofile::configJson(autoProfile_).substr(1);
    }

    /** A ténylegesen szóló kimenet; a platform nélkül (pl. teszt) a kért nyelő neve. */
    autoprofile::OutputDevice currentOutput(const std::string& requested) {
        if (cb_.currentOutputDevice) return cb_.currentOutputDevice();
        autoprofile::OutputDevice d;
        d.key = requested;
        return d;
    }

    /** Bekapcsolt váltásnál kb. másodpercenként: automatikus kimenetváltás (eszköz kihúzása / visszatérése, a rendszer
     *  alapértelmezettjének váltása) is profilt tölt, akkor is, ha nincs nyitott felület. */
    void pollAutoProfile() {
        if (!autoProfile_.enabled || !cb_.currentOutputDevice) return;
        const auto now = clock::now();
        if (now - autoLastPoll_ < std::chrono::milliseconds(1000)) return;
        autoLastPoll_ = now;
        observeOutput(cb_.currentOutputDevice(), false);
    }

    /**
     * Egy kimenet-észlelés: ha a kimenet más, mint a legutóbbi, és van hozzárendelt profil, a motor maga tölti be.
     * A döntés az OutputWatch-é. manual: a felület kérte (set_output_sink).
     */
    void observeOutput(const autoprofile::OutputDevice& dev, bool manual) {
        if (!autoWatch_.observe(dev.key, manual, measure_ && measure_->busy())) return;
        if (!autoProfile_.enabled) return;
        const autoprofile::Choice c = autoprofile::chooseProfile(autoProfile_, dev);
        if (c.profile.empty()) return;
        applyAutoProfile(c.profile, dev, c.via);
    }

    bool canLoadProfile() const { return cb_.getPresets && cb_.setPresets && cb_.getParams && cb_.setParams; }

    struct ProfileLoad {
        const char* error = nullptr;   // nullptr: betöltve; "missing": nincs ilyen profil; "ir_missing": nincs meg a szűrője
        bool chain = false;            // a teljes lánc is betöltődött
        bool irMissing = false;        // betöltve, de a szűrő fájlja nélkül (csak needIr nélkül fordul elő)
    };

    /**
     * A profil betöltése a motorban, a fő láncra (a felület nélkül is): paraméterek egyetlen írással, IR-profilnál az IR, és a
     * profil-dokumentum aktív neve. A klienseket a hívó értesíti.
     * needIr: hiányzó szűrőnél semmi nem változik ("ir_missing"); különben a profil többi része betöltődik.
     */
    ProfileLoad loadProfile(const std::string& name, bool needIr) {
        ProfileLoad r;
        r.error = "missing";
        if (!cb_.getPresets || !cb_.getParams || !cb_.setParams) return r;
        const std::string doc = cb_.getPresets();
        json::Value root;
        if (doc.empty() || !json::parse(doc, root) || root.type != json::Value::Type::Object) return r;
        const json::Value* presets = root.get("presets");
        const json::Value* entry = presets ? presets->get(name) : nullptr;
        if (!entry || entry->type != json::Value::Type::Object) return r;
        ParamData p = cb_.getParams();
        const ParamData before = p;
        std::string irId;
        if (!autoprofile::applyProfile(*entry, p, irId, r.chain)) return r;
        clearCompare(p);   // aki profilt választ, azt akarja hallani: bent maradó „Eredeti” állásnál a profil nem hatna
        autoprofile::ProfileDelay delayMem = profileDelay_;
        autoprofile::settleProfileDelay(*entry, r.chain, before, p, delayMem);
        p.set(kFlagInitialized, true);
        sanitizeParams(p);
        IrData ir;
        r.irMissing = !irId.empty() && !readLibraryIr(irId, ir);
        if (r.irMissing && needIr) {
            r.error = "ir_missing";
            r.chain = false;
            return r;
        }
        profileDelay_ = delayMem;
        // Láncos profil: a lánc a számlálóból tudja, hogy lassan kell felfutnia (hallásvédelem). A változatlan újratöltés nem számít.
        if (r.chain && (std::memcmp(&p, &before, sizeof(ParamData)) != 0 || (!irId.empty() && !r.irMissing && irId != activeIrId_)))
            markProfileLoad(p);
        if (std::memcmp(&p, &before, sizeof(ParamData)) != 0) cb_.setParams(p);
        if (!irId.empty() && !r.irMissing) useLibraryIr(irId, std::move(ir));
        if (cb_.setPresets) {
            const std::string next = autoprofile::withActive(doc, name);
            if (!next.empty() && next.size() <= kBridgeMaxPresetBytes) cb_.setPresets(next);
        }
        r.error = nullptr;
        return r;
    }

    /**
     * {"type":"load_profile","name":…} -> {"type":"profile_loaded","ok":…,"name":…,"chain":…[,"error":…]} a kérőnek; siker után
     * előbb mindenki megkapja az új állapotot ("sync", a profilokkal). error: "missing", "measuring", "ir_missing"; hibánál
     * semmi nem változik. Mindig a fő láncra hat, zóna szerkesztése közben is.
     */
    void handleLoadProfile(const json::Value& msg) {
        const json::Value* n = msg.get("name");
        const std::string name = n && n->type == json::Value::Type::String ? n->str : std::string();
        ProfileLoad r;
        if (measure_ && measure_->busy()) r.error = "measuring";
        else if (name.empty() || !canLoadProfile()) r.error = "missing";
        else r = loadProfile(name, true);
        if (!r.error) {
            std::cout << "[WS Bridge] Profil betöltve: " << name << (r.chain ? " (teljes lánc)" : " (hangszín)") << "\n";
            broadcast(buildStateMessage("sync", true));
        }
        std::string s = "{\"type\":\"profile_loaded\",\"ok\":";
        s += r.error ? "false" : "true";
        s += ",\"name\":\"" + media::jsonEscape(name) + "\",\"chain\":";
        s += r.chain ? "true" : "false";
        if (r.error) s += std::string(",\"error\":\"") + r.error + "\"";
        sendText(s + "}");
    }

    /**
     * Automatikus váltás: a profil betöltése (loadProfile); utána minden kliens megkapja az új állapotot ("sync", a
     * profilokkal), és az auto_profile_switched értesítést.
     * A felület az értesítésre már nem tölt be újra, ha nála is ez az aktív profil (a "sync" után így van).
     */
    bool applyAutoProfile(const std::string& name, const autoprofile::OutputDevice& dev, const std::string& via) {
        std::string kept;
        const autoprofile::Unsaved what = keepUnsavedSound(name, kept);
        const ProfileLoad r = loadProfile(name, false);
        if (r.error) {
            std::cout << "[AutoProfile] A hozzárendelt profil nem létezik: " << name << " (kimenet: " << dev.key << ")\n";
            return false;
        }
        if (r.irMissing) std::cout << "[AutoProfile] Az IR-profil fájlja nem található: " << name << "\n";
        std::cout << "[AutoProfile] Kimenetváltás (" << (dev.desc.empty() ? dev.key : dev.desc) << ", " << via
                  << ") -> profil betöltve: " << name << "\n";
        broadcast(buildStateMessage("sync", true));
        broadcast("{\"type\":\"auto_profile_switched\",\"sink\":\"" + media::jsonEscape(dev.key) +
                  "\",\"profile\":\"" + media::jsonEscape(name) + "\"" +
                  (kept.empty() ? std::string()
                                : ",\"kept\":\"" + media::jsonEscape(kept) + "\",\"keptKind\":\"" +
                                      (what == autoprofile::Unsaved::Ir ? "ir" : "eq") + "\"") + "}");
        return true;
    }

    /**
     * Automatikus váltás előtt: ami szól, de egyik profilban sincs meg (például egy friss szobakorrekció), új profilként
     * megmarad, így a váltás és az újraindítás után is visszahozható. A felület az auto_profile_switched "kept" mezőjéből
     * tudja, és megkérdezi, maradjon-e. kept: az új profil neve; üres, ha nem volt mit megőrizni (vagy nem sikerült).
     */
    autoprofile::Unsaved keepUnsavedSound(const std::string& target, std::string& kept) {
        using autoprofile::Unsaved;
        if (!canLoadProfile()) return Unsaved::None;
        json::Value root;
        if (!json::parse(cb_.getPresets(), root) || root.type != json::Value::Type::Object) return Unsaved::None;
        const json::Value* presets = root.get("presets");
        if (!presets || !presets->get(target)) return Unsaved::None;   // nem lesz váltás
        const ParamData p = cb_.getParams();
        const IrData ir = cb_.getIr ? cb_.getIr() : IrData{};
        autoprofile::LiveIr live;
        live.id = activeIrId_;
        live.name = ir.name;
        live.sr = ir.sampleRate;
        live.ch = ir.channels();
        live.frames = ir.frames();
        const Unsaved what = autoprofile::unsavedSound(root, p, live);
        if (what == Unsaved::None) return what;
        std::string base;
        if (what == Unsaved::Ir) {
            bool wrote = false;
            live.id = cb_.loadLibraryIr && cb_.saveLibraryIr ? storeIrUnique(ir, cb_.loadLibraryIr, cb_.saveLibraryIr, wrote) : std::string();
            if (live.id.empty()) {
                std::cout << "[AutoProfile] A nem mentett szűrő nem menthető a tárba: " << ir.name << "\n";
                return Unsaved::None;
            }
            base = ir.name;
            if (base.size() > 4 && (autoprofile::lowerAscii(base.substr(base.size() - 4)) == ".wav" || autoprofile::lowerAscii(base.substr(base.size() - 4)) == ".irs"))
                base.resize(base.size() - 4);
            if (base.empty()) base = "IR";
        } else {
            const json::Value* act = root.get("active");
            base = act && !act->stringOr("").empty() ? act->stringOr("") + " – EQ" : std::string("EQ");
        }
        const std::string name = autoprofile::addEntry(root, base, autoprofile::entryFromLive(p, what, live, isoNow()));
        const std::string next = autoprofile::toJsonText(root);
        if (next.size() > kBridgeMaxPresetBytes) return Unsaved::None;
        cb_.setPresets(next);
        if (what == Unsaved::Ir) keepStoredIr(live.id);
        kept = name;
        std::cout << "[AutoProfile] A nem mentett hangzás új profilként megmaradt: " << name << "\n";
        return what;
    }

    /** A pillanatnyi idő UTC-ben, a felület Date.toISOString() alakjában. */
    static std::string isoNow() {
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &t);
#else
        gmtime_r(&t, &tm);
#endif
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S.000Z", &tm);
        return buf;
    }
};

} // namespace ee_analyzer
