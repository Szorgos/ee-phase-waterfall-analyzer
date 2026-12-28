/**
 * @file live_source_check.cpp
 * @brief Néma próbaprogram a hangforrás-felismeréshez (win_live_source.hpp): kiírja, melyik program szól, mit döntene az
 * élő korlát, és hányszor kérdezett. Csak olvas: hangfolyamot nem nyit, motort nem indít, a telepített Aqulify-hoz nem
 * kapcsolódik.
 *
 * Használat: live_source_check.exe [másodperc] [--szunet]   (alap: 5; --szunet: a figyelés szüneteltetve, mint kis késésű láncnál)
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "live_source_cap.hpp"
#include "win_live_source.hpp"

static double processCpuMs() {
    FILETIME c, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    auto v = [](const FILETIME& f) { return (static_cast<double>(f.dwHighDateTime) * 4294967296.0 + f.dwLowDateTime) / 10000.0; };
    return v(k) + v(u);
}

int main(int argc, char** argv) {
    using namespace ee_analyzer;
    SetConsoleOutputCP(CP_UTF8);
    const int sec = argc > 1 && std::atoi(argv[1]) > 0 ? std::atoi(argv[1]) : 5;
    const bool paused = argc > 2 && std::strcmp(argv[2], "--szunet") == 0;
    livesrc::SourceCap cap([](bool on) { std::printf("  -> korlát: %s\n", on ? "be" : "ki"); });
    std::mutex mu;
    std::string last;
    int fails = 0;
    const uint64_t t0 = GetTickCount64();
    win::LiveSourceWatch watch;
    watch.start([&](int64_t now, bool ok, const std::vector<livesrc::Source>& src) {
        cap.tick(now, ok, src);
        std::lock_guard<std::mutex> lk(mu);
        fails += !ok;
        if (const std::string s = cap.status(); s != last) {
            std::printf("%6llu ms  %s\n", static_cast<unsigned long long>(GetTickCount64() - t0), s.c_str());
            last = s;
        }
    }, [&] { return !paused; }, [&] { return cap.pending(); });
    Sleep(static_cast<DWORD>(sec) * 1000);
    watch.stop();
    std::printf("%d s: %llu lekérdezés, %d sikertelen, a folyamat CPU-ideje %.1f ms\n", sec,
                static_cast<unsigned long long>(watch.reads()), fails, processCpuMs());
    return !paused && (watch.reads() == 0 || fails == static_cast<int>(watch.reads())) ? 1 : 0;
}
