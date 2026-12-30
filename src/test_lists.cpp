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

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    g_dir = fs::temp_directory_path() / ("aq_listak_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    // Vegyes/{dal 2, dal 10, film 3, Titkos hajnal, Resz 2/…, Resz 10/…}, Csak almappa/Belso/…, Ures jellegu mappa nincs
    for (const char* d : { "Vegyes/Resz 2", "Vegyes/Resz 10", "Csak almappa/Belso" }) fs::create_directories(g_dir / d);
    for (const char* n : { "Vegyes/dal 2.wav", "Vegyes/dal 10.wav", "Vegyes/Resz 10/ket.wav", "Vegyes/Resz 2/egy.wav", "Csak almappa/Belso/bent.wav" }) wav(g_dir / n);
    for (const char* n : { "Vegyes/dal 3.mkv", "Vegyes/Titkos hajnal.mkv", "Vegyes/Resz 2/masodik.mp4", "Csak almappa/Belso/mozi.mkv" }) film(g_dir / n);
    testQueueGuest();
    testAlbumToList();
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
