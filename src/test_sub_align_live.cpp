/**
 * @file test_sub_align_live.cpp
 * @brief 2.1 mélynyomó-illesztés L2 (csak az A út): élő WebSocket-teszt valódi hídon és szűrős digitális hurkon.
 *
 * Ellenőrzi:
 *   - state.caps tartalmazza a "sub_align"-t, a régi kérések (pl. sum verify nélkül) válasza változatlan;
 *   - szintpróba kötelező (LEVEL_CHECK_REQUIRED), a mélyvágás (subsonicHz) mérés alatt ki, utána és megszakításkor visszaáll;
 *   - két felvétel (mains + sub 300 Hz), checkIsolation hibakódok (mains_still_playing, sub_still_playing);
 *   - környezet-változás (kimenet / mintavétel / mikrofon) -> ENV_CHANGED;
 *   - analysis_request "sub_align" (BAD_PARAMS, BUSY, kivétel -> ANALYSIS_FAILED, válaszmezők, <= 70 Hz, >= 0,3 dB javulás,
 *     cutoff_above_limit);
 *   - analysis_request "sub_align_polarity" (NO_POINTS, deg0, deg180, undecided).
 */

#include "ws_bridge.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace ee_analyzer;

namespace {

int gFail = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[HIBA] %s\n", msg);
        ++gFail;
    }
}

// --- Minimális WebSocket kliens (a test_core.cpp wsWaitFor pontosan egy keretet olvasó mintájára) ---

net::socket_t wsConnect(int port) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return net::kInvalidSocket;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
    const std::string req =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    if (::send(s, req.data(), static_cast<int>(req.size()), 0) != static_cast<int>(req.size())) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
    std::string hdr;
    char c = 0;
    while (hdr.find("\r\n\r\n") == std::string::npos && hdr.size() < 4096) {
        if (::recv(s, &c, 1, 0) != 1) { net::closeSocket(s); return net::kInvalidSocket; }
        hdr.push_back(c);
    }
    if (hdr.find("101 ") == std::string::npos) { net::closeSocket(s); return net::kInvalidSocket; }
    return s;
}

void wsSendText(net::socket_t s, const std::string& text) {
    std::vector<uint8_t> f;
    f.push_back(0x81);
    const size_t n = text.size();
    if (n < 126) {
        f.push_back(static_cast<uint8_t>(0x80 | n));
    } else if (n <= 65535) {
        f.push_back(0x80 | 126);
        f.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
        f.push_back(static_cast<uint8_t>(n & 0xFF));
    } else {
        f.push_back(0x80 | 127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
    }
    const uint8_t mask[4] = { 0x12, 0x34, 0x56, 0x78 };
    for (int i = 0; i < 4; ++i) f.push_back(mask[i]);
    for (size_t i = 0; i < n; ++i) f.push_back(static_cast<uint8_t>(text[i]) ^ mask[i & 3]);
    size_t sent = 0;
    while (sent < f.size()) {
        const int r = static_cast<int>(::send(s, reinterpret_cast<const char*>(f.data() + sent),
                                               static_cast<int>(f.size() - sent), 0));
        if (r <= 0) break;
        sent += static_cast<size_t>(r);
    }
}

std::string wsWaitFor(net::socket_t s, const std::string& needle, int ms) {
    // Várakozás select-tel: Windowson az időtúllépéssel visszatérő recv (SO_RCVTIMEO) után adat veszhet el
    using clk = std::chrono::steady_clock;
    const auto end = clk::now() + std::chrono::milliseconds(ms);
    bool closed = false;
    const auto readExact = [&](char* dst, size_t n, bool started) {
        const auto limit = started ? std::max(end, clk::now()) + std::chrono::seconds(5) : end;
        size_t done = 0;
        while (done < n) {
            fd_set rd;
            FD_ZERO(&rd);
            FD_SET(s, &rd);
            timeval tv{ 0, 100000 };
            const bool ready = ::select(static_cast<int>(s) + 1, &rd, nullptr, nullptr, &tv) > 0;
            const int r = ready ? static_cast<int>(::recv(s, dst + done, static_cast<int>(n - done), 0)) : -1;
            if (r > 0) { done += static_cast<size_t>(r); continue; }
            if (r == 0) { closed = true; return false; }
            if (clk::now() >= (done > 0 ? std::max(limit, end + std::chrono::seconds(5)) : limit)) return false;
        }
        return true;
    };
    std::string payload;
    while (!closed && clk::now() < end) {
        unsigned char h[10] = {};
        if (!readExact(reinterpret_cast<char*>(h), 2, false)) break;
        const int op = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        const size_t ext = len == 126 ? 2 : len == 127 ? 8 : 0;
        if (ext > 0) {
            if (!readExact(reinterpret_cast<char*>(h), ext, true)) break;
            len = 0;
            for (size_t i = 0; i < ext; ++i) len = (len << 8) | h[i];
        }
        if (len > (64u << 20)) break;
        payload.resize(static_cast<size_t>(len));
        if (len > 0 && !readExact(payload.data(), payload.size(), true)) break;
        if (op == 1 && payload.find(needle) != std::string::npos) return payload;
    }
    return "";
}

bool waitMeasureIdle(net::socket_t s, int timeoutMs = 15000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= end) return false;
        const int remMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - now).count());
        wsSendText(s, R"({"type":"measurement_delete_point","point_id":-1})");
        const std::string r = wsWaitFor(s, "\"measurement_error\"", std::max(remMs, 100));
        if (r.find("\"NOT_FOUND\"") != std::string::npos) return true;
        if (r.empty()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

// --- 2. rendű Butterworth biquad az akusztikus hurok szimulációjához ---

struct Biquad2 {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    void setHp(double fc, double sr, double q = 0.70710678118654752) {
        const double w0 = 2.0 * M_PI * fc / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 + cw) * 0.5) / a0;
        b1 = (-(1.0 + cw)) / a0;
        b2 = ((1.0 + cw) * 0.5) / a0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha) / a0;
        z1 = z2 = 0.0;
    }

    void setLp(double fc, double sr, double q = 0.70710678118654752) {
        const double w0 = 2.0 * M_PI * fc / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 - cw) * 0.5) / a0;
        b1 = (1.0 - cw) / a0;
        b2 = ((1.0 - cw) * 0.5) / a0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha) / a0;
        z1 = z2 = 0.0;
    }

    double step(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

/**
 * Számított 2.1 akusztikus hurok a 48 kHz-es WAV fájl lejátszásához:
 *   - Hangfalak: 62 Hz-es 2. rendű Butterworth HPF (f0 = 62 / 0,78615 ≈ 78,87 Hz -> −6 dB pontosan 62 Hz)
 *   - Mélynyomó: 16 Hz HPF + 160 Hz LPF, +3 dB (1,4125×), opcionális polaritásfordítás
 */
struct AcousticLoop21 {
    std::mutex mu;
    double mainsGain = 1.0;     // 0.0: elnémított hangfalak
    double subGain = 0.0;       // 0.0: kikapcsolt mélynyomó; 1.4125: +3 dB-es szub
    double subPolarity = 1.0;   // +1.0 vagy -1.0
    double subLpHz = 160.0;
    std::vector<float> rec;
    std::chrono::steady_clock::time_point recStart{};
    bool playing = false;
    std::chrono::steady_clock::time_point playStart{};
    std::vector<float> played;
    float lastPeak = 0.0f;

    void startRec() {
        std::lock_guard<std::mutex> lk(mu);
        rec.clear();
        played.clear();
        playing = false;
        lastPeak = 0.0f;
        recStart = std::chrono::steady_clock::now();
    }

    bool play(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.seekg(44, std::ios::beg);
        std::vector<float> st;
        float buf[4096];
        while (f.read(reinterpret_cast<char*>(buf), sizeof(buf)) || f.gcount() > 0) {
            const size_t n = static_cast<size_t>(f.gcount()) / sizeof(float);
            st.insert(st.end(), buf, buf + n);
        }
        const size_t frames = st.size() / 2;

        double mg, sg, sp, slp;
        {
            std::lock_guard<std::mutex> lk(mu);
            mg = mainsGain;
            sg = subGain;
            sp = subPolarity;
            slp = subLpHz;
        }

        // 2. rendű szűrők a két útra (48 kHz)
        Biquad2 hpL, hpR, subHp, subLp;
        hpL.setHp(62.0 / 0.78615, 48000.0);
        hpR.setHp(62.0 / 0.78615, 48000.0);
        subHp.setHp(16.0, 48000.0);
        subLp.setLp(slp, 48000.0);

        std::vector<float> mono(frames, 0.0f);
        for (size_t i = 0; i < frames; ++i) {
            const double l = st[i * 2];
            const double r = st[i * 2 + 1];
            const double satOut = mg * (hpL.step(l) + hpR.step(r));
            const double subIn = l + r;
            const double subOut = sp * sg * subLp.step(subHp.step(subIn));
            mono[i] = static_cast<float>(satOut + subOut);
        }

        std::lock_guard<std::mutex> lk(mu);
        played = std::move(mono);
        playing = true;
        playStart = std::chrono::steady_clock::now();
        return true;
    }

    size_t framesNowLocked() const {
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - recStart).count();
        return static_cast<size_t>(std::max(0.0, s * 48000.0));
    }

    std::vector<float> buildRecLocked(size_t totalFrames) const {
        std::vector<float> out(totalFrames, 0.0f);
        // Nagyon halk determinisztikus háttérzaj (−85 dBFS), hogy az SNR reális (> 40 dB) legyen
        uint32_t seed = 1234567u;
        for (size_t i = 0; i < totalFrames; ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float n = (static_cast<float>(seed >> 8) * (1.0f / 16777216.0f) - 0.5f) * 1.1e-4f;
            out[i] = n;
        }
        if (playing && !played.empty()) {
            const double offSec = std::chrono::duration<double>(playStart - recStart).count();
            const size_t off = static_cast<size_t>(std::max(0.0, offSec * 48000.0));
            for (size_t i = 0; i < played.size() && off + i < totalFrames; ++i) {
                out[off + i] += played[i];
            }
        }
        return out;
    }
};

class LoopMic21 : public aqulify::room::MicCapture {
public:
    explicit LoopMic21(AcousticLoop21& loop) : loop_(loop) {}
    std::vector<aqulify::room::InputDevice> listInputs(bool) override {
        return { { "default", "Teszt mikrofon", true, false }, { "mic2", "Masik mikrofon", false, false } };
    }
    bool start(const std::string&, uint32_t, double, std::string&) override {
        loop_.startRec();
        run_ = true;
        return true;
    }
    std::vector<float> stop() override {
        run_ = false;
        std::lock_guard<std::mutex> lk(loop_.mu);
        return loop_.buildRecLocked(loop_.framesNowLocked());
    }
    std::vector<float> snapshot(size_t from, size_t count) const override {
        std::lock_guard<std::mutex> lk(loop_.mu);
        const size_t tot = loop_.framesNowLocked();
        if (from + count > tot) return {};
        auto all = loop_.buildRecLocked(from + count);
        return std::vector<float>(all.begin() + static_cast<std::ptrdiff_t>(from), all.end());
    }
    bool running() const override { return run_; }
    float takePeak() override {
        std::lock_guard<std::mutex> lk(loop_.mu);
        if (!loop_.playing || loop_.played.empty()) return 1e-4f;
        const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - loop_.playStart).count();
        const size_t idx = static_cast<size_t>(std::max(0.0, el * 48000.0));
        float pk = 1e-4f;
        for (size_t i = idx > 2400 ? idx - 2400 : 0; i < idx && i < loop_.played.size(); ++i) {
            pk = std::max(pk, std::fabs(loop_.played[i]));
        }
        return pk;
    }
    size_t recordedFrames() const override {
        std::lock_guard<std::mutex> lk(loop_.mu);
        return loop_.framesNowLocked();
    }
private:
    AcousticLoop21& loop_;
    std::atomic<bool> run_{ false };
};

} // namespace

int main() {
    std::printf("=== test_sub_align_live: 2.1 melynyomo-illesztes L2 (A ut) elo WS-teszt ===\n");

    std::mutex mu;
    ParamData user{};
    user.subsonicHz = 45;
    user.preampDb = -2.0f;
    ParamData live = user;
    std::vector<int> subsonicAtPlay;
    std::string curOutput = "DAC-1";
    double curRate = 48000.0;

    aqulify::room::ParamGate gate(mu, user, [&](const ParamData& p) {
        std::lock_guard<std::mutex> lk(mu);
        live = p;
    });

    AcousticLoop21 loop;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [&] { std::lock_guard<std::mutex> lk(mu); return curRate; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return user; };
    cb.setParams = [&](const ParamData& p) { gate.update([&](ParamData& u) { u = p; }); };
    cb.setMeasureMode = [&](aqulify::room::MeasureBypass m) { gate.setMode(m); };
    cb.currentOutputDevice = [&] {
        std::lock_guard<std::mutex> lk(mu);
        ee_analyzer::autoprofile::OutputDevice d;
        d.desc = curOutput;
        return d;
    };
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMic21(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) {
        {
            std::lock_guard<std::mutex> lk(mu);
            subsonicAtPlay.push_back(live.subsonicHz);
        }
        return loop.play(path);
    };
    cb.playerStop = [] {};

    constexpr int kPort = 28941;
    WebSocketBridge bridge(kPort);
    const bool started = bridge.start(cb);
    check(started, "L2.0: WebSocketBridge elindult");
    if (!started) return 1;

    net::socket_t s = wsConnect(kPort);
    check(s != net::kInvalidSocket, "L2.0: WS kliens csatlakozott");
    if (s == net::kInvalidSocket) { bridge.stop(); return 1; }

    // 1. state.caps tartalmazza a "sub_align"-t
    const std::string st = wsWaitFor(s, "\"modules\"", 3000);
    check(st.find("\"sub_align\"") != std::string::npos, "L2.1: state.caps tartalmazza a sub_align-t");

    // 2. Régi kérés változatlan: channel:"sum" verify nélkül és sub_role nélkül -> BAD_PARAMS
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","duration":0.5,"level_db":-20})");
    const std::string eOld = wsWaitFor(s, "\"measurement_error\"", 2000);
    check(eOld.find("\"BAD_PARAMS\"") != std::string::npos, "L2.2: regi sum verify nelkul tovabbra is BAD_PARAMS");

    // 3. Szintpróba kötelező (LEVEL_CHECK_REQUIRED)
    wsSendText(s, R"({"type":"start_measurement","channel":"both","sub_role":"mains","duration":0.5,"level_db":-20})");
    const std::string eLvl = wsWaitFor(s, "\"measurement_error\"", 2000);
    check(eLvl.find("\"LEVEL_CHECK_REQUIRED\"") != std::string::npos, "L2.3: szintproba nelkul LEVEL_CHECK_REQUIRED");

    // 4. Szintpróba futtatása (subsonicHz alatta 0, utána 45)
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 1.0;
        loop.subGain = 0.0;
    }
    wsSendText(s, R"({"type":"start_level_check","channel":"both","level_db":-20})");
    const std::string ml = wsWaitFor(s, "\"mic_level\"", 6000);
    check(!ml.empty(), "L2.4: szintproba mic_level erkezett");
    wsSendText(s, R"({"type":"stop_measurement"})");
    check(!wsWaitFor(s, "\"measurement_stopped\"", 3000).empty(), "L2.4: szintproba leallitva");
    check(waitMeasureIdle(s), "L2.4: szintproba munkaszal leallt");
    {
        std::lock_guard<std::mutex> lk(mu);
        check(!subsonicAtPlay.empty() && subsonicAtPlay.back() == 0, "L2.4: melyvagas szintproba alatt ki (0 Hz)");
        check(live.subsonicHz == 45 && user.subsonicHz == 45, "L2.4: melyvagas szintproba utan visszaallt (45 Hz)");
    }

    // 5. Megszakítás közbeni védelem: mains indítás -> stop_measurement -> subsonicHz visszaáll 45-re
    wsSendText(s, R"({"type":"start_measurement","channel":"both","sub_role":"mains","duration":1.0,"level_db":-20})");
    check(!wsWaitFor(s, "\"measurement_started\"", 2000).empty(), "L2.5: mains inditas megszakitashoz");
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    wsSendText(s, R"({"type":"stop_measurement"})");
    check(!wsWaitFor(s, "\"measurement_stopped\"", 3000).empty(), "L2.5: megszakitas -> measurement_stopped");
    check(waitMeasureIdle(s), "L2.5: megszakitas utan idle");
    {
        std::lock_guard<std::mutex> lk(mu);
        check(live.subsonicHz == 45 && user.subsonicHz == 45, "L2.5: megszakitas utan melyvagas visszaallt (45 Hz)");
    }

    // 6. Ottfelejtett mélynyomó (sub_still_playing): mains alatt a szub is szól, majd sub mérés
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 1.0;
        loop.subGain = 1.4125;   // +3 dB-es szub ottfelejtve a mains mérésben!
        loop.subPolarity = 1.0;
        loop.subLpHz = 160.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"both","sub_role":"mains","duration":0.8,"level_db":-20})");
    const std::string mForgot = wsWaitFor(s, "\"sub_align_measured\"", 25000);
    check(mForgot.find("\"role\":\"mains\"") != std::string::npos, "L2.6: mains (ottfelejtett szubbal) lefutott");
    check(waitMeasureIdle(s), "L2.6: mains idle");

    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 0.0;    // hangfalak elnémítva
        loop.subGain = 1.4125;   // szub szól
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","duration":0.8,"level_db":-20})");
    const std::string eSubStill = wsWaitFor(s, "\"measurement_error\"", 25000);
    check(eSubStill.find("\"sub_still_playing\"") != std::string::npos,
          "L2.6: ottfelejtett melynyomo -> sub_still_playing");
    check(waitMeasureIdle(s), "L2.6: sub hiba utan idle");

    // 7. Tiszta (a) hangfal-mérés (csak a 62 Hz-es hangfalak szólnak)
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 1.0;
        loop.subGain = 0.0;
    }
    const size_t playBefore = subsonicAtPlay.size();
    wsSendText(s, R"({"type":"start_measurement","channel":"both","sub_role":"mains","duration":0.8,"level_db":-20})");
    const std::string mMains = wsWaitFor(s, "\"sub_align_measured\"", 25000);
    check(mMains.find("\"role\":\"mains\"") != std::string::npos, "L2.7: tiszta mains lefutott");
    check(waitMeasureIdle(s), "L2.7: mains idle");
    {
        std::lock_guard<std::mutex> lk(mu);
        check(subsonicAtPlay.size() > playBefore && subsonicAtPlay.back() == 0, "L2.7: mains meres alatt melyvagas ki (0)");
        check(live.subsonicHz == 45 && user.subsonicHz == 45, "L2.7: mains meres utan melyvagas visszaallt (45)");
    }

    // 8. Hangfalak még szólnak a szub-mérés alatt (-10 dB szivárgás < 15 dB) -> mains_still_playing
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = std::pow(10.0, -10.0 / 20.0);
        loop.subGain = 1.4125;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","duration":0.8,"level_db":-20})");
    const std::string eMainsStill = wsWaitFor(s, "\"measurement_error\"", 25000);
    check(eMainsStill.find("\"mains_still_playing\"") != std::string::npos,
          "L2.8: hangfalak szolnak (-10 dB) -> mains_still_playing");
    check(waitMeasureIdle(s), "L2.8: mains_still_playing utan idle");

    // 9. Környezet-változás védelem: kimenet / mintavétel / mikrofon változás -> ENV_CHANGED
    {
        { std::lock_guard<std::mutex> lk(mu); curOutput = "DAC-2"; }
        wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","duration":0.8,"level_db":-20})");
        const std::string eOut = wsWaitFor(s, "\"measurement_error\"", 2000);
        check(eOut.find("\"ENV_CHANGED\"") != std::string::npos, "L2.9a: kimenet valtozas -> ENV_CHANGED");
        wsSendText(s, R"({"type":"start_measurement","channel":"both","sub_role":"mains","duration":0.8,"level_db":-20})");
        const std::string eLev = wsWaitFor(s, "\"measurement_error\"", 2000);
        check(eLev.find("\"LEVEL_CHECK_REQUIRED\"") != std::string::npos,
              "L2.9a: masik kimeneten uj szintproba kell a hangfal-mereshez is");
        { std::lock_guard<std::mutex> lk(mu); curOutput = "DAC-1"; curRate = 96000.0; }
        wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","duration":0.8,"level_db":-20})");
        const std::string eSr = wsWaitFor(s, "\"measurement_error\"", 2000);
        check(eSr.find("\"ENV_CHANGED\"") != std::string::npos, "L2.9b: mintavetel valtozas -> ENV_CHANGED");
        { std::lock_guard<std::mutex> lk(mu); curRate = 48000.0; }
        wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","input_device":"mic2","duration":0.8,"level_db":-20})");
        const std::string eMic = wsWaitFor(s, "\"measurement_error\"", 2000);
        check(eMic.find("\"ENV_CHANGED\"") != std::string::npos, "L2.9c: mikrofon valtozas -> ENV_CHANGED");
    }

    // 10. Tiszta (b) mélynyomó-mérés (hangfalak némák, szub 16–160 Hz, +3 dB) -> isolation: ok
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 0.0;
        loop.subGain = 1.4125;
        loop.subPolarity = 1.0;
        loop.subLpHz = 160.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"sub","duration":0.8,"level_db":-20})");
    const std::string mSub = wsWaitFor(s, "\"sub_align_measured\"", 25000);
    check(mSub.find("\"role\":\"sub\"") != std::string::npos && mSub.find("\"isolation\":\"ok\"") != std::string::npos,
          "L2.10: tiszta sub meres -> isolation ok");
    check(waitMeasureIdle(s), "L2.10: sub idle");

    // 11. analysis_request kind:"sub_align" – BAD_PARAMS, BUSY, érvényes válasz, cutoff_above_limit, kivétel
    auto waitReq = [&](const std::string& reqId, int ms = 15000) {
        return wsWaitFor(s, "\"req\":\"" + reqId + "\"", ms);
    };
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":30,"req":"bp1"})");
    check(waitReq("bp1").find("\"BAD_PARAMS\"") != std::string::npos, "L2.11: max_hz=30 -> BAD_PARAMS");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":150,"req":"bp2"})");
    check(waitReq("bp2").find("\"BAD_PARAMS\"") != std::string::npos, "L2.11: max_hz=150 -> BAD_PARAMS");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"sub_slopes":[12,18],"req":"bp3"})");
    check(waitReq("bp3").find("\"BAD_PARAMS\"") != std::string::npos, "L2.11: sub_slopes 18 -> BAD_PARAMS");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"sub_slopes":[],"req":"bp4"})");
    check(waitReq("bp4").find("\"BAD_PARAMS\"") != std::string::npos, "L2.11: ures sub_slopes -> BAD_PARAMS");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"sub_slopes":[24],"target":"flat","req":"sl24"})");
    const std::string s24 = waitReq("sl24");
    check(s24.find("\"analysis_result\"") != std::string::npos, "L2.11: sub_slopes [24] -> eredmeny");
    check(s24.find("\"sub_slope_db_per_oct\":12") == std::string::npos, "L2.11: [24] mellett nincs 12 dB/okt javaslat");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","current_cutoff_hz":-5,"req":"bp3"})");
    check(waitReq("bp3").find("\"BAD_PARAMS\"") != std::string::npos, "L2.11: current_cutoff_hz=-5 -> BAD_PARAMS");

    // Egyidejű két kérés: a második BUSY
    WebSocketBridge::testAnalysisDelayMs.store(400);
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"target":"flat","req":"sa1"})");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"target":"flat","req":"sa_busy"})");
    const std::string eBusy = waitReq("sa_busy", 5000);
    check(eBusy.find("\"BUSY\"") != std::string::npos, "L2.12: masodik egyideju sub_align -> BUSY");
    const std::string r1 = waitReq("sa1", 15000);
    WebSocketBridge::testAnalysisDelayMs.store(0);

    json::Value v1;
    const bool p1 = json::parse(r1, v1);
    auto str = [&](const json::Value& o, const char* k) { return o.get(k) ? o.get(k)->stringOr("") : std::string(); };
    auto nm = [&](const json::Value& o, const char* k) {
        const json::Value* e = o.get(k);
        return e && e->type == json::Value::Type::Number ? e->num : -1e9;
    };
    check(p1 && str(v1, "type") == "analysis_result" && str(v1, "kind") == "sub_align",
          "L2.13: analysis_result kind sub_align");
    if (p1) {
        const double spkCut = nm(v1, "speaker_low_cutoff_hz");
        const double baseRms = nm(v1, "baseline_rms_db");
        const bool noBetter = v1.get("no_better") && v1.get("no_better")->b;
        const bool aboveLim = v1.get("cutoff_above_limit") && v1.get("cutoff_above_limit")->b;
        const json::Value* freq = v1.get("freq");
        const json::Value* props = v1.get("proposals");
        std::printf("[L2.13] spkCut=%.1f Hz, estSub=%.1f Hz, baseRms=%.2f dB, props=%zu\n",
                    spkCut, nm(v1, "estimated_sub_cutoff_hz"), baseRms,
                    props && props->type == json::Value::Type::Array ? props->arr.size() : 0);
        check(std::fabs(spkCut - 62.0) <= 5.0, "L2.13: hangfal also hatar ~62 Hz (±5 Hz)");
        check(!noBetter && !aboveLim, "L2.13: no_better=false, cutoff_above_limit=false");
        check(freq && freq->type == json::Value::Type::Array && freq->arr.size() > 50, "L2.13: freq racs megvan");
        check(props && props->type == json::Value::Type::Array && !props->arr.empty() && props->arr.size() <= 3,
              "L2.13: 1-3 javaslat keszult");
        if (props && !props->arr.empty() && freq) {
            const size_t K = freq->arr.size();
            // A mért görbék is megjönnek, és az "offset_db" a célhoz illeszti a várható görbét
            for (const char* k : { "sat_db", "sub_db" }) {
                const json::Value* c = v1.get(k);
                check(c && c->type == json::Value::Type::Array && c->arr.size() == K, "L2.13: mert gorbe a kozos racson");
            }
            check(nm(v1, "baseline_offset_db") > -200.0, "L2.13: baseline_offset_db megvan");
            const json::Value* tgt = v1.get("target_db");
            const json::Value* sum = props->arr[0].get("energy_sum_db");
            if (tgt && sum && tgt->arr.size() == K && sum->arr.size() == K) {
                double err = 0.0;
                int cnt = 0;
                for (size_t i = 0; i < K; ++i) {
                    if (freq->arr[i].num < 40.0 || freq->arr[i].num > 150.0) continue;
                    err += sum->arr[i].num - nm(props->arr[0], "offset_db") - tgt->arr[i].num;
                    ++cnt;
                }
                std::printf("[L2.13] illesztett gorbe - cel atlaga: %.2f dB, offset=%.2f dB\n", err / std::max(1, cnt),
                            nm(props->arr[0], "offset_db"));
                check(cnt > 10 && std::fabs(err / cnt) < 1.5, "L2.13: az offset_db a celhoz illeszti a varhato gorbet");
            }
            for (const auto& pr : props->arr) {
                const double fc = nm(pr, "crossover_hz");
                const double dg = nm(pr, "sub_gain_delta_db");
                const double rms = nm(pr, "rms_db");
                const double pBase = nm(pr, "baseline_rms_db");
                check(fc >= 35.0 && fc <= 70.0 + 1e-6, "L2.14: javaslat fc <= 70 Hz");
                check(dg <= 6.0 + 1e-6, "L2.14: javaslat sub_gain_delta_db <= +6 dB");
                check(rms <= pBase - 0.3 + 1e-3, "L2.14: javaslat legalabb 0,3 dB-lel jobb a sajat sulyozasu kiindulasnal");
                check(pr.get("energy_sum_db") && pr.get("energy_sum_db")->arr.size() == K &&
                          pr.get("band_worst_db") && pr.get("band_worst_db")->arr.size() == K &&
                          pr.get("band_best_db") && pr.get("band_best_db")->arr.size() == K,
                      "L2.14: energiaosszeg es sav alja/teteje megvan");
            }
        }
    }

    // max_hz = 50 -> cutoff_above_limit: true
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":50,"target":"flat","req":"sa50"})");
    const std::string r50 = waitReq("sa50", 15000);
    json::Value v50;
    check(json::parse(r50, v50) && v50.get("cutoff_above_limit") && v50.get("cutoff_above_limit")->b,
          "L2.15: max_hz=50 -> cutoff_above_limit=true");

    // Kivétel a munkaszálon -> ANALYSIS_FAILED, majd a következő kérés sikeres (foglaltságjelző visszaállt)
    WebSocketBridge::testAnalysisThrows.store(1);
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"target":"flat","req":"sathr"})");
    const std::string eThr = waitReq("sathr", 10000);
    check(eThr.find("\"ANALYSIS_FAILED\"") != std::string::npos &&
              eThr.find("\"step_id\":\"analysis_sub_align\"") != std::string::npos,
          "L2.16: kivetel -> ANALYSIS_FAILED");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align","max_hz":70,"target":"flat","req":"saok"})");
    const std::string rOk = waitReq("saok", 15000);
    check(rOk.find("\"analysis_result\"") != std::string::npos, "L2.16: kivetel utan a kovetkezo keres lefut");

    // 12. 0° / 180° polaritás-döntés (sub_align_polarity)
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align_polarity","crossover_hz":65,"req":"p0"})");
    check(waitReq("p0").find("\"NO_POINTS\"") != std::string::npos, "L2.17: egyutt meres nelkul NO_POINTS");

    // together_0: 2. rendű Butterworth HPF + LPF a vágásnál 180°-ban eltolt, ezért subPolarity = -1 ad fázisban
    // összeadódó (hangosabb) összeget, +1 pedig kioltást -> deg0
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.mainsGain = 1.0;
        loop.subGain = 1.0;
        loop.subPolarity = -1.0;
        loop.subLpHz = 65.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"together_0","duration":0.8,"level_db":-20})");
    check(wsWaitFor(s, "\"sub_align_measured\"", 25000).find("\"together_0\"") != std::string::npos, "L2.18: together_0 kesz");
    check(waitMeasureIdle(s), "L2.18: together_0 idle");

    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.subPolarity = 1.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"together_180","duration":0.8,"level_db":-20})");
    check(wsWaitFor(s, "\"sub_align_measured\"", 25000).find("\"together_180\"") != std::string::npos, "L2.18: together_180 kesz");
    check(waitMeasureIdle(s), "L2.18: together_180 idle");

    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align_polarity","crossover_hz":65,"req":"pdeg0"})");
    const std::string rp0 = waitReq("pdeg0", 10000);
    json::Value vp0;
    const bool pp0 = json::parse(rp0, vp0);
    for (const char* k : { "freq", "together_0_db", "together_180_db" }) {
        const json::Value* c = pp0 ? vp0.get(k) : nullptr;
        check(c && c->type == json::Value::Type::Array && c->arr.size() > 50, "L2.18: az egyutt mert gorbek is megjonnek");
    }
    std::printf("[L2.18] polaritas (0 vs 180): decision=%s, diff=%.2f dB\n",
                pp0 ? str(vp0, "decision").c_str() : "?", pp0 ? nm(vp0, "diff_db") : 0.0);
    check(pp0 && str(vp0, "kind") == "sub_align_polarity" && str(vp0, "decision") == "deg0" && nm(vp0, "diff_db") >= 1.5,
          "L2.18: 0 fokos allas felismerve (deg0)");

    // Fordított eset (together_0: +1 kioltás, together_180: -1 összeadódás) -> deg180
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.subPolarity = 1.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"together_0","duration":0.8,"level_db":-20})");
    check(wsWaitFor(s, "\"sub_align_measured\"", 25000).find("\"together_0\"") != std::string::npos, "L2.19: together_0 (+1) kesz");
    check(waitMeasureIdle(s), "L2.19: together_0 idle");
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.subPolarity = -1.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"together_180","duration":0.8,"level_db":-20})");
    check(wsWaitFor(s, "\"sub_align_measured\"", 25000).find("\"together_180\"") != std::string::npos, "L2.19: together_180 (-1) kesz");
    check(waitMeasureIdle(s), "L2.19: together_180 idle");

    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align_polarity","crossover_hz":65,"req":"pdeg180"})");
    const std::string rp180 = waitReq("pdeg180", 10000);
    json::Value vp180;
    const bool pp180 = json::parse(rp180, vp180);
    std::printf("[L2.19] polaritas (180 vs 0): decision=%s, diff=%.2f dB\n",
                pp180 ? str(vp180, "decision").c_str() : "?", pp180 ? nm(vp180, "diff_db") : 0.0);
    check(pp180 && str(vp180, "decision") == "deg180" && nm(vp180, "diff_db") <= -1.5,
          "L2.19: 180 fokos allas felismerve (deg180)");

    // Egyforma két felvétel -> undecided
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        loop.subPolarity = -1.0;
    }
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","sub_role":"together_0","duration":0.8,"level_db":-20})");
    check(wsWaitFor(s, "\"sub_align_measured\"", 25000).find("\"together_0\"") != std::string::npos, "L2.20: together_0 (+1) kesz");
    check(waitMeasureIdle(s), "L2.20: together_0 idle");
    wsSendText(s, R"({"type":"analysis_request","kind":"sub_align_polarity","crossover_hz":65,"req":"pund"})");
    const std::string rpUnd = waitReq("pund", 10000);
    json::Value vpUnd;
    const bool ppUnd = json::parse(rpUnd, vpUnd);
    check(ppUnd && str(vpUnd, "decision") == "undecided" && std::fabs(nm(vpUnd, "diff_db")) < 1.5,
          "L2.20: egyforma felvetelek -> undecided");

    net::closeSocket(s);
    bridge.stop();

    if (gFail > 0) {
        std::fprintf(stderr, "OSSZESEN %d hiba!\n", gFail);
        return 1;
    }
    std::printf("MINDEN TESZT SIKERES (test_sub_align_live)\n");
    return 0;
}
