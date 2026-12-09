#pragma once
/**
 * @file linux_gui_close.hpp
 * @brief A tálca „Kilépés” a nyitott felületablakot is bezárja: SIGTERM a saját felhasználó felület-folyamatainak.
 *        A felület a SIGTERM-re kérdés nélkül zárja az ablakot (aether_gui_linux.cpp, onQuitSignal).
 */
#if defined(__linux__)

#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace ee_analyzer {

/** SIGTERM a megadott nevű (/proc/<pid>/comm, legfeljebb 15 karakter), a saját felhasználó alatt futó folyamatoknak.
 *  Visszatérés: hány folyamat kapta meg a jelzést. */
inline int terminateOwnProcesses(const char* name) {
    DIR* proc = opendir("/proc");
    if (!proc) return 0;
    int sent = 0;
    while (const dirent* e = readdir(proc)) {
        char* end = nullptr;
        const long pid = std::strtol(e->d_name, &end, 10);
        if (pid <= 1 || *end || pid == static_cast<long>(getpid())) continue;
        const std::string dir = std::string("/proc/") + e->d_name;
        struct stat st{};
        if (stat(dir.c_str(), &st) != 0 || st.st_uid != getuid()) continue;
        std::ifstream f(dir + "/comm");
        std::string comm;
        if (!std::getline(f, comm) || comm != name) continue;
        if (kill(static_cast<pid_t>(pid), SIGTERM) == 0) ++sent;
    }
    closedir(proc);
    return sent;
}

} // namespace ee_analyzer

#endif // __linux__
