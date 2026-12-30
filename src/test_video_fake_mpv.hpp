#pragma once
/**
 * @file test_video_fake_mpv.hpp
 * @brief Utánzott libmpv a videó tesztjeihez: a nyilvános felület (client.h) viselkedésének az a része, amelyre a mi kódunk
 *        épít. Nem lejátszó: filmet nem nyit meg, a jelenetet a fájlnév adja meg. A tesztprogram közvetlenül használja, a
 *        betöltő tesztjéhez ugyanebből készül a próba-DLL (test_video_fake_dll.cpp).
 *
 * Jelenetek a fájl nevében: "ismeretlen" (nem médiafájl), "nincsdekoder" (a kép kodekjéhez nincs dekóder), "ketsav" (az első
 * hangsáv nem játszható), "csakhang" (nincs kép), "sztereo" (kétcsatornás hang),
 * "feliratok" (négy felirat, a negyedik képes), minden más: rendes film, 5.1-es hanggal.
 */
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "mpv_api.hpp"

namespace fake {

struct Item {   // egy várakozó esemény a saját adatával
    aq_mpv::Event e{};
    aq_mpv::EventProperty prop{};
    aq_mpv::EventEndFile end{};
    aq_mpv::EventHook hook{};
    aq_mpv::EventStartFile start{};
    aq_mpv::EventCommand result{};
    aq_mpv::Node value{};
    aq_mpv::NodeList list{};
    char* key = const_cast<char*>("playlist_entry_id");
    std::string name, text;
    char* textPtr = nullptr;
    int flag = 0;
};

struct Mpv {
    std::mutex m;
    std::condition_variable cv;
    std::map<std::string, std::string> props, options;
    struct Watch { uint64_t id; int format; };
    std::map<std::string, Watch> watched;
    std::deque<std::unique_ptr<Item>> queue;
    std::unique_ptr<Item> current;   // a wait_event visszaadott eseménye a következő hívásig él
    std::vector<std::string> log;    // "set név=érték" és "cmd …", sorrendben
    void (*wake)(void*) = nullptr;
    void* wakeCtx = nullptr;
    bool initialized = false, destroyed = false;
    std::string loading;             // a horog visszajelzésére vár
    int64_t entry = 0, entries = 0;  // a mostani film (0: nincs) és az eddigi betöltések száma

    void push(std::unique_ptr<Item> i) {   // a zár alatt
        queue.push_back(std::move(i));
        cv.notify_all();
    }
    void notify() {
        void (*w)(void*) = nullptr;
        void* c = nullptr;
        { std::lock_guard<std::mutex> l(m); w = wake; c = wakeCtx; }
        if (w) w(c);
    }
    void changed(const std::string& name) {   // a zár alatt: esemény a megfigyelőnek
        const auto it = watched.find(name);
        if (it == watched.end()) return;
        auto i = std::make_unique<Item>();
        i->name = name;
        const std::string v = props.count(name) ? props[name] : "";
        i->e.id = aq_mpv::kPropertyChange;
        i->e.userdata = it->second.id;
        i->prop.format = it->second.format;
        i->text = v;
        i->flag = v == "yes";
        push(std::move(i));
    }
    void put(const std::string& name, const std::string& v) {   // a zár alatt
        const auto it = props.find(name);
        if (it != props.end() && it->second == v) return;
        props[name] = v;
        changed(name);
    }
    /** A kirajzolt kép állása: álló képnél egy kockát késik, mint a valódi (staleFrames). */
    int staleFrames = 0;
    bool slowSeek = false;           // a tekerés még úton van: sem az új hely, sem a jelzés nem jön meg
    void geometry(bool seek) {
        if (seek && staleFrames > 0) { --staleFrames; return; }
        props["video-out-params/rotate"] = props["video-rotate"].empty() ? "0" : props["video-rotate"];
        const std::string c = props["video-crop"];
        props["video-out-params/w"] = "1920";
        props["video-out-params/h"] = "1080";
        props["video-out-params/crop-w"] = c.empty() ? "1920" : c.substr(0, c.find('x'));
        props["video-out-params/crop-h"] = c.empty() ? "1080" : c.substr(c.find('x') + 1, c.find('+') - c.find('x') - 1);
    }
    void simple(int id, uint64_t userdata = 0, int error = 0) {
        auto i = std::make_unique<Item>();
        i->e.id = id;
        i->e.userdata = userdata;
        i->e.error = error;
        push(std::move(i));
    }
    /** A loadfile válasza: a betöltés azonosítója. */
    void loadReply(uint64_t userdata) {
        auto i = std::make_unique<Item>();
        i->e.id = aq_mpv::kCommandReply;
        i->e.userdata = userdata;
        i->value.format = aq_mpv::kInt64;
        i->value.u.int64 = entries;
        i->list = { 1, &i->value, &i->key };
        i->result.result.format = aq_mpv::kNodeMap;
        i->result.result.u.list = &i->list;
        push(std::move(i));
    }
    /** A mostani film vége. */
    void endFile(int reason, int error = 0) {
        auto i = std::make_unique<Item>();
        i->e.id = aq_mpv::kEndFile;
        i->end.entryId = std::exchange(entry, 0);
        i->end.reason = reason;
        i->end.error = error;
        push(std::move(i));
    }
    void track(int i, const char* type, const char* codec, int id, bool def) {
        const std::string t = "track-list/" + std::to_string(i) + "/";
        props[t + "type"] = type;
        props[t + "codec"] = codec;
        props[t + "id"] = std::to_string(id);
        props[t + "default"] = def ? "yes" : "no";
        props[t + "selected"] = "no";
        if (std::string(type) == "video") { props[t + "demux-w"] = "3840"; props[t + "demux-h"] = "2160"; props[t + "demux-fps"] = "24"; }
        props[t + "demux-channel-count"] = std::string(type) == "audio" ? "6" : "";
        props.erase(t + "external");
        props.erase(t + "external-filename");
    }
    /** Külön hangfájl ("nemjatszhato" a nevében: nincs hozzá dekóder); hamis: nincs ilyen fájl, vagy nem hang ("nemhang"). */
    bool extraAudio(const std::string& path) {
        if (path.find("nemhang") != std::string::npos || !std::ifstream(std::filesystem::path(std::u8string(path.begin(), path.end())))) return false;
        const int n = std::atoi(props["track-list/count"].c_str());
        int id = 0;
        for (int i = 0; i < n; ++i) if (props["track-list/" + std::to_string(i) + "/type"] == "audio") id = std::max(id, std::atoi(props["track-list/" + std::to_string(i) + "/id"].c_str()));
        track(n, "audio", path.find("nemjatszhato") != std::string::npos ? "dst" : "aac", id + 1, false);
        props["track-list/" + std::to_string(n) + "/external"] = "yes";
        props["track-list/" + std::to_string(n) + "/external-filename"] = path;
        props["track-list/count"] = std::to_string(n + 1);
        return true;
    }
    std::vector<std::string> taken;   // ezeket az eszközöket más program kizárólagosan fogja: ott a film hangja nem nyílik meg
    /** Az eszközt elvették a film alól: a libmpv a hangsávot is elengedi, a kép megy tovább. Ha már a nyitás sem megy, a sávot be sem jelenti (mérve, 0.42.0). */
    void loseSound(std::vector<std::string> devices) {
        { std::lock_guard<std::mutex> l(m); taken = std::move(devices); select(); }
        notify();
    }
    /** A választott sávok a "vid", "aid", "sid" szerint; dekóder nélküli sáv nem lehet az. */
    void select() {
        for (const char* k : { "audio", "sub", "video" }) {
            const std::string want = props[k[0] == 'a' ? "aid" : k[0] == 's' ? "sid" : "vid"];
            std::string id, codec;
            for (int i = 0; i < std::atoi(props["track-list/count"].c_str()); ++i) {
                const std::string t = "track-list/" + std::to_string(i) + "/";
                if (props[t + "type"] != k) continue;
                props[t + "selected"] = "no";
                const bool can = std::string(k) == "sub" || props["decoder-list"].find("\"codec\":\"" + props[t + "codec"] + "\"") != std::string::npos;
                if (want == "no" || !id.empty() || !can || (want != "auto" && !want.empty() && want != props[t + "id"])) continue;
                id = props[t + "id"];
                codec = props[t + "codec"];
                props[t + "selected"] = "yes";
            }
            if (*k == 'a' && !id.empty() && std::find(taken.begin(), taken.end(), props["audio-device"]) != taken.end()) {
                id.clear();
                codec.clear();
                props["aid"] = "no";
            }
            put(std::string("current-tracks/") + k + "/codec", codec);
            put(std::string("current-tracks/") + k + "/id", id);
        }
    }
    void load(const std::string& path) {   // a zár alatt
        const auto has = [&](const char* s) { return path.find(s) != std::string::npos; };
        if (has("ismeretlen")) { endFile(aq_mpv::kError, aq_mpv::kUnknownFormat); return; }
        if (path.find("://") == std::string::npos && !std::ifstream(std::filesystem::path(std::u8string(path.begin(), path.end())))) {
            endFile(aq_mpv::kError, aq_mpv::kLoadingFailed);
            return;
        }
        loading = path;
        int n = 0;
        if (!has("csakhang")) track(n++, "video", has("nincsdekoder") ? "vvc" : "h264", 1, true);
        if (has("ketsav")) track(n++, "audio", "truehd", 1, true);
        track(n++, "audio", "ac3", has("ketsav") ? 2 : 1, !has("ketsav"));
        track(n++, "sub", "subrip", 1, true);
        track(n++, "sub", "ass", 2, false);
        if (has("feliratok")) { track(n++, "sub", "webvtt", 3, false); track(n++, "sub", "hdmv_pgs_subtitle", 4, false); }
        for (int i = 0; i < n; ++i) { const std::string t = "track-list/" + std::to_string(i) + "/"; props[t + "lang"] = props[t + "title"] = ""; }
        if (has("nyelvek")) {   // hang: angol, magyar, magyar narrátor; felirat: angol, magyar
            track(n, "audio", "ac3", 2, false);
            track(n + 1, "audio", "ac3", 3, false);
            n += 2;
            int a = 0, s = 0;
            for (int i = 0; i < n; ++i) {
                const std::string t = "track-list/" + std::to_string(i) + "/";
                if (props[t + "type"] == "audio") { props[t + "lang"] = a ? "hun" : "eng"; props[t + "title"] = a == 2 ? "Narrátor" : ""; ++a; }
                if (props[t + "type"] == "sub") props[t + "lang"] = s++ ? "hun" : "eng";
            }
        }
        props["track-list/count"] = std::to_string(n);
        if (!props["audio-files"].empty()) extraAudio(props["audio-files"]);   // ha nem nyitható meg, a libmpv nélküle folytatja
        props["duration"] = "3600.000";
        props["chapters"] = "2";
        props["chapter-list/0/time"] = "0";
        props["chapter-list/0/title"] = "Eleje";
        props["chapter-list/1/time"] = "600.5";
        props["chapter-list/1/title"] = "Közepe";
        props["width"] = "1920";
        props["height"] = "1080";
        props["container-fps"] = "23.976";
        props["file-format"] = "mkv";
        props["file-size"] = "5000000000";
        auto i = std::make_unique<Item>();
        i->e.id = aq_mpv::kHook;
        i->hook.id = 77;
        i->name = "on_preloaded";
        push(std::move(i));
    }
    void loaded() {   // a horog után, a zár alatt
        if (loading.empty()) return;
        const bool picture = loading.find("csakhang") == std::string::npos, two = loading.find("sztereo") != std::string::npos;
        loading.clear();
        select();
        if (picture && props["track-list/0/selected"] == "yes") { props["video-params/w"] = "1920"; props["video-params/gamma"] = "bt.1886"; }
        geometry(false);
        put("time-pos", props["start"]);
        props["audio-params/channel-count"] = two ? "2" : "6";
        put("audio-params/channels", two ? "stereo" : "5.1(side)");
        put("eof-reached", "no");
        simple(aq_mpv::kPlaybackRestart);
    }
    void command(std::vector<std::string> a, uint64_t reply) {   // a zár alatt
        std::string s = "cmd";
        for (const auto& x : a) s += " " + x;
        log.push_back(s);
        int error = 0;
        if (a[0] == "loadfile") {   // a válasz után jön a régi film vége, aztán az új
            props.erase("video-params/w");
            ++entries;
            if (reply) loadReply(std::exchange(reply, 0));
            if (entry) endFile(aq_mpv::kStop);
            entry = entries;
            auto i = std::make_unique<Item>();
            i->e.id = aq_mpv::kStartFile;
            i->start.entryId = entry;
            push(std::move(i));
            load(a[1]);
        }
        else if (a[0] == "stop") { loading.clear(); endFile(aq_mpv::kStop); }
        else if (a[0] == "seek" && slowSeek) {}
        else if (a[0] == "seek") {
            const double to = std::atof(a[1].c_str()) + (a.size() > 2 && a[2].rfind("relative", 0) == 0 ? std::atof(props["time-pos"].c_str()) : 0.0);
            put("time-pos", std::to_string(to));
            put("eof-reached", "no");
            geometry(true);
            simple(aq_mpv::kPlaybackRestart);
        } else if (a[0] == "set") {
            put(a[1], a[2]);
            if (a[1] == "aid") select();
        } else if (a[0] == "change-list" && a[2] == "clr") {
            put(a[1], "");
        } else if (a[0] == "change-list" && a[2] == "append") {
            put(a[1], (props[a[1]].empty() ? "" : props[a[1]] + "|") + a[3]);
        } else if (a[0] == "audio-add") {
            if (!extraAudio(a[1])) error = -12;
            else { props["aid"] = props["track-list/" + std::to_string(std::atoi(props["track-list/count"].c_str()) - 1) + "/id"]; select(); }
        } else if (a[0] == "audio-remove") {
            for (int i = 0; i < std::atoi(props["track-list/count"].c_str()); ++i)
                if (const std::string t = "track-list/" + std::to_string(i) + "/"; props[t + "type"] == "audio" && props[t + "id"] == a[1]) props[t + "type"] = "torolt";
            select();
        } else if (a[0] == "screenshot-to-file") {
            if (!(std::ofstream(std::filesystem::path(std::u8string(a[1].begin(), a[1].end()))) << "png")) error = -1;
        }
        if (reply) simple(aq_mpv::kCommandReply, reply, error);
    }
    // ---- a tesztnek
    std::string get(const std::string& k) { std::lock_guard<std::mutex> l(m); return props.count(k) ? props[k] : ""; }
    /** A rajzolókörnyezet megszűnt a film alatt: a valódi libmpv ilyenkor hibával zárja le a filmet. */
    void outputGone() { { std::lock_guard<std::mutex> l(m); endFile(aq_mpv::kError, -15); } notify(); }
    void change(const std::string& k, const std::string& v) {
        {
            std::lock_guard<std::mutex> l(m);
            // keep-open: a valódi a film végén magától is szünetre vált, hacsak ki nincs kapcsolva
            if (k == "eof-reached" && v == "yes" && options["keep-open"] == "yes" && options["keep-open-pause"] != "no") put("pause", "yes");
            put(k, v);
        }
        notify();
    }
    int count(const std::string& start) {
        std::lock_guard<std::mutex> l(m);
        int n = 0;
        for (const auto& s : log) n += s.rfind(start, 0) == 0;
        return n;
    }
    /** Az első olyan bejegyzés helye a from-tól, amely így kezdődik (-1: nincs). */
    int at(const std::string& start, int from = 0) {
        std::lock_guard<std::mutex> l(m);
        for (size_t i = static_cast<size_t>(std::max(0, from)); i < log.size(); ++i) if (log[i].rfind(start, 0) == 0) return static_cast<int>(i);
        return -1;
    }
};

inline Mpv* last = nullptr;              // a legutóbb létrehozott példány (a teszt végéig nem szabadul fel)
inline unsigned long version = 2ul << 16 | 5;

inline Mpv* of(aq_mpv::Handle* h) { return reinterpret_cast<Mpv*>(h); }

inline unsigned long client_api_version() { return version; }
inline const char* error_string(int e) { return e < 0 ? "utánzott hiba" : "siker"; }
inline void freeText(void* p) { std::free(p); }
inline aq_mpv::Handle* create() {
    last = new Mpv;
    last->props["decoder-list"] = R"([{"codec":"h264","driver":"h264"},{"codec":"ac3","driver":"ac3"},{"codec":"aac","driver":"aac"}])";
    last->props["audio-device-list"] = R"([{"name":"auto","description":"Autoselect device"},{"name":"wasapi/{aaaa-1111}","description":"Hangszoro"}])";
    last->props["af"] = "";
    last->props["sub-font"] = "sans-serif";
    last->props["sub-font-size"] = "48";
    last->props["sub-border-size"] = "1.65";
    return reinterpret_cast<aq_mpv::Handle*>(last);
}
inline int initialize(aq_mpv::Handle* h) { of(h)->initialized = true; return 0; }
inline void terminate_destroy(aq_mpv::Handle* h) { of(h)->destroyed = true; }
inline int set_option_string(aq_mpv::Handle* h, const char* k, const char* v) { of(h)->options[k] = v; return 0; }
inline int set_property_string(aq_mpv::Handle* h, const char* k, const char* v) {
    Mpv* p = of(h);
    {
        std::lock_guard<std::mutex> l(p->m);
        p->log.push_back(std::string("set ") + k + "=" + v);
        const auto other = p->props.find(!strcmp(k, "sid") ? "secondary-sid" : !strcmp(k, "secondary-sid") ? "sid" : "-");
        if (other != p->props.end() && other->second == v && std::atoi(v) > 0) return -10;   // a sáv már a másik helyen van
        p->put(k, v);
        if ((!strcmp(k, "aid") || !strcmp(k, "sid")) && p->props.count("video-params/w")) p->select();
    }
    p->notify();
    return 0;
}
inline char* get_property_string(aq_mpv::Handle* h, const char* k) {
    Mpv* p = of(h);
    std::lock_guard<std::mutex> l(p->m);
    const auto it = p->props.find(k);
    if (it == p->props.end()) return nullptr;
    char* s = static_cast<char*>(std::malloc(it->second.size() + 1));
    std::memcpy(s, it->second.c_str(), it->second.size() + 1);
    return s;
}
inline int get_property_async(aq_mpv::Handle* h, uint64_t id, const char* k, int format) {
    Mpv* p = of(h);
    {
        std::lock_guard<std::mutex> l(p->m);
        auto i = std::make_unique<Item>();
        i->name = k;
        i->text = p->props.count(k) ? p->props[k] : "";
        i->e.id = aq_mpv::kGetPropertyReply;
        i->e.userdata = id;
        i->e.error = p->props.count(k) ? 0 : -10;
        i->prop.format = p->props.count(k) ? format : 0;
        p->push(std::move(i));
    }
    p->notify();
    return 0;
}
inline int command_async(aq_mpv::Handle* h, uint64_t id, const char** a) {
    std::vector<std::string> v;
    for (; *a; ++a) v.emplace_back(*a);
    { std::lock_guard<std::mutex> l(of(h)->m); of(h)->command(v, id); }
    of(h)->notify();
    return 0;
}
inline int command(aq_mpv::Handle* h, const char** a) { return command_async(h, 0, a); }
inline int observe_property(aq_mpv::Handle* h, uint64_t id, const char* k, int format) {
    std::lock_guard<std::mutex> l(of(h)->m);
    of(h)->watched[k] = { id, format };
    return 0;
}
inline aq_mpv::Event* wait_event(aq_mpv::Handle* h, double seconds) {
    static aq_mpv::Event none{};
    Mpv* p = of(h);
    std::unique_lock<std::mutex> l(p->m);
    p->cv.wait_for(l, std::chrono::duration<double>(seconds), [p] { return !p->queue.empty(); });
    if (p->queue.empty()) return &none;
    p->current = std::move(p->queue.front());
    p->queue.pop_front();
    Item& i = *p->current;
    i.textPtr = i.text.data();
    i.prop.name = i.hook.name = i.name.c_str();
    i.prop.data = i.prop.format == aq_mpv::kFlag ? static_cast<void*>(&i.flag) : i.prop.format == aq_mpv::kString ? static_cast<void*>(&i.textPtr) : nullptr;
    if (i.e.id == aq_mpv::kPropertyChange || i.e.id == aq_mpv::kGetPropertyReply) i.e.data = &i.prop;
    else if (i.e.id == aq_mpv::kEndFile) i.e.data = &i.end;
    else if (i.e.id == aq_mpv::kCommandReply) i.e.data = &i.result;
    else if (i.e.id == aq_mpv::kStartFile) i.e.data = &i.start;
    else if (i.e.id == aq_mpv::kHook) i.e.data = &i.hook;
    return &i.e;
}
inline int hook_add(aq_mpv::Handle*, uint64_t, const char*, int) { return 0; }
inline int hook_continue(aq_mpv::Handle* h, uint64_t id) {
    if (id != 77) return -1;
    { std::lock_guard<std::mutex> l(of(h)->m); of(h)->log.push_back("horog kész"); of(h)->loaded(); }
    of(h)->notify();
    return 0;
}
inline void set_wakeup_callback(aq_mpv::Handle* h, void (*fn)(void*), void* ctx) {
    std::lock_guard<std::mutex> l(of(h)->m);
    of(h)->wake = fn;
    of(h)->wakeCtx = ctx;
}
// ---- rajzolófelület: csak létezik; a képet nem utánozza
inline int render_context_create(aq_mpv::RenderContext** r, aq_mpv::Handle*, aq_mpv::RenderParam*) { *r = nullptr; return -18; }
inline void render_context_set_update_callback(aq_mpv::RenderContext*, void (*)(void*), void*) {}
inline uint64_t render_context_update(aq_mpv::RenderContext*) { return 0; }
inline int render_context_render(aq_mpv::RenderContext*, aq_mpv::RenderParam*) { return 0; }
inline void render_context_free(aq_mpv::RenderContext*) {}

inline aq_mpv::Api api() {
    aq_mpv::Api a;
    a.client_api_version = client_api_version;
    a.error_string = error_string;
    a.free = freeText;
    a.create = create;
    a.initialize = initialize;
    a.terminate_destroy = terminate_destroy;
    a.set_option_string = set_option_string;
    a.command = command;
    a.command_async = command_async;
    a.set_property_string = set_property_string;
    a.get_property_string = get_property_string;
    a.get_property_async = get_property_async;
    a.observe_property = observe_property;
    a.wait_event = wait_event;
    a.hook_add = hook_add;
    a.hook_continue = hook_continue;
    a.set_wakeup_callback = set_wakeup_callback;
    a.render_context_create = render_context_create;
    a.render_context_set_update_callback = render_context_set_update_callback;
    a.render_context_update = render_context_update;
    a.render_context_render = render_context_render;
    a.render_context_free = render_context_free;
    return a;
}

} // namespace fake
