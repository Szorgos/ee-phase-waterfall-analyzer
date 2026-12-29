/**
 * CI: a „Telepítés most” megszakítása a program saját osztályával (group_process.hpp), valódi parancson.
 *     brew_megszakitas <parancs> [argumentumok]
 * A letöltés első jele után 4 s-mal megszakítja; 0, ha 10 s-on belül a csoport egyetlen folyamata sem maradt.
 * 3: a parancs a megszakítás előtt véget ért, a próba nem mondott semmit.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../app/group_process.hpp"

extern char** environ;

/** A csoport élő folyamatai; a már kilépett, csak át nem vett folyamat nem számít. */
static int alive(pid_t group) {
    FILE* f = ::popen("ps -axww -o pgid= -o stat= -o command=", "r");
    if (!f) return -1;
    char b[4096];
    int n = 0;
    while (std::fgets(b, sizeof b, f)) {
        int g = 0;
        char stat[16] = "";
        if (std::sscanf(b, "%d %15s", &g, stat) != 2 || g != group || stat[0] == 'Z') continue;
        std::printf("    %.140s%s", b, std::strlen(b) > 140 ? "\n" : "");
        ++n;
    }
    ::pclose(f);
    return n;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::vector<std::string> args(argv + 2, argv + argc), env;
    for (char** e = environ; *e; ++e) env.push_back(*e);
    std::atomic<bool> working{ false }, over{ false };
    std::atomic<int> code{ -1 };
    const auto p = aq_mac_video::GroupProcess::start(argv[1], args, env,
        [&](const std::string& s) {
            std::printf("%s\n", s.c_str());
            for (const char* w : { "Fetching", "Downloading", "Pouring" }) if (s.find(w) != std::string::npos) working = true;
        },
        [&](int c) { code = c; over = true; });
    if (!p) { std::printf("nem indult el\n"); return 2; }
    for (int i = 0; i < 600 && !working && !over; ++i) ::usleep(100000);
    for (int i = 0; i < 40 && !over; ++i) ::usleep(100000);
    std::printf("== a megszakítás előtt:\n");
    const int before = alive(p->pid());
    if (over || before < 1) { std::printf("a parancs a megszakítás előtt véget ért (kód %d)\n", code.load()); return 3; }
    const auto t = std::chrono::steady_clock::now();
    p->cancel();
    const bool ended = p->waitFor(10000);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    std::printf("== utána (%.1f s, %s):\n", s, ended ? "a parancs véget ért" : "a parancs MÉG FUT");
    const int after = alive(p->pid());
    for (int i = 0; i < 20 && ended && !over; ++i) ::usleep(50000);   // a szál a változóinkba ír: megvárjuk
    std::printf("előtte %d, utána %d folyamat, kód %d\n", before, after, code.load());
    std::fflush(stdout);
    if (!ended || after != 0) ::kill(-p->pid(), SIGKILL);
    std::_Exit(ended && after == 0 ? 0 : 1);
}
