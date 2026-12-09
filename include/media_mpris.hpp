#pragma once
/**
 * @file media_mpris.hpp
 * @brief „Most szól” és lejátszásvezérlés Linuxon (MPRIS, a munkamenet D-Bus buszán).
 *
 * Az MPRIS-t a lejátszók többsége támogatja (böngészők – így a TIDAL webes lejátszója –, tidal-hifi, Spotify,
 * Strawberry, VLC…). A busz eléréséhez a systemd `busctl` programját használjuk JSON kimenettel (shell nélkül,
 * paraméterlistával indítva), így a motor új könyvtárfüggőséget nem kap. Ha nincs `busctl`, a szolgáltatás nem elérhető.
 */
#include <spawn.h>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "media_mpris_policy.hpp"
#include "media_session.hpp"
#include "mini_json.hpp"

extern char** environ;

namespace ee_analyzer::media {

class MprisSession {
public:
    MprisSession() = default;
    ~MprisSession() { stop(); }
    MprisSession(const MprisSession&) = delete;
    MprisSession& operator=(const MprisSession&) = delete;

    void start() {
        if (running_.exchange(true)) return;
        thread_ = std::thread([this] { loop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (thread_.joinable()) thread_.join();
    }

    Info snapshot() const {
        std::lock_guard<std::mutex> lk(mutex_);
        return info_;
    }

    std::string json() const { return toJson(snapshot()); }

    /** Parancs a kiválasztott lejátszónak: a lekérdező szál hajtja végre (a hívó, pl. a híd, nem vár rá). */
    void command(const std::string& action, double value) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (pending_.size() < 16) pending_.push_back({ action, value });
        }
        wake_ = true;
    }

    /**
     * Az összes éppen „Playing” állapotú külső MPRIS lejátszó szüneteltetése szinkronban, korlátos várakozással
     * (pl. a beépített lejátszó indítása előtt, hogy ne szóljon egymásra két zene). Már szüneteltetett vagy
     * leállított lejátszónak nem küld parancsot. Visszaadja a sikeresen szüneteltetett külső lejátszók számát.
     */
    size_t pauseAllPlaying(int waitMs = 350) {
        const auto names = listMprisBusNames();
        if (names.empty()) return 0;

        std::vector<MprisPlayerEntry> entries;
        entries.reserve(names.size());
        for (const auto& name : names) {
            if (isOwnAqulifyMprisName(name)) continue;
            entries.push_back({ name, readPlaybackStatus(name) });
        }
        const auto targets = selectPlayingMprisTargets(entries);
        if (targets.empty()) return 0;

        // 1. kör: minden Playing lejátszóra Pause (ha hibával tér vissza, PlayPause tartalék — mivel biztosan Playing volt)
        std::vector<bool> usedToggle(targets.size(), false);
        for (size_t i = 0; i < targets.size(); ++i) {
            const bool ok = run({ "busctl", "--user", "call", targets[i].busName, kPath, kPlayer, "Pause" });
            if (!ok) {
                run({ "busctl", "--user", "call", targets[i].busName, kPath, kPlayer, "PlayPause" });
                usedToggle[i] = true;
            }
        }

        // 2. kör: rövid, korlátos visszaellenőrzés, hogy a külső lejátszó valóban megállt-e a helyi zene indulása előtt
        const auto tStart = std::chrono::steady_clock::now();
        const auto deadline = tStart + std::chrono::milliseconds(std::clamp(waitMs, 0, 1500));
        std::vector<bool> paused(targets.size(), false);
        size_t pausedCount = 0;
        for (;;) {
            pausedCount = 0;
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tStart).count();
            for (size_t i = 0; i < targets.size(); ++i) {
                if (paused[i]) {
                    ++pausedCount;
                    continue;
                }
                const std::string st = readPlaybackStatus(targets[i].busName);
                if (st != "Playing") {
                    paused[i] = true;
                    ++pausedCount;
                } else if (!usedToggle[i] && elapsedMs >= 100) {
                    // Egyes Electron/böngésző kliensek a Pause hívást 0-val visszaadják, de figyelmen kívül hagyják:
                    // mivel 100 ms után is biztosan Playing, egyszeri PlayPause-zal állítjuk meg.
                    run({ "busctl", "--user", "call", targets[i].busName, kPath, kPlayer, "PlayPause" });
                    usedToggle[i] = true;
                }
            }
            if (pausedCount == targets.size() || std::chrono::steady_clock::now() >= deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }

        {
            std::lock_guard<std::mutex> lk(mutex_);
            for (size_t i = 0; i < targets.size(); ++i) {
                if (active_ == targets[i].busName && paused[i]) {
                    info_.playing = false;
                    activeStatus_ = "Paused";
                }
            }
        }
        wake_ = true;
        const size_t stillPlaying = targets.size() - pausedCount;
        std::cout << formatMprisAutoPauseLog(pausedCount, stillPlaying) << "\n" << std::flush;
        return pausedCount;
    }

    /** A borító: helyi fájl (file://) bájtjai, vagy a lejátszó https címe. */

    bool art(const std::string& id, std::string& mime, std::string& bytes, std::string& url) const {
        std::string artUrl;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (id != info_.artId) return false;
            artUrl = artUrl_;
        }
        if (artUrl.rfind("https://", 0) == 0) {
            url = artUrl;
            return true;
        }
        if (artUrl.rfind("file://", 0) != 0) return false;
        const std::string path = urlDecode(artUrl.substr(7));
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        if (bytes.empty() || bytes.size() > (2u << 20)) return false;
        mime = bytes.size() > 3 && static_cast<unsigned char>(bytes[0]) == 0x89 && bytes[1] == 'P' ? "image/png"
             : bytes.size() > 3 && bytes[0] == 'R' && bytes[1] == 'I' ? "image/webp" : "image/jpeg";
        return true;
    }

private:
    static constexpr const char* kPath = "/org/mpris/MediaPlayer2";
    static constexpr const char* kPlayer = "org.mpris.MediaPlayer2.Player";

    static bool validBusName(const std::string& n) {
        return !n.empty() && n.size() < 256 &&
               std::all_of(n.begin(), n.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-'; });
    }
    static bool validObjectPath(const std::string& p) {
        return !p.empty() && p[0] == '/' && p.size() < 512 &&
               std::all_of(p.begin(), p.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '/'; });
    }

    static std::string urlDecode(const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
                out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else out += s[i];
        }
        return out;
    }

    /** Program futtatása paraméterlistával (shell nélkül); a szabványos kimenet, legfeljebb ~2 s várakozással. */
    static bool run(const std::vector<std::string>& argv, std::string* out = nullptr) {
        int pipefd[2];
        // CLOEXEC: más szál egyidejű programindítása se örökölje (a gyermekben a dup2-vel kapott 1-es leíró megmarad)
#if defined(__linux__)
        if (pipe2(pipefd, O_CLOEXEC) != 0) return false;
#else
        if (pipe(pipefd) != 0) return false;
        fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
        fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);
#endif
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDOUT_FILENO);
        posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addclose(&fa, pipefd[0]);
        std::vector<char*> args;
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        pid_t pid = -1;
        const int rc = posix_spawnp(&pid, args[0], &fa, nullptr, args.data(), environ);
        posix_spawn_file_actions_destroy(&fa);
        close(pipefd[1]);
        if (rc != 0) { close(pipefd[0]); return false; }
        std::string buf;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        char tmp[4096];
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
            if (left <= 0) { kill(pid, SIGKILL); break; }
            pollfd p{ pipefd[0], POLLIN, 0 };
            if (::poll(&p, 1, static_cast<int>(left)) <= 0) continue;
            const ssize_t n = read(pipefd[0], tmp, sizeof(tmp));
            if (n <= 0) break;
            if (buf.size() < (4u << 20)) buf.append(tmp, static_cast<size_t>(n));
        }
        close(pipefd[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        if (out) *out = std::move(buf);
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    /** busctl --json=short: {"type":"…","data":[ … ]} – a hívás visszatérési értékeinek listája. */
    static bool callJson(const std::vector<std::string>& argv, json::Value& data) {
        std::string out;
        if (!run(argv, &out)) return false;
        json::Value v;
        if (!json::parse(out, v)) return false;
        const json::Value* d = v.get("data");
        if (!d || d->type != json::Value::Type::Array || d->arr.empty()) return false;
        data = d->arr[0];
        return true;
    }

    /** Egy a{sv} szótár egy mezője (busctl: {"név":{"type":"s","data":…}}). */
    static const json::Value* field(const json::Value& dict, const char* key) {
        const json::Value* e = dict.get(key);
        return e ? e->get("data") : nullptr;
    }
    static std::string str(const json::Value& dict, const char* key) {
        const json::Value* d = field(dict, key);
        if (!d) return {};
        if (d->type == json::Value::Type::String) return d->str;
        if (d->type == json::Value::Type::Array) {   // pl. xesam:artist (as)
            std::string s;
            for (const auto& x : d->arr)
                if (x.type == json::Value::Type::String) s += (s.empty() ? "" : ", ") + x.str;
            return s;
        }
        return {};
    }
    static bool flag(const json::Value& dict, const char* key) {
        const json::Value* d = field(dict, key);
        return d && ((d->type == json::Value::Type::Bool && d->b) || d->numberOr(0.0) != 0.0);
    }

    /** Összes érvényes org.mpris.MediaPlayer2.* busznév listázása (tetszőleges szálról hívható). */
    static std::vector<std::string> listMprisBusNames() {
        std::vector<std::string> out;
        json::Value names;
        if (callJson({ "busctl", "--user", "--json=short", "call", "org.freedesktop.DBus", "/org/freedesktop/DBus",
                       "org.freedesktop.DBus", "ListNames" }, names) &&
            names.type == json::Value::Type::Array) {
            for (const auto& n : names.arr) {
                if (n.type == json::Value::Type::String &&
                    n.str.rfind("org.mpris.MediaPlayer2.", 0) == 0 &&
                    validBusName(n.str)) {
                    out.push_back(n.str);
                }
            }
        }
        return out;
    }

    /** Egyetlen MPRIS lejátszó aktuális PlaybackStatus értékének gyors lekérdezése (tetszőleges szálról hívható). */
    static std::string readPlaybackStatus(const std::string& name) {
        json::Value variant;
        if (callJson({ "busctl", "--user", "--json=short", "call", name, kPath,
                       "org.freedesktop.DBus.Properties", "Get", "ss", kPlayer, "PlaybackStatus" }, variant)) {
            if (const json::Value* d = variant.get("data"); d && d->type == json::Value::Type::String) {
                return d->str;
            }
            if (variant.type == json::Value::Type::String) return variant.str;
        }
        return {};
    }

    struct Player {
        std::string name, identity, status, trackId, artUrl;
        Info info;
    };

    bool readPlayer(const std::string& name, Player& p) {
        json::Value props;
        if (!callJson({ "busctl", "--user", "--json=short", "call", name, kPath, "org.freedesktop.DBus.Properties",
                        "GetAll", "s", kPlayer }, props))
            return false;
        p.name = name;
        if (auto it = identities_.find(name); it != identities_.end()) {
            p.identity = it->second;
        } else {
            json::Value root;
            if (callJson({ "busctl", "--user", "--json=short", "call", name, kPath, "org.freedesktop.DBus.Properties",
                           "GetAll", "s", "org.mpris.MediaPlayer2" }, root))
                p.identity = str(root, "Identity");
            if (p.identity.empty()) p.identity = name.substr(std::strlen("org.mpris.MediaPlayer2."));
            identities_[name] = p.identity;
        }
        p.status = str(props, "PlaybackStatus");
        Info& m = p.info;
        m.available = true;
        m.app = knownApp(p.identity + " " + name);
        if (m.app.empty()) m.app = p.identity;
        m.playing = p.status == "Playing";
        m.canPlay = flag(props, "CanPlay");
        m.canPause = flag(props, "CanPause");
        m.canNext = flag(props, "CanGoNext");
        m.canPrevious = flag(props, "CanGoPrevious");
        m.canSeek = flag(props, "CanSeek");
        if (const json::Value* pos = field(props, "Position")) m.position = pos->numberOr(0.0) / 1e6;
        m.positionAt = std::chrono::steady_clock::now();
        if (const json::Value* meta = field(props, "Metadata")) {
            m.title = str(*meta, "xesam:title");
            m.artist = str(*meta, "xesam:artist");
            m.album = str(*meta, "xesam:album");
            if (const json::Value* len = field(*meta, "mpris:length")) m.duration = len->numberOr(0.0) / 1e6;
            p.trackId = str(*meta, "mpris:trackid");
            p.artUrl = str(*meta, "mpris:artUrl");
            if (!p.artUrl.empty()) m.artId = hashId(p.artUrl);
        }
        return true;
    }

    void refresh() {
        json::Value names;
        std::vector<Player> players;
        if (callJson({ "busctl", "--user", "--json=short", "call", "org.freedesktop.DBus", "/org/freedesktop/DBus",
                       "org.freedesktop.DBus", "ListNames" }, names) &&
            names.type == json::Value::Type::Array) {
            for (const auto& n : names.arr) {
                if (n.type != json::Value::Type::String || n.str.rfind("org.mpris.MediaPlayer2.", 0) != 0 || !validBusName(n.str))
                    continue;
                Player p;
                if (readPlayer(n.str, p)) players.push_back(std::move(p));
            }
        } else if (!warned_) {
            warned_ = true;
            std::cerr << "[Média] A munkamenet D-Bus nem érhető el (busctl), a „most szól” nem működik.\n";
        }

        // Melyik lejátszó: ami épp szól (a legutóbbi előnyben), különben a legutóbbi, különben az első szüneteltetett
        const Player* pick = nullptr;
        for (const auto& p : players)
            if (p.info.playing && (!pick || p.name == lastActive_)) pick = &p;
        if (!pick)
            for (const auto& p : players)
                if (p.name == lastActive_) pick = &p;
        if (!pick)
            for (const auto& p : players)
                if (p.status == "Paused") { pick = &p; break; }

        std::lock_guard<std::mutex> lk(mutex_);
        if (pick) {
            info_ = pick->info;
            active_ = pick->name;
            activeStatus_ = pick->status;
            trackId_ = pick->trackId;
            artUrl_ = pick->artUrl;
            if (pick->info.playing) lastActive_ = pick->name;
        } else {
            info_ = Info{};
            active_.clear();
            activeStatus_.clear();
            trackId_.clear();
            artUrl_.clear();
        }
    }

    struct PendingLog {
        bool active = false;
        std::string app;
        std::string action;
        std::string beforeStatus;
    };

    void execute(const std::string& action, double value, PendingLog& logOut) {
        std::string dest, track, app, beforeStatus;
        bool wasPlaying = false;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            dest = active_;
            track = trackId_;
            app = info_.app;
            beforeStatus = activeStatus_;
            wasPlaying = info_.playing;
        }
        if (dest.empty()) return;
        const auto plan = planMprisMethod(action, wasPlaying);
        if (!plan.primaryMethod.empty()) {
            const bool ok = run({ "busctl", "--user", "call", dest, kPath, kPlayer, plan.primaryMethod });
            if (!ok && !plan.fallbackMethod.empty()) {
                run({ "busctl", "--user", "call", dest, kPath, kPlayer, plan.fallbackMethod });
            }
            if (action == "toggle" || action == "play" || action == "pause") {
                logOut = { true, app, action, beforeStatus };
            }
        } else if (action == "seek" && validObjectPath(track)) {
            const long long us = static_cast<long long>(std::max(0.0, value) * 1e6);
            run({ "busctl", "--user", "call", dest, kPath, kPlayer, "SetPosition", "ox", track, std::to_string(us) });
        }
    }

    void loop() {
        using clock = std::chrono::steady_clock;
        constexpr auto kPollInterval = std::chrono::milliseconds(1000);
        constexpr auto kPostCmdDelay = std::chrono::milliseconds(150);

        auto nextRefresh = clock::now();
        PendingLog pendingLog;

        while (running_) {
            std::vector<std::pair<std::string, double>> todo;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                todo.swap(pending_);
            }
            if (!todo.empty()) {
                for (const auto& [a, v] : todo) execute(a, v, pendingLog);
                // Nem blokkolva, ~150 ms múlva frissítünk, hogy a külső lejátszó (pl. Electron/Chromium)
                // frissíthesse a PlaybackStatus tulajdonságot; új parancs közben azonnal lefuthat.
                nextRefresh = clock::now() + kPostCmdDelay;
            }
            const auto now = clock::now();
            if (now >= nextRefresh) {
                refresh();
                if (pendingLog.active) {
                    std::string afterStatus;
                    {
                        std::lock_guard<std::mutex> lk(mutex_);
                        afterStatus = activeStatus_;
                    }
                    std::cout << formatMprisCommandLog(pendingLog.app, pendingLog.action,
                                                       pendingLog.beforeStatus, afterStatus)
                              << "\n" << std::flush;
                    pendingLog = {};
                }
                nextRefresh = clock::now() + kPollInterval;
            }
            if (!running_) break;
            if (wake_.exchange(false)) continue;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    std::atomic<bool> running_{false};
    std::atomic<bool> wake_{false};
    std::thread thread_;
    mutable std::mutex mutex_;
    Info info_;
    std::string active_, activeStatus_, trackId_, artUrl_;
    std::vector<std::pair<std::string, double>> pending_;
    // csak a lekérdező szál
    std::string lastActive_;
    std::map<std::string, std::string> identities_;
    bool warned_ = false;
};

} // namespace ee_analyzer::media
