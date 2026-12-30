/**
 * @file test_lists.cpp
 * @brief Lejátszási listák és a sor filmmel, a híd üzenetein át: a valódi zenetár, sor, lista- és filmtár, egy ideiglenes mappán.
 */
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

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
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
