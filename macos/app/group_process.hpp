#pragma once
/**
 * @file group_process.hpp
 * @brief Egy parancs futtatása saját folyamatcsoportban (brew install), hogy a megszakítás a gyerekfolyamatait is leállítsa.
 *
 * Héj nincs: rögzített útvonal és argumentumok. A kimenet sorai és a vége egy saját szálról jönnek. A szál magát tartja életben,
 * ezért a hívó megszűnése után is végigviszi a megszakítást.
 */
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace aq_mac_video {

class GroupProcess : public std::enable_shared_from_this<GroupProcess> {
public:
    using Line = std::function<void(const std::string& line)>;
    using Exit = std::function<void(int code)>;   // a parancs kilépési kódja; jelre: 128 + a jel
    static constexpr int kTermMs = 3000, kKillMs = 6000;   // a megszakítás (SIGINT) után ennyivel jön a határozottabb jel

    /** nullptr: nem indult el. env: "NÉV=érték". */
    static std::shared_ptr<GroupProcess> start(const std::string& file, const std::vector<std::string>& args, const std::vector<std::string>& env, Line line, Exit exit) {
        int fd[2];
        if (::pipe(fd) != 0) return nullptr;
        for (const int f : fd) ::fcntl(f, F_SETFD, FD_CLOEXEC);
        std::vector<char*> a{ const_cast<char*>(file.c_str()) }, e;
        for (const auto& x : args) a.push_back(const_cast<char*>(x.c_str()));
        for (const auto& x : env) e.push_back(const_cast<char*>(x.c_str()));
        a.push_back(nullptr);
        e.push_back(nullptr);
        posix_spawn_file_actions_t files;
        posix_spawnattr_t attr;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&files, fd[1], 1);
        posix_spawn_file_actions_adddup2(&files, fd[1], 2);
        posix_spawnattr_init(&attr);
        sigset_t none, usual;
        sigemptyset(&none);
        sigemptyset(&usual);
        for (const int s : { SIGINT, SIGTERM, SIGPIPE, SIGHUP }) sigaddset(&usual, s);
        posix_spawnattr_setsigmask(&attr, &none);
        posix_spawnattr_setsigdefault(&attr, &usual);
        posix_spawnattr_setpgroup(&attr, 0);   // új csoport, a parancs a vezetője
        short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
        flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;   // macOS: a program nyitott fájljait a parancs ne örökölje
#endif
        posix_spawnattr_setflags(&attr, flags);
        pid_t pid = -1;
        const int r = ::posix_spawn(&pid, file.c_str(), &files, &attr, a.data(), e.data());
        posix_spawn_file_actions_destroy(&files);
        posix_spawnattr_destroy(&attr);
        ::close(fd[1]);
        if (r != 0) { ::close(fd[0]); return nullptr; }
        auto p = std::shared_ptr<GroupProcess>(new GroupProcess(pid, fd[0]));
        std::thread([p, line = std::move(line), exit = std::move(exit)] { p->run(line, exit); }).detach();
        return p;
    }

    /** Megszakítás, mint a Terminálban a Ctrl+C; ha nem elég, a szál határozottabb jelet küld. Azonnal visszatér. */
    void cancel() {
        std::lock_guard<std::mutex> l(m_);
        if (over_ || cancelled_) return;
        cancelled_ = true;
        cancelledAt_ = clock::now();
        ::kill(-pid_, SIGINT);
    }
    /** A csoport véget ért-e legfeljebb ennyi idő alatt. */
    bool waitFor(int ms) {
        std::unique_lock<std::mutex> l(m_);
        return cv_.wait_for(l, std::chrono::milliseconds(ms), [this] { return over_; });
    }
    /** Kilépés előtt, ha a megszakítás nem volt elég. */
    void terminate() {
        std::lock_guard<std::mutex> l(m_);
        if (!over_) ::kill(-pid_, SIGTERM);
    }
    pid_t pid() const { return pid_; }

private:
    using clock = std::chrono::steady_clock;
    GroupProcess(pid_t pid, int fd) : pid_(pid), fd_(fd) {}

    void run(const Line& line, const Exit& exit) {
        std::string text;
        bool open = true, left = false;
        clock::time_point leftAt{};
        for (;;) {
            pollfd p{ fd_, POLLIN, 0 };
            if (open && ::poll(&p, 1, 100) > 0) {
                char b[4096];
                const ssize_t n = ::read(fd_, b, sizeof b);
                if (n == 0) open = false;
                for (ssize_t i = 0; i < n; ++i) {
                    if (b[i] != '\n') { if (text.size() < 4096) text += b[i]; continue; }
                    line(text);
                    text.clear();
                }
            } else if (!open) std::this_thread::sleep_for(std::chrono::milliseconds(20));

            siginfo_t info{};
            // WNOWAIT: amíg a vezetőt nem vesszük át, az azonosítója (és a csoporté) nem kerülhet másik folyamathoz
            if (!left && ::waitid(P_PID, static_cast<id_t>(pid_), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == pid_) {
                left = true;
                leftAt = clock::now();
            }
            const auto since = [](clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t).count(); };
            {
                std::lock_guard<std::mutex> l(m_);
                if (cancelled_) {
                    if (left) ::kill(-pid_, since(leftAt) < 500 ? SIGTERM : SIGKILL);   // a parancs kilépett: a gyerekei sem maradhatnak
                    else if (since(cancelledAt_) > kKillMs) ::kill(-pid_, SIGKILL);
                    else if (since(cancelledAt_) > kTermMs) ::kill(-pid_, SIGTERM);
                }
            }
            // egy háttérben maradt gyerek nyitva tarthatja a kimenetet: a vezető kilépése után rövid ideig várunk rá
            if (left && (!open || since(leftAt) > 1000)) break;
        }
        ::close(fd_);
        int status = 0;
        std::unique_lock<std::mutex> l(m_);
        ::waitpid(pid_, &status, 0);
        over_ = true;
        l.unlock();
        cv_.notify_all();
        exit(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
    }

    const pid_t pid_;
    const int fd_;
    std::mutex m_;
    std::condition_variable cv_;
    bool cancelled_ = false, over_ = false;   // az m_ alatt
    clock::time_point cancelledAt_{};
};

} // namespace aq_mac_video
