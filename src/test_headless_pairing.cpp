/**
 * @file test_headless_pairing.cpp
 * @brief Képernyő nélküli (headless) Raspberry Pi párosítás, claim-biztonság, migráció, hangerő-őrző
 *        és aqulify-reset egység- és élő socketes tesztek.
 */

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "claim_audio.hpp"
#include "headless_reset.hpp"
#include "mdns_announcer.hpp"
#include "mdns_browser.hpp"
#include "mini_json.hpp"
#include "net_compat.hpp"
#include "pair_cli.hpp"
#include "ws_bridge.hpp"

using namespace ee_analyzer;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

// A teszthidak portjai (279xx) szándékosan a kimenő kapcsolatok ideiglenes porttartománya alatt vannak (Linux:
// 32768–60999, Windows / macOS: 49152-től): ott egy kliens socket véletlenül elfoglalhatta a portot, és a híd nem
// indult el („port foglalt”, 2026-11-30, élő tesztek, CI).

/** Egyszerű szinkron TCP kliens a 127.0.0.1:<port> végpontra. */
net::socket_t connectLoopback(int port) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == net::kInvalidSocket) return net::kInvalidSocket;
#ifdef _WIN32
    DWORD tv = 3000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    timeval tv{ 3, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
    return s;
}

bool sendAll(net::socket_t s, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const long long n = ::send(s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

/** HTTP kérés küldése és teljes válasz beolvasása. */
std::string httpRequest(int port, const std::string& rawReq) {
    net::socket_t s = connectLoopback(port);
    if (s == net::kInvalidSocket) return {};
    if (!sendAll(s, rawReq)) {
        net::closeSocket(s);
        return {};
    }
    std::string resp;
    char buf[4096];
    for (;;) {
        const long long n = ::recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
    net::closeSocket(s);
    return resp;
}

struct WsClient {
    net::socket_t sock = net::kInvalidSocket;
    paircli::FrameReader reader;
    std::string handshakeResp;

    ~WsClient() { close(); }

    bool connect(int port, const std::string& pathAndQuery) {
        close();
        sock = connectLoopback(port);
        if (sock == net::kInvalidSocket) return false;
        const std::string req = "GET " + pathAndQuery + " HTTP/1.1\r\n"
                                "Host: 127.0.0.1\r\n"
                                "Upgrade: websocket\r\n"
                                "Connection: Upgrade\r\n"
                                "Sec-WebSocket-Key: QXF1bGlmeUhlYWRsZXNzVGVzdA==\r\n"
                                "Sec-WebSocket-Version: 13\r\n\r\n";
        if (!sendAll(sock, req)) { close(); return false; }
        handshakeResp.clear();
        char buf[2048];
        while (handshakeResp.find("\r\n\r\n") == std::string::npos) {
            const long long n = ::recv(sock, buf, sizeof(buf), 0);
            if (n <= 0 || handshakeResp.size() > 8192) break;
            handshakeResp.append(buf, static_cast<size_t>(n));
        }
        if (handshakeResp.rfind("HTTP/1.1 101", 0) != 0) {
            close();
            return false;
        }
        const size_t end = handshakeResp.find("\r\n\r\n") + 4;
        if (end < handshakeResp.size()) {
            reader.push(handshakeResp.data() + end, handshakeResp.size() - end);
        }
        return true;
    }

    bool sendText(const std::string& text) {
        if (sock == net::kInvalidSocket) return false;
        const uint8_t mask[4] = { 0x37, 0xFA, 0x21, 0x3D };
        return sendAll(sock, paircli::encodeClientText(text, mask));
    }

    bool recvText(std::string& out, int timeoutMs = 2000) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        for (;;) {
            bool closed = false;
            if (reader.next(out, &closed)) return true;
            if (closed || std::chrono::steady_clock::now() >= deadline) return false;
            char buf[8192];
            const long long n = ::recv(sock, buf, sizeof(buf), 0);
            if (n > 0) reader.push(buf, static_cast<size_t>(n));
            else return false;
        }
    }

    void close() {
        if (sock != net::kInvalidSocket) {
            net::closeSocket(sock);
            sock = net::kInvalidSocket;
        }
    }
};

std::string makeTempDir(const std::string& tag) {
    auto p = std::filesystem::temp_directory_path() /
             ("aq_headless_test_" + tag + "_" + bridge_detail::randomHex(4));
    std::filesystem::create_directories(p);
    return p.string();
}

void testMdnsClaimableUpdate() {
    std::cout << "[1] mDNS claimable TXT frissítés...\n";
    MdnsAnnouncer an;
    an.start(27951, "PiTest", { "127.0.0.1" }, "0123456789abcdef", /*claimable=*/true);
    const auto p1 = an.buildPacket(120);
    std::string s1(p1.begin(), p1.end());
    check(s1.find("claimable=1") != std::string::npos, "mDNS kezdetben claimable=1");
    check(an.isClaimable(), "MdnsAnnouncer::isClaimable() igaz");

    an.setClaimable(false);
    const auto p2 = an.buildPacket(120);
    std::string s2(p2.begin(), p2.end());
    check(s2.find("claimable=0") != std::string::npos, "mDNS setClaimable(false) után claimable=0");
    check(s2.find("claimable=1") == std::string::npos, "mDNS setClaimable(false) után nincs claimable=1");

    an.setClaimable(true);
    const auto p3 = an.buildPacket(120);
    std::string s3(p3.begin(), p3.end());
    check(s3.find("claimable=1") != std::string::npos, "mDNS setClaimable(true) után újra claimable=1");
    an.stop();
}

void testVolumeGuardRaii() {
    std::cout << "[2] ClaimVolumeGuard RAII hangerő-visszaállítás...\n";
    double curLvl = 0.72;
    int curMute = 1;
    std::atomic<bool> active{ false };

    {
        claim_audio::ClaimVolumeGuard g(
            [&](double& l, int& m) { l = curLvl; m = curMute; return true; },
            [&](double l, int m) { curLvl = l; curMute = m; },
            &active, 0.45);
        check(active.load(), "claimVolumeActive igaz a felmondás alatt");
        check(curLvl > 0.44 && curLvl < 0.46 && curMute == 0, "claim alatt fix mérsékelt hangerő, némítás ki");
    }
    check(!active.load(), "claimVolumeActive hamis kilépés után");
    check(curLvl > 0.71 && curLvl < 0.73 && curMute == 1, "normál kilépésnél hangerő + némítás visszaáll");

    // Kivétel útvonalon is vissza kell állnia
    try {
        claim_audio::ClaimVolumeGuard g(
            [&](double& l, int& m) { l = curLvl; m = curMute; return true; },
            [&](double l, int m) { curLvl = l; curMute = m; },
            &active, 0.45);
        throw std::runtime_error("szimulált lejátszási hiba");
    } catch (const std::runtime_error&) {
    }
    check(!active.load(), "kivétel után claimVolumeActive hamis");
    check(curLvl > 0.71 && curLvl < 0.73 && curMute == 1, "kivétel után is visszaáll a hangerő");
}

void testBootReset() {
    std::cout << "[3] aqulify-reset (normál, hibás config út, írásvédett boot)...\n";
    const std::string dir = makeTempDir("reset");
    const std::string bootDir = dir + "/boot";
    const std::string cfgPath = dir + "/remote.json";
    std::filesystem::create_directories(bootDir);

    // 3a. Normál eset
    {
        std::ofstream f(cfgPath);
        f << "{\"enabled\":true,\"port\":47820,\"machine\":\"0123456789abcdef\","
             "\"devices\":[{\"id\":\"aaaa1111\",\"name\":\"Tel\",\"hash\":\"0123456789abcdef0123456789abcdef01234567\",\"owner\":true,\"admin\":true}]}";
    }
    {
        std::ofstream f(bootDir + "/aqulify-reset");
    }
    auto r1 = headless::applyBootReset({ bootDir }, cfgPath);
    check(r1.triggered && r1.configCleared && r1.flagRemoved && r1.error.empty(),
          "aqulify-reset sikeresen törölte a párosításokat és a jelzőfájlt");
    check(!std::filesystem::exists(bootDir + "/aqulify-reset"), "aqulify-reset fájl eltűnt");
    {
        std::ifstream f(cfgPath);
        std::string doc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        check(doc.find("\"devices\":[]") != std::string::npos, "remote.json devices tömbje üres");
        check(doc.find("\"enabled\":true") != std::string::npos, "remote.json enabled=true maradt");
        check(doc.find("0123456789abcdef") != std::string::npos, "machineId megmaradt");
    }

    // 3b. Hibás remote.json cél (könyvtár, nem fájl) -> a reset fájlnak AKKOR IS törlődnie kell!
    const std::string badCfgDir = dir + "/bad_cfg_dir";
    std::filesystem::create_directories(badCfgDir);
    {
        std::ofstream f(bootDir + "/aqulify-reset");
    }
    auto r2 = headless::applyBootReset({ bootDir }, badCfgDir);
    check(r2.triggered && !r2.configCleared && r2.flagRemoved,
          "hibás config-írásnál is törlődik az aqulify-reset fájl");
    check(!std::filesystem::exists(bootDir + "/aqulify-reset"), "aqulify-reset fájl hibás config mellett is eltűnt");

#ifndef _WIN32
    // 3c. Írásvédett boot mappa -> értelmes hibaüzenet (a választott natív nyelven)
    const std::string roBoot = dir + "/ro_boot";
    std::filesystem::create_directories(roBoot);
    {
        std::ofstream f(roBoot + "/aqulify-reset");
    }
    chmod(roBoot.c_str(), 0500);
    aq_i18n::set("en");
    auto r3 = headless::applyBootReset({ roBoot }, cfgPath);
    aq_i18n::set("hu");
    auto r3hu = headless::applyBootReset({ roBoot }, cfgPath);
    chmod(roBoot.c_str(), 0700);
    if (geteuid() != 0) {
        check(r3.triggered && !r3.flagRemoved && !r3.error.empty() &&
                  r3.error.find("permission") != std::string::npos,
              "írásvédett boot partíciónál angolul is lefordított hibaüzenetet ad");
        check(r3hu.triggered && !r3hu.flagRemoved && r3hu.error != r3.error,
              "magyar nyelven eltérő, magyar hibaüzenetet ad");
    }
#endif

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testMigrationLegacyRemoteJson() {
    std::cout << "[4] Migráció régi remote.json-ból (owner mező nélkül)...\n";
    // 4a. Van admin -> legrégebbi admin lesz owner
    {
        std::string savedDoc =
            "{\"enabled\":true,\"port\":27961,\"machine\":\"1111222233334444\",\"devices\":["
            "{\"id\":\"aa001111\",\"name\":\"RegiNemAdmin\",\"hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"created\":100,\"last\":100},"
            "{\"id\":\"bb002222\",\"name\":\"UjabbAdmin\",\"hash\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"admin\":true,\"created\":300,\"last\":300},"
            "{\"id\":\"cc003333\",\"name\":\"RegebbiAdmin\",\"hash\":\"cccccccccccccccccccccccccccccccccccccccc\",\"admin\":true,\"created\":200,\"last\":200}"
            "]}";
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        cb.loadRemote = [&] { return savedDoc; };
        cb.saveRemote = [&](const std::string& d) { savedDoc = d; return true; };
        WebSocketBridge b(27960);
        check(b.start(cb), "migrációs bridge 4a elindult");
        b.stop();

        json::Value v;
        check(json::parse(savedDoc, v), "migrált remote.json 4a érvényes");
        const auto* devs = v.get("devices");
        check(devs && devs->arr.size() == 3, "mind a 3 eszköz megmaradt");
        bool dev1Owner = false, dev2Owner = false, dev3Owner = false;
        if (devs) {
            for (const auto& e : devs->arr) {
                const std::string id = e.get("id") ? e.get("id")->stringOr("") : "";
                const bool ow = e.get("owner") && e.get("owner")->numberOr(0.0) != 0.0;
                if (id == "aa001111") dev1Owner = ow;
                if (id == "bb002222") dev2Owner = ow;
                if (id == "cc003333") dev3Owner = ow;
            }
        }
        check(!dev1Owner && !dev2Owner && dev3Owner, "migráció: a legrégebbi admin (cc003333) lett tulajdonos");
    }

    // 4b. Nincs admin -> legrégebbi eszköz lesz owner és admin
    {
        std::string savedDoc =
            "{\"enabled\":true,\"port\":27963,\"machine\":\"5555666677778888\",\"devices\":["
            "{\"id\":\"aa001111\",\"name\":\"Ujabb\",\"hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"created\":500,\"last\":500},"
            "{\"id\":\"bb002222\",\"name\":\"Legregebbi\",\"hash\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"created\":100,\"last\":100}"
            "]}";
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        cb.loadRemote = [&] { return savedDoc; };
        cb.saveRemote = [&](const std::string& d) { savedDoc = d; return true; };
        WebSocketBridge b(27962);
        check(b.start(cb), "migrációs bridge 4b elindult");
        b.stop();

        json::Value v;
        check(json::parse(savedDoc, v), "migrált remote.json 4b érvényes");
        const auto* devs = v.get("devices");
        bool dev2Owner = false, dev2Admin = false, dev1Owner = false;
        if (devs) {
            for (const auto& e : devs->arr) {
                const std::string id = e.get("id") ? e.get("id")->stringOr("") : "";
                const bool ow = e.get("owner") && e.get("owner")->numberOr(0.0) != 0.0;
                const bool ad = e.get("admin") && e.get("admin")->numberOr(0.0) != 0.0;
                if (id == "aa001111") dev1Owner = ow;
                if (id == "bb002222") { dev2Owner = ow; dev2Admin = ad; }
            }
        }
        check(!dev1Owner && dev2Owner && dev2Admin, "migráció (admin nélkül): a legrégebbi eszköz (bb002222) lett owner+admin");
    }
}

void testLiveClaimSecurityAndOwnerFlow() {
    std::cout << "[5] Élő socketes claim biztonság, zárolás, tulajdonos nélküli út és jóváhagyás...\n";
    const std::string bootDir = makeTempDir("boot_live");
    std::string remoteStore = "{\"enabled\":true,\"port\":27971,\"machine\":\"abcdef0123456789\",\"devices\":[]}";

    std::mutex codeMu;
    std::string spokenCode;
    std::string spokenLang;
    int speakCalls = 0;

    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    std::atomic<int> setCalls{ 0 };
    cb.setParams = [&](const ParamData&) { ++setCalls; };
    cb.loadRemote = [&] { return remoteStore; };
    cb.saveRemote = [&](const std::string& d) { remoteStore = d; return true; };
    cb.bootDirs = [&] { return std::vector<std::string>{ bootDir }; };
    cb.speakClaimCode = [&](const std::string& code, const std::string& lang) {
        std::lock_guard<std::mutex> lk(codeMu);
        spokenCode = code;
        spokenLang = lang;
        ++speakCalls;
        return true;
    };

    WebSocketBridge bridge(27970);
    bridge.setHeadlessMode(true);
    check(bridge.start(cb), "élő teszt bridge elindult");
    check(bridge.isClaimable(), "gazdátlan módban indul (isClaimable=true)");
    check(bridge.mdnsClaimable(), "mDNS claimable=1 gazdátlan módban");
    check(!bridge.isNoAudioFallbackActive(), "boot fájl nélkül no-audio tartalék KI");

    // 5a. Tulajdonos nélküli gépen a push-párosítás (másik telefon engedélyezése) NEM nyitható meg!
    {
        WsClient c;
        const bool ok = c.connect(27971, "/?pair=request&client=aqulify_remote&name=Tamado");
        check(!ok && c.handshakeResp.find("503") != std::string::npos &&
              c.handshakeResp.find("no-window") != std::string::npos,
              "tulajdonos nélkül pair=request 503 no-window");
    }

    // 5b. GET /claim/start -> 405, Origin fejléccel -> 403, hamis kliens -> 403
    {
        const std::string rGet = httpRequest(27971, "GET /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        check(rGet.find("405 Method Not Allowed") != std::string::npos, "GET /claim/start 405-tel elutasítva");

        const std::string rOrig = httpRequest(27971, "POST /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\nOrigin: http://evil.example\r\nContent-Length: 0\r\n\r\n");
        check(rOrig.find("403 Forbidden") != std::string::npos && rOrig.find("origin") != std::string::npos,
              "Origin fejléces POST /claim/start 403-mal elutasítva");

        const std::string rCli = httpRequest(27971, "POST /claim/start?client=other_app HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(rCli.find("403 Forbidden") != std::string::npos && rCli.find("client") != std::string::npos,
              "hamis kliens POST /claim/start 403-mal elutasítva");
    }

    // 5c. Érvényes POST /claim/start -> 200 OK, nincs benne a kód; 2. azonnali hívás -> 429 cooldown
    std::string code1;
    {
        const std::string r1 = httpRequest(27971, "POST /claim/start?client=aqulify_remote&lang=hu HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(r1.find("200 OK") != std::string::npos, "POST /claim/start 200 OK");
        check(r1.find("\"no_audio_fallback\":false") != std::string::npos, "no_audio_fallback=false boot fájl nélkül");

        for (int i = 0; i < 40; ++i) {
            { std::lock_guard<std::mutex> lk(codeMu); if (speakCalls >= 1) { code1 = spokenCode; break; } }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        check(code1.size() == 4, "4 jegyű kód generálva a hangos felmondáshoz");
        check(r1.find(code1) == std::string::npos, "a /claim/start válasza NEM tartalmazza a kódot");

        const std::string r2 = httpRequest(27971, "POST /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(r2.find("429 Too Many Requests") != std::string::npos && r2.find("cooldown") != std::string::npos,
              "30 mp-en belüli 2. POST /claim/start 429 cooldown");
    }

    // 5d. Új /claim/start (cooldown tesztben 0-ra állítva) érvényteleníti az előző kódot
    bridge.setClaimStartCooldownForTest(0);
    std::string code2;
    {
        const std::string r = httpRequest(27971, "POST /claim/start?client=aqulify_remote&lang=en HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(r.find("200 OK") != std::string::npos, "2. POST /claim/start 200 OK");
        for (int i = 0; i < 40; ++i) {
            { std::lock_guard<std::mutex> lk(codeMu); if (speakCalls >= 2) { code2 = spokenCode; break; } }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        check(code2.size() == 4, "új 4 jegyű kód generálva");
    }

    // 5e. DAC / fájl nélkül fallback=true elutasítva!
    {
        WsClient c;
        check(c.connect(27971, "/?claim=1&client=aqulify_remote&name=NoAudioTry"), "claim WS csatlakozott");
        check(c.sendText("{\"type\":\"claim_submit\",\"fallback\":true}"), "fallback=true elküldve");
        std::string msg;
        check(c.recvText(msg) && msg.find("\"ok\":false") != std::string::npos,
              "boot fájl nélkül fallback=true elutasítva (1. hiba)");
    }

    // 5f. claimPending kliens nem küldhet get_state / set_preamp parancsot
    {
        WsClient c;
        check(c.connect(27971, "/?claim=1&client=aqulify_remote&name=BypassTry"), "bypass WS csatlakozott");
        c.sendText("{\"type\":\"get_state\"}");
        std::string msg;
        check(!c.recvText(msg, 400), "claimPending kliens nem kap választ get_state-re, bontva");
    }

    // 5g. További 4 hibás kód (összesen 5 hiba) -> 10 perc globális zárolás ÉS a helyes kód is érvénytelen!
    const std::string wrongCode = (code2 == "0000") ? "9999" : "0000";
    for (int attempt = 2; attempt <= 5; ++attempt) {
        WsClient c;
        check(c.connect(27971, "/?claim=1&client=aqulify_remote&name=Brute"), "hibás próba WS csatlakozott");
        c.sendText("{\"type\":\"claim_submit\",\"code\":\"" + wrongCode + "\"}");
        std::string msg;
        const bool got = c.recvText(msg);
        if (attempt < 5) {
            check(got && msg.find("\"ok\":false") != std::string::npos && msg.find("\"locked\":false") != std::string::npos,
                  "hibás próba #" + std::to_string(attempt) + " elutasítva, még nincs zár");
        } else {
            check(got && msg.find("\"ok\":false") != std::string::npos && msg.find("\"locked\":true") != std::string::npos,
                  "5. hibás próba -> globális zárolás (locked=true)");
        }
    }
    check(bridge.isClaimLocked(), "5. hibás próba után isClaimLocked() igaz");
    {
        WsClient c;
        const bool ok = c.connect(27971, "/?claim=1&client=aqulify_remote&name=AfterLock");
        check(!ok && c.handshakeResp.find("429") != std::string::npos, "zárolás alatt /?claim=1 429");
        const std::string rLock = httpRequest(27971, "POST /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(rLock.find("429") != std::string::npos, "zárolás alatt POST /claim/start is 429");
    }

    bridge.stop();

    // 5h. Friss indítás: sikeres claim -> tulajdonos + mDNS claimable=0 + 2. telefon jóváhagyása + revoke
    {
        WebSocketBridge b2(27972);
        b2.setHeadlessMode(true);
        remoteStore = "{\"enabled\":true,\"port\":27973,\"machine\":\"abcdef0123456789\",\"devices\":[]}";
        { std::lock_guard<std::mutex> lk(codeMu); speakCalls = 0; spokenCode.clear(); }
        check(b2.start(cb), "2. élő teszt bridge elindult");
        b2.setClaimStartCooldownForTest(0);

        const std::string rStart = httpRequest(27973, "POST /claim/start?client=aqulify_remote&lang=hu HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(rStart.find("200 OK") != std::string::npos, "sikeres claimhez POST /claim/start 200 OK");
        std::string goodCode;
        for (int i = 0; i < 40; ++i) {
            { std::lock_guard<std::mutex> lk(codeMu); if (speakCalls >= 1) { goodCode = spokenCode; break; } }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        check(goodCode.size() == 4, "4 jegyű kód megvan");

        // Hitelesítés (claim) közben bontó kliens: a bontás előtt küldött üzenete nem érvényesülhet
        for (int i = 0; i < 5; ++i) {
            WsClient c;
            if (!c.connect(27973, "/?claim=1&client=aqulify_remote&name=Tamado&app=2222222222222222")) continue;
            c.sendText("{\"type\":\"set_preamp\",\"val\":-7}");
            c.close();
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
        }
        check(setCalls == 0 && b2.isClaimable(), "nem hitelesített kliens bontás előtti set_preamp üzenete nem érvényesül");

        WsClient ownerWs;
        check(ownerWs.connect(27973, "/?claim=1&client=aqulify_remote&name=TulajTel&app=1111111111111111"),
              "tulajdonos claim WS csatlakozott");
        ownerWs.sendText("{\"type\":\"claim_submit\",\"code\":\"" + goodCode + "\"}");
        std::string pairedMsg, stateMsg;
        check(ownerWs.recvText(pairedMsg) && pairedMsg.find("\"type\":\"paired\"") != std::string::npos &&
              pairedMsg.find("\"owner\":true") != std::string::npos && pairedMsg.find("\"admin\":true") != std::string::npos,
              "helyes kódra paired + owner:true + admin:true");
        check(ownerWs.recvText(stateMsg) && stateMsg.find("\"type\":\"state\"") != std::string::npos,
              "claim után state üzenet megérkezett");

        json::Value pv;
        check(json::parse(pairedMsg, pv), "paired JSON érvényes");
        const std::string ownerToken = pv.get("token") ? pv.get("token")->stringOr("") : "";
        check(ownerToken.size() == 64, "64 hex karakteres token kiadva");
        check(!b2.isClaimable(), "tulajdonos után isClaimable=false");
        check(!b2.mdnsClaimable(), "tulajdonos után mDNS claimable=0");

        // Már van tulajdonos -> új POST /claim/start 409 Conflict
        const std::string rAgain = httpRequest(27973, "POST /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(rAgain.find("409 Conflict") != std::string::npos, "tulajdonos után POST /claim/start 409");

        // Második telefon jóváhagyása a tulajdonos telefonról
        std::string secondToken, secondId;
        std::thread secondThread([&]() {
            WsClient sec;
            if (sec.connect(27973, "/?pair=request&client=aqulify_remote&name=MasodikTel&app=2222222222222222")) {
                std::string m;
                if (sec.recvText(m, 3000)) {
                    json::Value v;
                    if (json::parse(m, v) && v.get("type") && v.get("type")->stringOr("") == "paired") {
                        secondToken = v.get("token") ? v.get("token")->stringOr("") : "";
                        secondId = v.get("id") ? v.get("id")->stringOr("") : "";
                    }
                }
            }
        });

        // A tulajdonos megkapja a pair_request értesítést és jóváhagyja
        std::string reqId;
        for (int i = 0; i < 20; ++i) {
            std::string m;
            if (!ownerWs.recvText(m, 500)) break;
            json::Value v;
            if (json::parse(m, v) && v.get("type") && v.get("type")->stringOr("") == "pair_request") {
                reqId = v.get("requestId") ? v.get("requestId")->stringOr("") : "";
                break;
            }
        }
        check(!reqId.empty(), "tulajdonos megkapta a pair_request értesítést");
        ownerWs.sendText("{\"type\":\"pair_approve\",\"requestId\":\"" + reqId + "\",\"approve\":true}");
        secondThread.join();
        check(!secondToken.empty() && !secondId.empty(), "második telefon jóváhagyva, tokent kapott");

        // Tulajdonos get_remote -> eszközlista megjön, de 6 jegyű titkos kód üres
        ownerWs.sendText("{\"type\":\"get_remote\"}");
        bool gotRemoteList = false;
        for (int i = 0; i < 15; ++i) {
            std::string m;
            if (!ownerWs.recvText(m, 500)) break;
            if (m.find("\"type\":\"remote\"") != std::string::npos) {
                gotRemoteList = true;
                check(m.find("\"code\":\"\"") != std::string::npos, "távoli tulajdonos nem kap 6 jegyű kódot");
                check(m.find(secondId) != std::string::npos, "eszközlistában szerepel a második telefon");
                break;
            }
        }
        check(gotRemoteList, "tulajdonos megkapta a remote eszközlistát");

        // Tulajdonos törli a második telefont (remote_revoke)
        ownerWs.sendText("{\"type\":\"remote_revoke\",\"id\":\"" + secondId + "\"}");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        {
            WsClient secAfter;
            check(!secAfter.connect(27973, "/?token=" + secondToken), "törölt második telefon tokenje érvénytelen");
        }

        ownerWs.close();
        b2.stop();

        // Újraindítás után a tulajdonos tokenje és owner joga megmarad
        WebSocketBridge b3(27974);
        b3.setHeadlessMode(true);
        check(b3.start(cb), "újraindított bridge elindult");
        check(!b3.isClaimable(), "újraindítás után sem gazdátlan");
        {
            WsClient reconnect;
            check(reconnect.connect(27973, "/?token=" + ownerToken), "tulajdonos tokenje újraindítás után is érvényes");
            std::string m;
            check(reconnect.recvText(m) && m.find("\"type\":\"machine\"") != std::string::npos &&
                  m.find("\"owner\":true") != std::string::npos && m.find("\"admin\":true") != std::string::npos,
                  "újraindítás után machine üzenetben owner:true és admin:true");
        }
        b3.stop();
    }

    // 5i. Boot-partíciós aqulify-claim-no-audio tartalék (10 percen belül OK, 10 perc után elutasítva)
    {
        const std::string flagPath = bootDir + "/aqulify-claim-no-audio";
        { std::ofstream f(flagPath); }
        remoteStore = "{\"enabled\":true,\"port\":27975,\"machine\":\"9999888877776666\",\"devices\":[]}";

        // 10 perc után: elutasítva
        WebSocketBridge bExp(27976);
        bExp.setHeadlessMode(true);
        check(bExp.start(cb), "no-audio lejárt bridge elindult");
        bExp.setStartedAtOffsetSecondsForTest(601);
        check(!bExp.isNoAudioFallbackActive(), "10 perc után aqulify-claim-no-audio nem aktív");
        {
            WsClient c;
            check(c.connect(27975, "/?claim=1&client=aqulify_remote&name=Late"), "late claim WS");
            c.sendText("{\"type\":\"claim_submit\",\"fallback\":true}");
            std::string m;
            check(c.recvText(m) && m.find("\"ok\":false") != std::string::npos, "10 perc után fallback elutasítva");
        }
        bExp.stop();

        // 10 percen belül: elfogadva + jelzőfájl törölve
        WebSocketBridge bOk(27977);
        bOk.setHeadlessMode(true);
        check(bOk.start(cb), "no-audio aktív bridge elindult");
        check(bOk.isNoAudioFallbackActive(), "10 percen belül aqulify-claim-no-audio aktív");
        const std::string rStart = httpRequest(27975, "POST /claim/start?client=aqulify_remote HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
        check(rStart.find("200 OK") != std::string::npos && rStart.find("\"no_audio_fallback\":true") != std::string::npos,
              "no-audio POST /claim/start jelzi a tartalék módot");
        {
            WsClient c;
            check(c.connect(27975, "/?claim=1&client=aqulify_remote&name=NoAudioOwner"), "no-audio claim WS");
            c.sendText("{\"type\":\"claim_submit\",\"fallback\":true}");
            std::string m;
            check(c.recvText(m) && m.find("\"type\":\"paired\"") != std::string::npos &&
                  m.find("\"owner\":true") != std::string::npos,
                  "no-audio tartalékkal sikeres claim, owner:true");
        }
        check(!std::filesystem::exists(flagPath), "sikeres no-audio claim után az aqulify-claim-no-audio fájl törlődött");
        bOk.stop();
    }

    std::error_code ec;
    std::filesystem::remove_all(bootDir, ec);
}

/** Az első olyan üzenet, amelynek típusa want (a közbeeső állapotüzenetek átugorva); üres, ha nem jön. */
std::string recvType(WsClient& c, const std::string& want, int tries = 20) {
    for (int i = 0; i < tries; ++i) {
        std::string m;
        if (!c.recvText(m, 1000)) return {};
        if (m.find("\"type\":\"" + want + "\"") != std::string::npos) return m;
    }
    return {};
}

void testRemoteErrorLog() {
    std::cout << "[7] Fej nélküli gép naplója és hibajelentése a távirányítóról (admin igen, nem admin nem)...\n";
    std::string remoteStore = "{\"enabled\":true,\"port\":27981,\"machine\":\"0a1b2c3d4e5f6071\",\"devices\":[]}";
    std::mutex codeMu;
    std::string spokenCode;
    int speakCalls = 0;
    std::atomic<int> logCalls{ 0 }, wantedLines{ -1 };

    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteStore; };
    cb.saveRemote = [&](const std::string& d) { remoteStore = d; return true; };
    cb.speakClaimCode = [&](const std::string& code, const std::string&) {
        std::lock_guard<std::mutex> lk(codeMu);
        spokenCode = code;
        ++speakCalls;
        return true;
    };
    // Egy 400 bájtnál elvágott ékezetes sor vége (hibás UTF-8) és egy idézőjel is van benne
    cb.errorLogRead = [&](int lines, int& outLines) {
        ++logCalls;
        wantedLines = lines;
        outLines = 3;
        return std::string("első sor\n\"idézet\" sor\nvágott \xC3\n");
    };
    cb.errorReportPreview = [](const std::string&, const std::string&, const std::string&, std::string& preview, size_t& bytes,
                               bool& configured) {
        preview = "Aqulify error report\n[log: last 1 lines]\nsor\n";
        bytes = 123;
        configured = true;
    };

    WebSocketBridge bridge(27980);
    bridge.setHeadlessMode(true);
    check(bridge.start(cb), "[7] bridge elindult");
    bridge.setClaimStartCooldownForTest(0);
    httpRequest(27981, "POST /claim/start?client=aqulify_remote&lang=hu HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    std::string code;
    for (int i = 0; i < 40 && code.empty(); ++i) {
        { std::lock_guard<std::mutex> lk(codeMu); if (speakCalls >= 1) code = spokenCode; }
        if (code.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    check(code.size() == 4, "[7] párosítási kód megvan");

    WsClient owner;
    check(owner.connect(27981, "/?claim=1&client=aqulify_remote&name=Tulaj&app=3333333333333333"), "[7] tulajdonos csatlakozott");
    owner.sendText("{\"type\":\"claim_submit\",\"code\":\"" + code + "\"}");
    check(!recvType(owner, "paired").empty(), "[7] tulajdonos párosítva (admin)");

    // Admin: a napló megjön, a sortörés megmarad, a hibás UTF-8 bájt '?' lesz
    owner.sendText("{\"type\":\"error_log\",\"lines\":50}");
    const std::string logMsg = recvType(owner, "error_log");
    json::Value lv;
    check(!logMsg.empty() && json::parse(logMsg, lv), "[7] error_log válasz érvényes JSON");
    const std::string text = lv.get("text") ? lv.get("text")->stringOr("") : "";
    check(text == "első sor\n\"idézet\" sor\nvágott ?\n", "[7] a napló szövege sortörésekkel, javított UTF-8-cal érkezik");
    check(lv.get("lines") && lv.get("lines")->numberOr(0) == 3, "[7] a sorok száma a válaszban");
    check(lv.get("available") && lv.get("available")->type == json::Value::Type::Bool && lv.get("available")->b,
          "[7] available=true, ha a motor bekötötte");
    check(wantedLines.load() == 50, "[7] a kért sorszám eljut a motorig");

    // Az előnézet is sortörésekkel érkezik (eddig szóköz lett belőlük)
    owner.sendText("{\"type\":\"error_report_preview\",\"kind\":\"manual\",\"symptom\":\"noSound\"}");
    const std::string prevMsg = recvType(owner, "error_report_preview");
    json::Value pv;
    check(!prevMsg.empty() && json::parse(prevMsg, pv) && pv.get("preview") &&
              pv.get("preview")->stringOr("") == "Aqulify error report\n[log: last 1 lines]\nsor\n",
          "[7] az előnézet sortörései megmaradnak");

    // Nem admin második telefon: a tulajdonos jóváhagyja, de naplót és jelentést nem kérhet
    std::atomic<bool> secDone{ false };
    std::string secLogReply, secSendReply;
    std::thread secThread([&]() {
        WsClient sec;
        if (!sec.connect(27981, "/?pair=request&client=aqulify_remote&name=Vendeg&app=4444444444444444")) { secDone = true; return; }
        if (recvType(sec, "paired", 10).empty()) { secDone = true; return; }
        sec.sendText("{\"type\":\"error_log\"}");
        secLogReply = recvType(sec, "error");
        sec.sendText("{\"type\":\"error_report_send\",\"kind\":\"manual\",\"symptom\":\"other\"}");
        secSendReply = recvType(sec, "error");
        secDone = true;
    });
    const std::string req = recvType(owner, "pair_request");
    json::Value rv;
    const std::string reqId = (!req.empty() && json::parse(req, rv) && rv.get("requestId")) ? rv.get("requestId")->stringOr("") : "";
    check(!reqId.empty(), "[7] tulajdonos megkapta a pair_request-et");
    owner.sendText("{\"type\":\"pair_approve\",\"requestId\":\"" + reqId + "\",\"approve\":true}");
    secThread.join();
    check(secLogReply.find("\"error\":\"remote\"") != std::string::npos && secLogReply.find("\"request\":\"error_log\"") != std::string::npos,
          "[7] nem admin telefon error_log kérése elutasítva");
    check(secSendReply.find("\"request\":\"error_report_send\"") != std::string::npos,
          "[7] nem admin telefon nem küldhet hibajelentést");
    check(logCalls.load() == 1, "[7] a nem admin kérés nem olvasta a naplót");

    owner.close();
    bridge.stop();
}

void testClaimAudioWavBuild() {
    std::cout << "[6] Számjegy-hangminták (0-9) összefűzése és angol fallback...\n";
    // A forrásfa data/claim_audio mappáját keressük (a teszt build-wsl-ből vagy gyökérből is futhat)
    std::vector<std::string> roots = { "data/claim_audio", "../data/claim_audio", "../../data/claim_audio" };
    const std::string huDir = claim_audio::resolveDigitDir(roots, "hu");
    const std::string deDir = claim_audio::resolveDigitDir(roots, "de");
    check(!huDir.empty() && huDir.find("hu") != std::string::npos, "magyar számjegy-hangminták megtalálhatók");
    check(!deDir.empty() && deDir.find("en") != std::string::npos, "nem létező nyelv (de) angolra esik vissza");

    const std::string tmpDir = makeTempDir("wav");
    const std::string wavHu = tmpDir + "/out_hu.wav";
    const std::string wavFb = tmpDir + "/out_fb.wav";
    const int durHu = claim_audio::buildCodeWav("4207", "hu", roots, wavHu);
    const int durFb = claim_audio::buildCodeWav("9183", "ja", roots, wavFb);
    check(durHu >= 1500 && durHu <= 8000, "magyar 4 jegyű WAV hossza ésszerű (1.5-8 s)");
    check(durFb >= 1500 && durFb <= 8000, "angol fallback 4 jegyű WAV hossza ésszerű (1.5-8 s)");

    std::vector<int16_t> pcm;
    uint32_t sr = 0;
    check(claim_audio::readPcm16MonoWav(wavHu, pcm, sr) && sr == 16000 && !pcm.empty(),
          "generált magyar WAV érvényes 16 kHz mono PCM16");
    check(claim_audio::readPcm16MonoWav(wavFb, pcm, sr) && sr == 16000 && !pcm.empty(),
          "generált angol fallback WAV érvényes 16 kHz mono PCM16");

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

void testDesktopNotClaimable() {
    std::cout << "[8] Asztali (nem headless) mód: nincs claimable, /claim/start és ?claim=1 -> 403...\n";
    std::string remoteStore = "{\"enabled\":true,\"port\":27983,\"machine\":\"deadbeef12345678\",\"devices\":[]}";
    BridgeCallbacks cb;
    cb.loadRemote = [&]() { return remoteStore; };
    cb.saveRemote = [&](const std::string& doc) { remoteStore = doc; return true; };

    WebSocketBridge bridge(27982);   // alapértelmezett: headlessMode_ == false
    check(!bridge.headlessMode(), "[8] alapértelmezetten headlessMode=false");
    check(bridge.start(cb), "[8] asztali bridge elindult");
    check(!bridge.isClaimable(), "[8] asztali gépen isClaimable=false akkor is, ha devices üres");
    check(!bridge.mdnsClaimable(), "[8] asztali gépen mDNS claimable=0");

    const std::string rStart = httpRequest(27983, "POST /claim/start?client=aqulify_remote&lang=hu HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    check(rStart.find("403 Forbidden") != std::string::npos && rStart.find("not-headless") != std::string::npos,
          "[8] asztali gépen POST /claim/start -> 403 not-headless");

    WsClient ws;
    const bool ok = ws.connect(27983, "/?claim=1&client=aqulify_remote&name=TesztTelefon");
    check(!ok && ws.handshakeResp.find("403 Forbidden") != std::string::npos &&
          ws.handshakeResp.find("not-headless") != std::string::npos,
          "[8] asztali gépen ?claim=1 -> 403 not-headless");

    bridge.stop();
}

/** A `state` üzenet `display` objektumának kiolvasása; false, ha nem érvényes. */
bool parseDisplayState(const std::string& stateJson, bool& outPi, bool& outHasMachine, std::string& outMachine) {
    json::Value v;
    if (!json::parse(stateJson, v)) return false;
    const json::Value* d = v.get("display");
    if (!d || d->type != json::Value::Type::Object) return false;
    const json::Value* pi = d->get("pi");
    if (!pi || pi->type != json::Value::Type::Bool) return false;
    outPi = pi->b;
    const json::Value* m = d->get("pi_machine");
    outHasMachine = (m != nullptr);
    outMachine = (m && m->type == json::Value::Type::String) ? m->str : "";
    return true;
}

void testPiDisplayProtocol() {
    std::cout << "[9] Pi kis kijelző (pi_display / set_display) élő kapcsolatos motorteszt...\n";
    // Egy nem-admin párosított telefon előre felvéve (pontosan a media jogosultságát ellenőrzi)
    const std::string guestToken = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const std::string guestHash = bridge_detail::sha1Hex(guestToken);
    std::string remoteStore =
        "{\"enabled\":true,\"port\":27985,\"machine\":\"feedface12345678\",\"devices\":["
        "{\"id\":\"aa11bb22\",\"name\":\"VendegTel\",\"hash\":\"" + guestHash + "\",\"admin\":false,\"owner\":false}"
        "]}";

    std::array<ParamData, multiout::kMaxOutputs> zoneParams{};
    for (auto& zp : zoneParams) zp = transparentParams();

    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { return zoneParams[0]; };
    cb.setParams = [&](const ParamData& p) { zoneParams[0] = p; };
    cb.getZoneParams = [&](int z) { return zoneParams[static_cast<size_t>(std::clamp(z, 0, multiout::kMaxOutputs - 1))]; };
    cb.setZoneParams = [&](int z, const ParamData& p) { zoneParams[static_cast<size_t>(std::clamp(z, 0, multiout::kMaxOutputs - 1))] = p; };
    cb.loadRemote = [&] { return remoteStore; };
    cb.saveRemote = [&](const std::string& d) { remoteStore = d; return true; };

    WebSocketBridge bridge(27984);
    check(bridge.start(cb), "[9] pi_display bridge elindult");

    // 9a. Jogosultság nélküli kliensek elutasítása: távoli token nélkül (401), helyi rossz Originnel (403)
    {
        WsClient unauth;
        check(!unauth.connect(27985, "/"), "[9] token nélküli távoli kapcsolat elutasítva");
        check(unauth.handshakeResp.find("401") != std::string::npos, "[9] távoli elutasítás 401");
    }
    {
        const std::string badOrigin = httpRequest(
            27984,
            "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nOrigin: https://evil.example\r\n"
            "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: QXF1bGlmeUhlYWRsZXNzVGVzdA==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n");
        check(badOrigin.find("403") != std::string::npos, "[9] rossz Origin helyi kapcsolat 403");
    }

    // 9b. Nem-admin telefon csatlakozik: caps tartalmazza a "pi_display"-t, kezdetben pi:false, pi_machine elmarad
    WsClient phone;
    check(phone.connect(27985, "/?token=" + guestToken), "[9] nem-admin telefon csatlakozott");
    const std::string initState = recvType(phone, "state");
    check(initState.find("\"pi_display\"") != std::string::npos, "[9] state.caps tartalmazza a pi_display-t");
    bool pi = true, hasM = true;
    std::string mach;
    check(parseDisplayState(initState, pi, hasM, mach) && !pi && !hasM,
          "[9] kezdeti display: pi=false, pi_machine elmarad");

    // 9c. Pi-nézet bejelentkezése (helyi kliens) -> a telefon és a Pi is azonnal kapja
    WsClient pi1;
    check(pi1.connect(27984, "/"), "[9] Pi-1 csatlakozott");
    check(!recvType(pi1, "state").empty(), "[9] Pi-1 kezdeti state");
    pi1.sendText("{\"type\":\"set_display\",\"pi\":true,\"pi_machine\":\"reel\"}");
    const std::string phAfterJoin = recvType(phone, "state");
    const std::string pi1AfterJoin = recvType(pi1, "state");
    check(parseDisplayState(phAfterJoin, pi, hasM, mach) && pi && hasM && mach == "reel",
          "[9] telefon azonnal megkapja a Pi bejelentkezését (reel)");
    check(parseDisplayState(pi1AfterJoin, pi, hasM, mach) && pi && hasM && mach == "reel",
          "[9] Pi-1 is megkapja a friss state-et (reel)");

    // 9d. Gépváltás másik kliensről (nem-admin telefonról): csak pi_machine-t küld
    phone.sendText("{\"type\":\"set_display\",\"pi_machine\":\"tt\"}");
    const std::string pi1AfterSwitch = recvType(pi1, "state");
    const std::string phAfterSwitch = recvType(phone, "state");
    check(parseDisplayState(pi1AfterSwitch, pi, hasM, mach) && pi && mach == "tt",
          "[9] Pi-1 megkapja a telefonos gépváltást (tt)");
    check(parseDisplayState(phAfterSwitch, pi, hasM, mach) && pi && mach == "tt",
          "[9] telefon megkapja a visszajelzést (tt)");

    // 9e. Hibás / ismeretlen értékek: nincs hatás, nem omlik össze
    phone.sendText("{\"type\":\"set_display\",\"pi_machine\":\"kazetta\"}");
    phone.sendText("{\"type\":\"set_display\",\"pi_machine\":123}");
    phone.sendText("{\"type\":\"set_display\",\"pi\":\"yes\"}");
    phone.sendText("{\"type\":\"set_display\",\"pi\":false,\"pi_machine\":\"bad\"}");
    phone.sendText("{\"type\":\"get_state\"}");
    const std::string afterBad = recvType(phone, "state");
    check(parseDisplayState(afterBad, pi, hasM, mach) && pi && mach == "tt",
          "[9] hibás set_display értékeknek nincs hatása (marad pi=true, tt)");

    // 9f. Zónák szerkesztése közben is helyes a display mező
    pi1.sendText("{\"type\":\"set_edit_zone\",\"zone\":1}");
    const std::string zoneState = recvType(pi1, "state");
    check(zoneState.find("\"zone\":1") != std::string::npos &&
          parseDisplayState(zoneState, pi, hasM, mach) && pi && mach == "tt",
          "[9] zóna-szerkesztés state üzenetében is helyes a display");

    // 9g. Két Pi-nézet: a második bejelentkezése mindkettőt átállítja; az első bontásakor még pi:true,
    // a második bontásakor a motor magától pi:false-ra vált és broadcastol
    WsClient pi2;
    check(pi2.connect(27984, "/"), "[9] Pi-2 csatlakozott");
    check(!recvType(pi2, "state").empty(), "[9] Pi-2 kezdeti state");
    pi2.sendText("{\"type\":\"set_display\",\"pi\":true,\"pi_machine\":\"vu\"}");
    check(parseDisplayState(recvType(pi1, "state"), pi, hasM, mach) && pi && mach == "vu",
          "[9] két Pi-nézet: Pi-1 is vu-ra vált Pi-2 bejelentkezésére");
    check(parseDisplayState(recvType(phone, "state"), pi, hasM, mach) && pi && mach == "vu",
          "[9] két Pi-nézet: telefon is vu-t lát");

    pi1.close();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    phone.sendText("{\"type\":\"get_state\"}");
    const std::string afterPi1Gone = recvType(phone, "state");
    check(parseDisplayState(afterPi1Gone, pi, hasM, mach) && pi && mach == "vu",
          "[9] Pi-1 bontása után Pi-2 miatt még pi=true, vu");

    pi2.close();
    const std::string afterPi2Gone = recvType(phone, "state");
    check(parseDisplayState(afterPi2Gone, pi, hasM, mach) && !pi && !hasM,
          "[9] az utolsó Pi-nézet bontásakor a motor azonnal pi=false-t küld, pi_machine nélkül");

    phone.close();
    bridge.stop();
}

/** A hálózati elérés bekapcsolása indításkor: a híd szálának indulása előtt, a hívó szálán. */
void testRemoteAtStart() {
    std::cout << "[10] Hálózati elérés bekapcsolása indításkor...\n";
    using At = WebSocketBridge::RemoteAtStart;
    std::string store;
    int saves = 0;
    std::thread::id savedBy;
    BridgeCallbacks cb;
    cb.loadRemote = [&] { return store; };
    cb.saveRemote = [&](const std::string& d) { store = d; ++saves; savedBy = std::this_thread::get_id(); return true; };
    const auto prepare = [](WebSocketBridge& b, At mode, bool headless) {
        b.setHeadlessMode(headless);
        b.setRemotePortForTest(27988);
        b.setRemoteAtStart(mode);
    };
    {
        WebSocketBridge b(27987);
        prepare(b, At::OnIfNew, true);
        check(b.start(cb), "[10] első indítás: a híd elindult");
        check(b.remoteStartedAsNew() && b.isClaimable() && b.mdnsClaimable() && !b.pairingOpen(), "[10] visszatéréskor már gazdátlan, párosító kód nélkül");
        check(saves == 1 && store.find("\"enabled\":true") != std::string::npos && savedBy == std::this_thread::get_id(),
              "[10] egyszer mentve, a hívó szálán");
        const net::socket_t s = connectLoopback(27988);
        check(s != net::kInvalidSocket, "[10] a hálózati port figyel");
        net::closeSocket(s);

        // foglalt port: a sikertelen példány nem ment, és nem nyit portot
        const std::string before = store;
        store.clear();
        WebSocketBridge busy(27987);
        prepare(busy, At::OnIfNew, true);
        check(!busy.start(cb) && saves == 1 && store.empty() && !busy.remoteEnabled() && !busy.isClaimable(), "[10] foglalt port: semmi nem változik");
        store = before;
        b.stop();
    }
    {
        // a felhasználó kikapcsolta: a képernyő nélküli indítás nem írja felül
        const std::string off = "{\"enabled\":false,\"port\":27988,\"machine\":\"deadbeef12345678\",\"devices\":[]}";
        store = off;
        saves = 0;
        WebSocketBridge b(27987);
        prepare(b, At::OnIfNew, true);
        check(b.start(cb) && !b.remoteEnabled() && !b.remoteStartedAsNew() && saves == 0 && store == off, "[10] mentett beállításnál marad, ami volt");
        b.stop();
    }
    {
        // --listen lan: a mentettet is bekapcsolja, képernyős gépen párosító kóddal
        WebSocketBridge b(27987);
        prepare(b, At::On, false);
        check(b.start(cb) && b.remoteEnabled() && b.pairingOpen() && saves == 1 && savedBy == std::this_thread::get_id(), "[10] --listen lan: bekapcsol, kóddal");
        b.stop();
    }
}

} // namespace

int main() {
    net::startup();
    testMdnsClaimableUpdate();
    testVolumeGuardRaii();
    testBootReset();
    testMigrationLegacyRemoteJson();
    testLiveClaimSecurityAndOwnerFlow();
    testRemoteErrorLog();
    testClaimAudioWavBuild();
    testDesktopNotClaimable();
    testPiDisplayProtocol();
    testRemoteAtStart();
    net::cleanup();

    std::cout << "\nEredmény: " << g_pass << " OK, " << g_fail << " HIBA.\n";
    return g_fail == 0 ? 0 : 1;
}
