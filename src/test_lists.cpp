/**
 * @file test_lists.cpp
 * @brief Lejátszási listák és a sor filmmel, a híd üzenetein át: a valódi zenetár, sor, lista- és filmtár, egy ideiglenes mappán.
 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "film_length.hpp"
#include "library_bridge.hpp"

using namespace ee_analyzer;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static json::Value J(const std::string& s) { json::Value v; json::parse(s, v); return v; }
static std::string u8(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }
static bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

/** Néma kimenet: nem kér mintát. */
struct Silent final : player::PlayerOutput {
    std::mutex m;
    bool open(uint32_t, RenderFn, std::string*) override { return true; }
    void close() override {}
    void setActive(bool) override {}
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
};

static fs::path g_dir;

static void wav(const fs::path& p) {
    const uint32_t rate = 8000, n = rate / 10 * 2;
    std::ofstream f(p, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f << "RIFF"; u32(36 + n); f << "WAVEfmt "; u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16); f << "data"; u32(n);
    f << std::string(n, '\1');
}
static void film(const fs::path& p) { std::ofstream(p, std::ios::binary) << "film"; }

/** A motor összeállítása, mint a pipewire_plugin.cpp-ben. */
struct Rig {
    library::MusicLibrary lib;
    std::string listsDoc;
    int saves = 0;
    player::VideoStore videos;
    player::FilePlayer fp{ std::unique_ptr<player::PlayerOutput>(new Silent) };
    player::PlayQueue q{ fp, [this](const std::string& id, std::string& p) { return player::VideoStore::isVideoId(id) ? videos.resolve(id, p) : lib.trackPath(id, p); } };
    player::PlaylistStore lists{ [this](const std::string& d) { listsDoc = d; ++saves; } };
    player::PlayStats stats;
    BridgeCallbacks cb;

    Rig() {
        library::attachLibrary(cb, lib, q, lists, stats, nullptr, nullptr, &videos);
        lib.setRoots({ u8(g_dir) });
        if (!lib.waitIdle(20000)) std::printf("  (a bejárás nem ért véget)\n");
    }
    ~Rig() { fp.stop(); }
    /** remote: távoli, nem rendszergazda. */
    std::string ask(const std::string& msg, bool remote = false) {
        const json::Value v = J(msg);
        return cb.queueRequest(v.get("type") ? v.get("type")->str : "", v, remote);
    }
    std::string track(const std::string& file) {
        for (const auto& t : lib.snapshot()->tracks) if (t.file == file) return t.id;
        return "?";
    }
    std::string video(const std::string& title) {
        for (const auto& v : lib.snapshot()->videos) if (v.title == title) return v.id;
        return "?";
    }
    std::string folder(const std::string& name) {
        for (const auto& f : lib.snapshot()->folders) if (f.name == name) return f.id;
        return "?";
    }
};

/** A válasz elemeinek címe, vesszővel. */
static std::string titles(const std::string& reply) {
    const json::Value v = J(reply);
    std::string s;
    if (const json::Value* a = v.get("items")) for (const auto& e : a->arr) s += (s.empty() ? "" : ",") + e.get("title")->str;
    return s;
}

static void testQueueGuest() {
    std::printf("[1] A sor filmjeinek címe: a vendég telefon nem kapja meg\n");
    Rig r;
    const std::string play = "{\"type\":\"queue_load\",\"source\":\"videos\",\"ids\":[\"" + r.video("Titkos hajnal") + "\"]}";
    const std::string own = r.ask(play);
    r.ask("{\"type\":\"queue_add\",\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 2.wav") + "\"]}");
    CHECK(titles(own) == "Titkos hajnal" && titles(r.ask("{\"type\":\"queue_get\"}")) == "Titkos hajnal,dal 2", "a saját gép látja a címet");
    bool leak = false, kept = true;
    for (const char* m : { "{\"type\":\"queue_get\"}", "{\"type\":\"queue_repeat\",\"mode\":\"off\"}", "{\"type\":\"queue_shuffle\",\"on\":false}",
                           "{\"type\":\"queue_move\",\"from\":0,\"to\":0}" }) {
        const std::string s = r.ask(m, true);
        leak = leak || has(s, "Titkos");
        kept = kept && titles(s) == "Film,dal 2" && has(s, "\"kind\":\"video\"");
    }
    CHECK(!leak, "a vendég egyik sor-válaszban sem kap filmcímet");
    CHECK(kept, "a film helye megmarad, „Film” címmel; a szám címe látszik");
    CHECK(titles(r.ask("{\"type\":\"queue_remove\",\"index\":0}", true)) == "dal 2", "sorszám szerint a jó elemet törli");
    r.ask(play);
    r.ask("{\"type\":\"queue_add\",\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 2.wav") + "\"]}");
    const std::string film = r.video("Titkos hajnal"), make = "{\"type\":\"playlist_create\",\"name\":\"Sorból\",\"source\":\"queue\"}";
    r.ask(make, true);
    CHECK(has(r.listsDoc, r.track("dal 2.wav").c_str()) && !has(r.listsDoc, film.c_str()), "a vendég a sorból csak a zenét mentheti listába, a filmet nem");
    r.ask(make);
    CHECK(has(r.listsDoc, film.c_str()), "a saját gép a filmet is");
    *r.cb.senderIsAdmin = true;
    r.ask(play);
    CHECK(titles(r.ask("{\"type\":\"queue_get\"}", true)) == "Titkos hajnal", "a rendszergazda jogú telefon látja a címet");
}

static void testNowPlaying() {
    std::printf("[1c] A „most szól” mező a vendégnek\n");
    media::Info m;
    m.available = m.video = m.playing = true;
    m.app = "Aqulify";
    m.title = "Titkos \\ \"kapcsok\" {title}";
    m.artist = "Titkos E";
    m.album = "Titkos A";
    m.duration = 100;
    const std::string s = media::hideFilm(media::toJson(m));
    const json::Value a = J(s), b = J(media::toJson(m));
    CHECK(!has(s, "Titkos") && !has(s, "kapcsok") && a.get("title")->str == "Film" && a.get("artist")->str.empty() && a.get("album")->str.empty() && a.obj.size() == b.obj.size() &&
          a.get("duration")->num == 100 && a.get("playing")->b, "film: cím nélkül, a többi mező megmarad");
    m.video = false;
    CHECK(media::hideFilm(media::toJson(m)) == media::toJson(m) && media::hideFilm("{\"available\":false}") == "{\"available\":false}", "zene és üres sáv: bájtra ugyanaz");
}

static void testAlbumToList() {
    std::printf("[1b] Album hozzáadása listához, ahogy a felület küldi (az id a lista, az album az ids-ben)\n");
    Rig r;
    std::string id, album;
    r.lists.create("Kedvencek", {}, id);
    for (const auto& a : r.lib.snapshot()->albums) if (a.title == "Vegyes") album = a.id;
    const std::string s = r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"album\",\"ids\":[\"" + album + "\"]}");
    CHECK(titles(s) == "dal 2,dal 10", "az album számai a listába kerülnek%s%s", titles(s).empty() ? ": " : "", titles(s).empty() ? s.c_str() : "");
    CHECK(has(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"album\",\"ids\":[\"anincs\"]}"), "\"empty\""), "ismeretlen album: hiba");
}

/** Egy lista tartalma a tárból, vesszővel. */
static std::string stored(Rig& r, const std::string& id) {
    player::Playlist p;
    std::string s;
    if (r.lists.get(id, p)) for (const auto& it : p.items) s += (s.empty() ? "" : ",") + it.title;
    return s;
}
static std::string idOf(const std::string& reply) { const json::Value v = J(reply); return v.get("id") ? v.get("id")->str : ""; }
static std::string errorOf(const std::string& reply) { const json::Value v = J(reply); return v.get("error") ? v.get("error")->str : ""; }
static uint64_t numOf(const std::string& reply, const char* key, const char* in = nullptr) {
    const json::Value v = J(reply);
    const json::Value* o = in ? v.get(in) : &v;
    return o && o->get(key) ? static_cast<uint64_t>(o->get(key)->num) : 0;
}

static void testFolder() {
    std::printf("[2] Mappa: almappák és filmek, fájlnév szerint\n");
    Rig r;
    const std::string mixed = r.folder("Vegyes"), only = r.folder("Csak almappa");
    const auto load = [&](const std::string& rest, bool remote = false) { return r.ask("{\"type\":\"queue_load\",\"source\":\"folder\"," + rest + "}", remote); };
    CHECK(titles(load("\"id\":\"" + mixed + "\"")) == "dal 2,dal 10" && errorOf(load("\"id\":\"" + only + "\"")) == "empty", "új mező nélkül a mai: csak a saját számok");
    CHECK(titles(load("\"id\":\"" + mixed + "\",\"films\":true")) == "dal 2,dal 3,dal 10,Titkos hajnal", "filmekkel: a számok közé, név szerint (2 < 3 < 10)");
    CHECK(titles(load("\"id\":\"" + mixed + "\",\"deep\":true")) == "dal 2,dal 10,egy,ket", "almappákkal: előbb a saját fájlok, utána „Resz 2”, „Resz 10”");
    const std::string all = "dal 2,dal 3,dal 10,Titkos hajnal,egy,masodik,ket";
    CHECK(titles(load("\"id\":\"" + mixed + "\",\"deep\":true,\"films\":true")) == all, "együtt");
    CHECK(titles(load("\"id\":\"" + only + "\",\"deep\":true,\"films\":true")) == "bent,mozi", "a csak almappákat tartalmazó mappa is indítható");
    const std::string s = load("\"id\":\"" + mixed + "\",\"deep\":true,\"films\":true,\"start\":\"" + r.video("masodik") + "\"");
    CHECK(numOf(s, "index") == 5, "a kezdő elem az almappa filmje is lehet");
    CHECK(titles(load("\"id\":\"" + mixed + "\",\"deep\":true,\"films\":true", true)) == "dal 2,dal 10,egy,ket", "a vendég a filmek nélkül kapja");
}

static void testSources() {
    std::printf("[3] Több forrás egy üzenetben; film és mappa a listában\n");
    Rig r;
    const std::string mixed = r.folder("Vegyes"), only = r.folder("Csak almappa"), two = r.folder("Resz 2");
    const std::string sources = "\"sources\":[{\"source\":\"folder\",\"id\":\"" + only + "\",\"deep\":true,\"films\":true},{\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 10.wav") +
                                "\",\"tnincs\"]},{\"source\":\"videos\",\"ids\":[\"" + r.video("Titkos hajnal") + "\"]},{\"source\":\"folder\",\"id\":\"" + two + "\"}]";
    const std::string want = "bent,mozi,dal 10,Titkos hajnal,egy";
    CHECK(titles(r.ask("{\"type\":\"queue_load\"," + sources + "}")) == want, "a sor a források sorrendjében, az ismeretlen kimarad");
    const int saves = r.saves;
    const std::string made = r.ask("{\"type\":\"playlist_create\",\"name\":\"Este\"," + sources + "}"), id = idOf(made);
    CHECK(titles(made) == want && r.saves == saves + 1, "új lista ugyanebből, egyetlen mentéssel");
    const std::string add = r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"position\":0,\"source\":\"folder\",\"from\":\"" + mixed + "\",\"films\":true}");
    CHECK(titles(add) == "dal 2,dal 3,dal 10,Titkos hajnal," + want && has(add, "\"op\":\"add\",\"count\":4"), "mappa hozzáadása a from mezővel, az elejére");
    std::string album;
    for (const auto& a : r.lib.snapshot()->albums) if (a.title == "Vegyes") album = a.id;
    const std::string old = r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"album\",\"ids\":[\"" + album + "\"]}", true);
    CHECK(numOf(old, "count", "undo") == 2, "album hozzáadása úgy, ahogy a mai felület küldi (ids)");
    CHECK(errorOf(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"folder\"}")) == "empty", "forrás nélkül a lista azonosítója nem forrás");
    const std::string before = stored(r, id);
    CHECK(errorOf(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"files\",\"paths\":[\"/x.mkv\"]}")) == "unsupported" &&
          errorOf(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"sources\":[{\"source\":\"queue\"}]}")) == "unsupported" &&
          errorOf(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"sources\":[]}")) == "empty" && stored(r, id) == before, "nem engedett és üres forrás: hiba, a lista nem változik");
    const std::string brief = r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"brief\":true,\"source\":\"videos\",\"ids\":[\"" + r.video("mozi") + "\"]}");
    CHECK(has(brief, "\"playlist_result\",\"ok\":true") && !has(brief, "\"items\"") && has(brief, "\"name\":\"Este\"") && numOf(brief, "count") == 12 && numOf(brief, "rev") > 0, "rövid válasz: név, elemszám, változatszám");

    r.ask("{\"type\":\"queue_play\",\"source\":\"url\",\"url\":\"https://pelda.hu/halozati.mkv?kulcs=TITOK\"}");
    r.ask("{\"type\":\"queue_add\",\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 2.wav") + "\"]}");
    CHECK(titles(r.ask("{\"type\":\"playlist_create\",\"name\":\"Sorbol\",\"source\":\"queue\"}")) == "dal 2" && !has(r.listsDoc, "halozati"), "a sorból mentett listába hálózati film nem kerül");
}

static void testBeside() {
    std::printf("[3b] A mappából hozzávett film a listában már rendes tétel\n");
    Rig r;
    player::QueueItem asked, extra;
    r.videos.item(r.video("dal 3"), asked);
    r.videos.item(r.video("Titkos hajnal"), extra);
    extra.beside = true;   // a kért film mappájából került a sorba
    r.q.load({ asked, extra }, 0);
    const std::string id = idOf(r.ask("{\"type\":\"playlist_create\",\"name\":\"A\",\"source\":\"queue\"}"));
    r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"queue\"}");
    player::Playlist p;
    CHECK(r.q.items()[1].beside && r.lists.get(id, p) && p.items.size() == 4 && std::none_of(p.items.begin(), p.items.end(), [](const auto& it) { return it.beside; }) && !has(r.listsDoc, "beside"),
          "létrehozáskor és hozzáadáskor sem marad rajta a jel");
    r.ask("{\"type\":\"queue_load\",\"source\":\"playlist\",\"id\":\"" + id + "\"}");
    CHECK(r.q.size() == 4 && !r.q.items()[1].beside, "a listából indítva sem: a lista végigmegy");
    r.ask("{\"type\":\"queue_play\",\"sources\":[{\"source\":\"videos\",\"ids\":[\"" + asked.id + "\"]}]}");
    CHECK(r.q.size() == 1, "több forrásként kért egyetlen film mellé nem kerül más");
    r.ask("{\"type\":\"queue_play\",\"source\":\"videos\",\"ids\":[\"" + asked.id + "\"]}");
    CHECK(r.q.size() == 2, "egyetlen film indításakor a mappája filmjei is a sorba kerülnek");
}

static void testFilmInList() {
    std::printf("[4] Film a listában: hossz, hely, hiányzó fájl, régi mentés, vendég\n");
    Rig r;
    const std::string film3 = r.video("dal 3"), id = idOf(r.ask("{\"type\":\"playlist_create\",\"name\":\"Filmek\",\"sources\":[{\"source\":\"videos\",\"ids\":[\"" + film3 +
                              "\"]},{\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 2.wav") + "\"]}]}"));
    const std::string get = "{\"type\":\"playlist_get\",\"id\":\"" + id + "\"}";
    const auto item = [&](const std::string& reply, size_t i) { const json::Value v = J(reply); return v.get("items")->arr[i]; };
    json::Value f = item(r.ask(get), 0);
    CHECK(f.get("kind") && f.get("kind")->str == "video" && f.get("available")->b && f.get("duration")->num == 0 && !f.get("position") && !item(r.ask(get), 1).get("kind"), "a film megvan, a hossza még nem ismert");
    CHECK(has(r.ask("{\"type\":\"playlist_list\"}"), "\"videos\":1,\"unknown\":1"), "a listák felsorolásában: egy film, egy ismeretlen hossz");
    r.videos.started(film3);
    r.videos.remember(film3, 300, 1200);
    f = item(r.ask(get), 0);
    CHECK(f.get("duration")->num == 1200 && f.get("position") && f.get("position")->num == 300, "a hossz és a hely a mai adat, nem a hozzáadáskori");
    CHECK(has(r.ask("{\"type\":\"playlist_list\"}"), "\"duration\":1200.100") && !has(r.ask("{\"type\":\"playlist_list\"}"), "unknown"), "a lista hossza is");
    const std::string guest = r.ask(get, true);
    CHECK(titles(guest) == "Film,dal 2" && !has(guest, "position"), "a vendég cím és hely nélkül kapja");
    CHECK(titles(r.ask("{\"type\":\"queue_play\",\"source\":\"playlist\",\"id\":\"" + id + "\"}", true)) == "dal 2" && r.q.size() == 1, "a vendég a listát a film nélkül indítja");
    CHECK(errorOf(r.ask("{\"type\":\"queue_load\",\"source\":\"playlist\",\"id\":\"" + id + "\",\"start\":\"" + film3 + "\"}", true)) == "remote" && r.q.size() == 1, "a filmtől kezdve nem indíthatja");
    CHECK(errorOf(r.ask("{\"type\":\"playlist_add\",\"id\":\"" + id + "\",\"source\":\"videos\",\"ids\":[\"" + film3 + "\"]}", true)) == "remote", "a vendég filmet nem ad listához");
    CHECK(titles(r.ask("{\"type\":\"queue_load\",\"source\":\"playlist\",\"id\":\"" + id + "\"}")) == "dal 3,dal 2" && r.q.items()[0].kind == player::QueueItem::Kind::Video, "a saját gép a filmmel együtt");

    std::error_code ec;
    fs::rename(g_dir / "Vegyes" / "dal 3.mkv", g_dir / "elrejtve.tmp", ec);
    r.lib.rescan();
    r.lib.waitIdle(20000);
    f = item(r.ask(get), 0);
    CHECK(!f.get("available")->b && f.get("title")->str == "dal 3", "a törölt film hiányzónak látszik, akkor is, ha korábban már ment");
    fs::rename(g_dir / "elrejtve.tmp", g_dir / "Vegyes" / "dal 3.mkv", ec);

    // a mentés formája: a régi dokumentum bájtra ugyanaz marad, a filmes is csak a mai mezőket viszi
    const std::string old = "{\"version\":2,\"seeded\":true,\"lists\":[{\"id\":\"p0000000000000001\",\"name\":\"Regi\",\"created\":5,\"updated\":6,\"items\":["
                            "{\"id\":\"t1\",\"title\":\"A\",\"artist\":\"B\",\"album\":\"C\",\"duration\":1.500},{\"id\":\"v_1\",\"title\":\"D\",\"artist\":\"\",\"album\":\"\",\"duration\":0.000}]}]}";
    player::PlaylistStore s;
    CHECK(s.load(old) && s.doc() == old, "a régi playlists.json változatlanul oda-vissza");
}

static void testEdit() {
    std::printf("[5] Több elem mozgatása, visszavonás, elavult nézet\n");
    Rig r;
    std::string id;
    std::vector<player::QueueItem> items;
    for (const char* n : { "a", "b", "c", "d", "e", "f" }) { player::QueueItem it; it.id = std::string("t") + n; it.title = n; items.push_back(it); }
    r.lists.create("Lista", items, id);
    const auto ask = [&](const std::string& type, const std::string& rest) { return r.ask("{\"type\":\"playlist_" + type + "\",\"id\":\"" + id + "\"" + rest + "}"); };
    const auto is = [&](const char* want) { const bool ok = stored(r, id) == want; if (!ok) std::printf("  (most: %s)\n", stored(r, id).c_str()); return ok; };
    CHECK(!has(ask("get", ""), "\"undo\""), "új listánál nincs mit visszavonni");
    ask("move", ",\"indices\":[4,1],\"before\":3");
    CHECK(is("a,c,b,e,d,f"), "két elem a listabeli sorrendjükben a beszúrási vonalhoz");
    ask("move", ",\"indices\":[0,1],\"before\":6");
    CHECK(is("b,e,d,f,a,c"), "a lista végére");
    ask("move", ",\"indices\":[5],\"before\":0");
    CHECK(is("c,b,e,d,f,a"), "az elejére");
    const std::string same = ask("move", ",\"indices\":[1,2],\"before\":2");
    CHECK(is("c,b,e,d,f,a") && numOf(same, "count", "undo") == 1, "helyben hagyva: siker, új lépés nélkül");
    CHECK(errorOf(ask("move", ",\"indices\":[1,6],\"before\":0")) == "index" && errorOf(ask("move", ",\"indices\":[1],\"before\":7")) == "index" &&
          errorOf(ask("move", ",\"indices\":[],\"before\":0")) == "index" && errorOf(ask("move", ",\"indices\":[-1],\"before\":0")) == "index" && is("c,b,e,d,f,a"), "hibás sorszám: hiba, változás nélkül");
    ask("move", ",\"from\":0,\"to\":5");
    CHECK(is("b,e,d,f,a,c"), "a régi mozgatás: a to a mozgatás utáni hely");
    ask("move", ",\"from\":4,\"to\":1");
    CHECK(is("b,a,e,d,f,c"), "a régi mozgatás visszafelé");

    const std::string gone = ask("remove", ",\"indices\":[4,0,2,2]");
    const std::string step = std::to_string(numOf(gone, "step", "undo"));
    CHECK(is("a,d,c") && has(gone, "\"op\":\"remove\",\"count\":3"), "három elem törlése");
    r.ask("{\"type\":\"playlist_rename\",\"id\":\"" + id + "\",\"name\":\"Uj nev\"}");
    const std::string back = ask("undo", ",\"step\":" + step);
    CHECK(is("b,a,e,d,f,c") && J(back).get("name")->str == "Uj nev" && has(back, "\"op\":\"move\""), "visszavonás: a (nem létező fájlú) elemek is a régi helyükre, a név marad; a válaszban az előző lépés");
    CHECK(errorOf(ask("undo", ",\"step\":" + step)) == "changed" && is("b,a,e,d,f,c"), "ugyanaz a lépés kétszer nem vonható vissza");
    for (int i = 0; i < 5; ++i) ask("undo", "");
    CHECK(is("a,b,c,d,e,f") && errorOf(ask("undo", "")) == "nothing", "visszafelé lépkedve az eredeti lista, utána nincs több");

    const std::string rev = std::to_string(numOf(ask("get", ""), "rev"));
    ask("remove", ",\"indices\":[0],\"rev\":" + rev);
    CHECK(is("b,c,d,e,f"), "friss változatszámmal törlés");
    CHECK(errorOf(ask("remove", ",\"indices\":[0],\"rev\":" + rev)) == "changed" && errorOf(ask("move", ",\"indices\":[0],\"before\":3,\"rev\":" + rev)) == "changed" &&
          errorOf(ask("add", ",\"position\":0,\"source\":\"tracks\",\"ids\":[\"" + r.track("dal 2.wav") + "\"],\"rev\":" + rev)) == "changed" && is("b,c,d,e,f"), "elavult változatszám: semmi nem változik");
    player::PlaylistStore again;
    again.load(r.listsDoc);
    player::Playlist p;
    again.get(id, p);
    CHECK(p.rev != numOf(ask("get", ""), "rev") && std::to_string(p.rev) != rev, "újraindítás után a régi változatszám nem érvényes");
    std::string smart;
    r.lists.createSmart("Okos", "{\"match\":\"all\",\"conditions\":[],\"sort\":\"title\",\"desc\":false,\"limit\":3}", smart);
    CHECK(errorOf(r.ask("{\"type\":\"playlist_move\",\"id\":\"" + smart + "\",\"indices\":[0],\"before\":1}")) == "smart" &&
          errorOf(r.ask("{\"type\":\"playlist_undo\",\"id\":\"pnincs\"}")) == "unknown", "okos lista és ismeretlen lista");

    // korlátok: legfeljebb 20 lépés; a tele lista
    for (int i = 0; i < 30; ++i) r.lists.move(id, 0, 1);
    int undone = 0;
    while (r.lists.undo(id).empty()) ++undone;
    CHECK(undone == 20, "20 lépés őrződik (%d)", undone);
    bool cut = false;
    const std::vector<player::QueueItem> many(player::PlaylistStore::kMaxItems, items[0]);
    CHECK(r.lists.add(id, many, -1, 0, &cut).empty() && cut && r.lists.add(id, items) == "full" && r.lists.undo(id).empty() && is("b,c,d,e,f"), "tele lista: ami befér, jelezve; visszavonható");
    r.lists.remove(id);
    CHECK(errorOf(ask("undo", "")) == "unknown", "törölt lista lépései is törlődnek");
}

// ---- a legkisebb fájlok, amelyekben a hossz benne van
static std::string be(uint64_t v, int n) { std::string s; for (int i = n - 1; i >= 0; --i) s += i < 8 ? static_cast<char>(v >> (8 * i) & 0xFF) : '\0'; return s; }
static std::string le(uint32_t v) { std::string s; for (int i = 0; i < 4; ++i) s += static_cast<char>(v >> (8 * i) & 0xFF); return s; }
static std::string el(uint64_t id, int idLen, const std::string& body) { return be(id, idLen) + be(0x0100000000000000ull | body.size(), 8) + body; }
static std::string mkv(double seconds, const std::string& before = "") {
    const double ticks = seconds * 1000.0;
    uint64_t bits;
    std::memcpy(&bits, &ticks, 8);
    const std::string info = el(0x1549A966, 4, el(0x2AD7B1, 3, be(1000000, 3)) + el(0x4489, 2, be(bits, 8)));
    return el(0x1A45DFA3, 4, el(0x4282, 2, "matroska")) + be(0x18538067, 4) + be(0x01FFFFFFFFFFFFFFull, 8) + before + info + el(0x1F43B675, 4, std::string(64, 'k'));   // a Segment mérete nincs megadva
}
static std::string box(const char* type, const std::string& body) { return be(body.size() + 8, 4) + type + body; }
static std::string mp4(uint32_t scale, uint64_t ticks, bool wide) {
    const std::string mvhd = wide ? be(1ull << 24, 4) + be(0, 16) + be(scale, 4) + be(ticks, 8) : be(0, 12) + be(scale, 4) + be(ticks, 4);
    return box("ftyp", "isom0000") + be(1, 4) + "mdat" + be(16 + 40, 8) + std::string(40, 'm') + box("moov", box("mvhd", mvhd + std::string(80, '\0')) + box("trak", "x"));
}
static std::string avi(uint32_t rate, uint32_t frames, uint32_t firstPart) {
    const auto chunk = [](const char* id, const std::string& b) { return id + le(static_cast<uint32_t>(b.size())) + b; };
    const std::string avih = chunk("avih", le(1000000 / rate) + le(0) + le(0) + le(0) + le(firstPart) + std::string(36, '\0'));
    const std::string strh = chunk("strh", "vidsXVID" + le(0) + le(0) + le(0) + le(1) + le(rate) + le(0) + le(frames) + std::string(20, '\0'));
    const std::string body = "AVI " + chunk("LIST", "hdrl" + avih + chunk("LIST", "strl" + strh)) + chunk("LIST", "movi" + std::string(50, 'v'));
    return "RIFF" + le(static_cast<uint32_t>(body.size())) + body;
}
static double lengthOf(const std::string& bytes) { std::istringstream in(bytes); return player::filmLength(in); }

static void testLength() {
    std::printf("[6] A film hossza a fájl fejlécéből\n");
    CHECK(std::abs(lengthOf(mkv(5400.5)) - 5400.5) < 1e-6 && std::abs(lengthOf(mkv(60, el(0xEC, 1, std::string(300, '\0')))) - 60) < 1e-6, "Matroska, üres rész után is");
    CHECK(lengthOf(mp4(600, 600 * 2592, false)) == 2592 && lengthOf(mp4(90000, 90000ull * 100000, true)) == 100000, "MP4: a képek után álló fejléc, 32 és 64 bites alak");
    CHECK(lengthOf(mp4(600, 0xFFFFFFFFull, false)) == 0 && lengthOf(mp4(0, 100, false)) == 0, "MP4: nem megadott hossz és hibás időalap: nem ismert");
    CHECK(lengthOf(avi(25, 25 * 7200, 25 * 1200)) == 7200, "AVI: 1 GB-nál nagyobb fájlnál is a teljes hossz");
    CHECK(lengthOf("film") == 0 && lengthOf(std::string(5000, 'x')) == 0 && lengthOf("") == 0, "más tartalom: nem ismert");
    // sérült fájl: minden levágás és bájtcsere után véges válasz, és soha nem negatív vagy irreális
    int bad = 0, runs = 0;
    for (const std::string& good : { mkv(100), mp4(600, 60000, false), mp4(600, 60000, true), avi(25, 2500, 2500) }) {
        for (size_t n = 0; n < good.size(); ++n, ++runs) { const double d = lengthOf(good.substr(0, n)); if (!(d >= 0 && d < 7 * 86400.0)) ++bad; }
        for (size_t n = 0; n < good.size(); ++n)
            for (const char c : { '\0', '\x01', '\x7F', '\xFF' }) { std::string s = good; s[n] = c; ++runs; const double d = lengthOf(s); if (!(d >= 0 && d < 7 * 86400.0)) ++bad; }
    }
    CHECK(bad == 0, "sérült fájl: %d változat, mind értelmes válasz", runs);
}

static bool waitUntil(const std::function<bool()>& p, int ms = 10000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!p()) {
        if (std::chrono::steady_clock::now() > end) return p();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}
static void put(const fs::path& p, const std::string& bytes) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << bytes; }

static void testFilms() {
    std::printf("[7] A filmek egyben: sorozatok, hossz, megnézve\n");
    const fs::path keep = g_dir;
    g_dir = keep.parent_path() / (keep.filename().string() + "_filmek");
    // két évad külön mappában; pontokkal írt nevek; egy mappában sorszámmal kezdődő részek; két külön film; egyedül álló rész; évszámmal különböző azonos nevű filmek
    for (const char* n : { "Koves rev/1. evad/Koves rev S01E02 Vihar.mkv", "Koves rev/1. evad/Koves rev S01E01 Kikoto.mkv", "Koves rev/Season 2/Koves rev S02E01.mkv",
                           "Hegyi.vasut.1x01.mkv", "Hegyi.vasut.1x02.mkv", "Kerti mesek/01 Alma.mkv", "Kerti mesek/02 Korte.mkv", "Kerti mesek/10 Szilva.mkv",
                           "Magas torony.mkv", "Csendes to.mkv", "Magany S01E03.mkv", "Vandor 1 2001.mkv", "Vandor 2 2008.mkv" })
        put(g_dir / n, mkv(1200));
    std::string cache;
    std::string id1;
    {
        library::MusicLibrary lib;
        lib.setCacheStorage([] { return std::string(); }, [&](const std::string& s) { cache = s; });
        player::VideoStore videos;
        videos.setLibraryLength([&](const std::string& id) { return lib.filmLength(id); });
        library::FilmLibrary films(lib, videos);
        lib.setRoots({ u8(g_dir) });
        lib.waitIdle(20000);
        CHECK(waitUntil([&] { return lib.films().size() == 13; }) && films.rev() > 0, "a hosszak a bejárás után, háttérben megjönnek");
        const auto idx = lib.snapshot();
        const library::FilmGroups g = library::groupFilms(*idx);
        std::string seen;
        for (const auto& s : g.list) {
            seen += (seen.empty() ? "" : "; ") + s.name + ":";
            for (size_t v : s.films) seen += " " + std::to_string(g.place[v].season) + "/" + std::to_string(g.place[v].episode);
        }
        const bool ok = seen == "Hegyi vasut: 1/1 1/2; Kerti mesek: 0/1 0/2 0/10; Koves rev: 1/1 1/2 2/1";
        CHECK(ok, "sorozatok, évad és rész szerint; az egyedüli rész és a külön évszámú filmek nem azok%s%s", ok ? "" : ": ", ok ? "" : seen.c_str());
        json::Value v = J(films.json(0, 1000));
        const auto item = [&](const std::string& title) { for (const auto& e : v.get("items")->arr) if (e.get("title")->str == title) return e; return json::Value{}; };
        const auto series = [&](const std::string& name) { for (const auto& e : v.get("series")->arr) if (e.get("name")->str == name) return e; return json::Value{}; };
        const json::Value first = item("Koves rev S01E01 Kikoto"), second = item("Koves rev S01E02 Vihar"), third = item("Koves rev S02E01");
        id1 = first.get("id")->str;
        CHECK(v.get("total")->num == 13 && first.get("duration")->num == 1200 && first.get("added")->num > 1.5e9 && !first.get("watched")->b && !first.get("recent") &&
              first.get("series")->str == series("Koves rev").get("id")->str && !item("Magas torony").get("series"), "egy film adatai");
        CHECK(series("Koves rev").get("next")->str == id1 && series("Koves rev").get("seasons")->arr.size() == 2 && series("Koves rev").get("count")->num == 3, "el nem kezdett sorozat: az első rész következik");
        CHECK(!has(films.json(0, 1000), ".mkv") && !has(films.json(0, 1000), u8(g_dir)), "útvonal és fájlnév nincs a válaszban");
        const json::Value page = J(films.json(10, 2));
        CHECK(page.get("items")->arr.size() == 2 && !page.get("series") && page.get("items")->arr[0].get("id")->str == v.get("items")->arr[10].get("id")->str, "lapozás");

        const uint64_t rev = films.rev();
        videos.setWatched({ id1 }, true);
        v = J(films.json(0, 1000));
        CHECK(films.rev() > rev && item("Koves rev S01E01 Kikoto").get("watched")->b && series("Koves rev").get("watched")->num == 1 && series("Koves rev").get("next")->str == second.get("id")->str, "megnézett rész után a következő jön");
        videos.setWatched({ id1, second.get("id")->str }, true);
        v = J(films.json(0, 1000));
        CHECK(series("Koves rev").get("next")->str == third.get("id")->str, "az évad végén a következő évad első része");
        videos.setWatched({ third.get("id")->str }, true);
        v = J(films.json(0, 1000));
        CHECK(!series("Koves rev").get("next") && series("Koves rev").get("watched")->num == 3, "végignézve: nincs következő");
    }
    {   // a gyorsítótárból azonnal, a fájlok újraolvasása nélkül
        library::FilmInfos infos;
        const auto idx = library::parseCache(cache, { u8(g_dir) }, &infos);
        CHECK(idx && idx->videos.size() == 13 && infos.size() == 13 && infos.begin()->second.duration == 1200, "a hosszak a gyorsítótárban is ott vannak");
        put(g_dir / "Magas torony.mkv", mkv(3000) + "tobb");
        library::MusicLibrary lib;
        lib.setCacheStorage([&] { return cache; }, [&](const std::string& s) { cache = s; });
        lib.setScanStartDelay(std::chrono::milliseconds(300));
        lib.setRoots({ u8(g_dir) });
        CHECK(lib.filmLength(id1) == 1200, "induláskor rögtön ismert");
        lib.waitIdle(20000);
        CHECK(waitUntil([&] { return lib.filmLength("v_" + media::hashId(u8(fs::weakly_canonical(g_dir) / "Magas torony.mkv"))) == 3000; }), "a megváltozott fájl hossza frissül");
    }
    {   // elakadt meghajtó: a bejárás kész, a kilépés nem vár, és nem indul mellé új olvasó
        std::atomic<int> started{ 0 };
        const auto gate = std::make_shared<std::atomic<bool>>(false);
        double leave = 0;
        {
            library::MusicLibrary lib;
            lib.setFilmReader([&started, gate](const std::string&) { ++started; while (!*gate) std::this_thread::sleep_for(std::chrono::milliseconds(5)); return 5.0; }, std::chrono::milliseconds(200));
            lib.setRoots({ u8(g_dir) });
            CHECK(lib.waitIdle(20000) && lib.snapshot()->videos.size() == 13 && waitUntil([&] { return started == 1; }), "a zenetár a filmek olvasása nélkül is kész");
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            lib.rescan();
            lib.waitIdle(20000);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            CHECK(started == 1 && lib.films().empty(), "az elakadt olvasó mellé nem indul másik");
            const auto t0 = std::chrono::steady_clock::now();
            lib.setRoots({});
            leave = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        }
        CHECK(leave < 2.0, "a leállítás nem várja meg (%.2f s)", leave);
        library::MusicLibrary quick;
        quick.setFilmReader([gate](const std::string&) { while (!*gate) std::this_thread::sleep_for(std::chrono::milliseconds(5)); return 5.0; }, std::chrono::seconds(60));
        quick.setRoots({ u8(g_dir) });
        quick.waitIdle(20000);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto t0 = std::chrono::steady_clock::now();
        quick.setRoots({});
        const double cut = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(cut < 2.0, "olvasás közben sem (%.2f s)", cut);
        *gate = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // a magukra maradt szálak a változók előtt végezzenek
    }
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    g_dir = keep;
}

static void testWatched() {
    std::printf("[8] Megnézve: magától, kézzel, mentés; lejátszás az elejétől; jogok\n");
    std::string doc;
    player::VideoStore s([&](const std::string& d) { doc = d; });
    player::QueueItem a, b;
    std::string e;
    s.add(u8(g_dir / "Vegyes" / "dal 3.mkv"), a, &e);
    s.add(u8(g_dir / "Vegyes" / "Titkos hajnal.mkv"), b, &e);
    const auto seen = [&](const std::string& id) { const auto m = s.states(); const auto it = m.find(id); return it != m.end() && it->second.watched != 0; };
    s.remember(a.id, 500, 1000);
    CHECK(!seen(a.id) && s.resumeAt(a.id) == 500, "félbehagyott film nem megnézett");
    const uint64_t rev = s.filmsRev();
    s.remember(a.id, 510, 1000);
    CHECK(s.filmsRev() == rev, "a hely mentése lejátszás közben nem jelez változást");
    s.remember(a.id, 960, 1000);
    CHECK(seen(a.id) && s.resumeAt(a.id) == 0 && s.filmsRev() > rev, "a stáblistánál megnézett lesz");
    s.finished(b.id);
    CHECK(seen(b.id), "a végigment film is");
    player::VideoStore t;
    CHECK(t.load(doc) && t.states()[a.id].watched && t.states()[b.id].watched && t.doc() == doc, "mentés és visszatöltés");
    s.remember(b.id, 300, 1000);
    s.setWatched({ a.id }, false);
    s.setWatched({ b.id, "nemfilm" }, true);
    CHECK(!seen(a.id) && seen(b.id) && s.resumeAt(b.id) == 0 && !has(doc, "nemfilm"), "kézzel ki és be; bekapcsolva a félbehagyott hely törlődik");
    s.setResume(false);
    s.setWatched({ b.id }, false);
    s.finished(b.id);
    CHECK(!seen(b.id), "kikapcsolt megjegyzésnél magától nem lesz megnézett");
    s.setResume(true);
    s.remember(a.id, 400, 1000);
    bool over = false;
    s.startOver(a.id);
    const double other = s.startAt(b.id, over), after = s.startAt(a.id, over);
    CHECK(other == 0 && after == 400 && !over, "a kérés csak a következő megnyitásra szól");
    s.startOver(a.id);
    CHECK(s.startAt(a.id, over) == 0 && over && s.resumeAt(a.id) == 400 && s.startAt(a.id, over) == 400, "elölről: egyszer hat, a megjegyzett helyet nem törli");

    Rig r;
    const auto lib = [&](const std::string& m, bool remote = false) { const json::Value v = J(m); return r.cb.libraryRequest(v.get("type")->str, v, remote); };
    const std::string film = r.video("mozi"), mark = "{\"type\":\"library_films_watched\",\"ids\":[\"" + film + "\"],\"on\":true}";
    CHECK(errorOf(lib("{\"type\":\"library_films\"}", true)) == "remote" && errorOf(lib(mark, true)) == "remote" && !has(lib("{\"type\":\"library_films\"}"), "\"watched\":true"), "a vendég nem kapja meg és nem jelölheti");
    const std::string before = r.cb.libraryStatus();
    CHECK(has(lib(mark), "\"ok\":true,\"count\":1") && has(lib("{\"type\":\"library_films\"}"), "\"watched\":true"), "a saját gép jelöli");
    CHECK(has(before, "\"films\":") && r.cb.libraryStatus() != before && !J(r.cb.libraryStatus()).obj.empty(), "az állapotüzenet számlálója jelzi a változást");
    CHECK(errorOf(lib("{\"type\":\"library_films_watched\",\"ids\":[\"v_nincs\"],\"on\":true}")) == "unknown", "ismeretlen film nem jelölhető");
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    g_dir = fs::temp_directory_path() / ("aq_listak_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    // Vegyes/{dal 2, dal 10, film 3, Titkos hajnal, Resz 2/…, Resz 10/…}, Csak almappa/Belso/…, Ures jellegu mappa nincs
    for (const char* d : { "Vegyes/Resz 2", "Vegyes/Resz 10", "Csak almappa/Belso" }) fs::create_directories(g_dir / d);
    for (const char* n : { "Vegyes/dal 2.wav", "Vegyes/dal 10.wav", "Vegyes/Resz 10/ket.wav", "Vegyes/Resz 2/egy.wav", "Csak almappa/Belso/bent.wav" }) wav(g_dir / n);
    for (const char* n : { "Vegyes/dal 3.mkv", "Vegyes/Titkos hajnal.mkv", "Vegyes/Resz 2/masodik.mp4", "Csak almappa/Belso/mozi.mkv" }) film(g_dir / n);
    testQueueGuest();
    testNowPlaying();
    testAlbumToList();
    testFolder();
    testSources();
    testBeside();
    testFilmInList();
    testEdit();
    testLength();
    testFilms();
    testWatched();
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
