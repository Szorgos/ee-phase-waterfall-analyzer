#pragma once
/**
 * @file library_bridge.hpp
 * @brief A zenetár bekötése a WebSocket-hídba (2.x), a Linuxos és a Windows-os motor közös kódja.
 *
 * Üzenetek (a protokoll leírása: docs/remote-api.md, „Zenetár”):
 *   library_info                         -> library (a mappák listája csak helyi kliensnek)
 *   library_set_roots {roots:[…]}        csak helyi kliens: a zenei mappák beállítása, mentés, újrabejárás -> library
 *   library_rescan                       csak helyi kliens -> library
 *   library_albums {offset, limit}       -> library_albums
 *   library_album {id}                   -> library_album (ismeretlen azonosítónál library_error)
 *   library_folder {id}                  -> library_folder (üres azonosító: a beállított mappák)
 *   library_play {id}                    egy szám lejátszása azonosító alapján (egytételes sor) -> player_result
 * A borító (library_art) a hídban van (base64).
 *
 * Lejátszási sor (3b, 3c; a hálózatról is, mert csak azonosítók utaznak). A forrás (source): "album" / "folder"
 * (id), "playlist" (id), "queue" (a mostani sor), "tracks" (ids:[…]).
 *   queue_play {source…, start}          új sor, lejátszás a start azonosítójú számtól -> queue (hibánál queue_result)
 *   queue_get                            -> queue
 *   queue_jump {index}                   -> queue
 *   queue_add {source…, next}            a hallott tétel után (next: true) vagy a végére -> queue
 *   queue_remove {index}, queue_move {from, to}, queue_clear                       -> queue
 *   queue_repeat {mode: off|all|one}, queue_shuffle {on}                            -> queue
 *   A következő / előző a meglévő "media" paranccsal; az állapotüzenet "queue" mezője: {rev, index, count, repeat,
 *   shuffle}.
 * Lejátszási listák (3c):
 *   playlist_list                        -> playlists {rev, items:[{id, name, count, duration, created, updated}]}
 *   playlist_get {id}                    -> playlist {id, name, …, items:[{…, available}]}
 *   playlist_create {name, source…?}     -> playlist (a forrás nélkül üres lista)
 *   playlist_rename {id, name}, playlist_delete {id}                               -> playlist, illetve playlists
 *   playlist_add {id, source…, position?}, playlist_remove {id, indices:[…]}, playlist_move {id, from, to} -> playlist
 *   Hibánál playlist_result {ok:false, error}; az állapotüzenet "playlists" mezője: {rev, count, stats}.
 * Okos listák (3c2; a szabályok: smart_lists.hpp):
 *   playlist_create {name, rules}        -> playlist (smart: true, rules; a tartalom minden lekéréskor számolódik)
 *   playlist_update {id, name?, rules?}  -> playlist (a rules csak okos listánál)
 *   Okos listához kézzel nem adható és nem törölhető szám ("smart" hiba). A "stats" a lejátszási napló változásainak
 *   száma: ha nő, az okos listák tartalma változhatott.
 * A szóló tételről (attachPlayback):
 *   loop_set {a, b?}                     egy részlet ismétlése, másodpercben; b nélkül csak az A pont, a: -1: vége. Állapot: "loop"
 *   stop_after {mode: off|item|time, minutes}  megállás a tétel végén, illetve minutes perc múlva. Állapot: "stopAfter"
 *   stop_after {mode: item, only: true}  a most szóló film után nem indul a következő rész; csak erre a filmre szól, a "stopAfter"-ben nem látszik
 *   marks_get {id}, mark_add {id, t, title}, mark_rename {id, n, title}, mark_remove {id, n}
 *                                        -> marks {id, items:[{n, t, title}][, error]}; film jelölése távolról csak rendszergazdának
 */
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <cstdio>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

#include "file_player.hpp"
#include "film_folder.hpp"
#include "marks.hpp"
#include "mini_json.hpp"
#include "music_library.hpp"
#include "phone_cache.hpp"
#include "play_queue.hpp"
#include "play_stats.hpp"
#include "playlists.hpp"
#include "smart_lists.hpp"
#include "video_controller.hpp"
#include "video_types.hpp"
#include "ws_bridge.hpp"

namespace ee_analyzer::library {

inline std::string utf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
inline std::filesystem::path fromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
inline bool isTraversalSegment(const std::string& seg) {
    std::string dec;
    for (size_t i = 0; i < seg.size(); ++i) {
        if (seg[i] == '%' && i + 2 < seg.size()) {
            char h1 = seg[i + 1], h2 = seg[i + 2];
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int v1 = hexVal(h1), v2 = hexVal(h2);
            if (v1 >= 0 && v2 >= 0) {
                dec += static_cast<char>((v1 << 4) | v2);
                i += 2;
                continue;
            }
        }
        dec += seg[i];
    }
    return dec == ".." || dec == "." || seg == ".." || seg == ".";
}

inline bool hasPathTraversal(const std::string& path) {
    size_t start = 0;
    while (start < path.size()) {
        while (start < path.size() && (path[start] == '/' || path[start] == '\\')) ++start;
        if (start >= path.size()) break;
        size_t end = start;
        while (end < path.size() && path[end] != '/' && path[end] != '\\') ++end;
        if (isTraversalSegment(path.substr(start, end - start))) return true;
        start = end;
    }
    return false;
}

/** A mentett mappalista ({"roots":[…]}) olvasása; üres: nincs mentve. */
inline std::vector<std::string> parseRootsDoc(const std::string& doc) {
    std::vector<std::string> out;
    json::Value v;
    if (doc.empty() || !json::parse(doc, v)) return out;
    if (const json::Value* r = v.get("roots"); r && r->type == json::Value::Type::Array)
        for (const auto& e : r->arr)
            if (e.type == json::Value::Type::String && !e.str.empty()) out.push_back(e.str);
    return out;
}

/**
 * Induló mappalista: a mentett lista, akkor is, ha a felhasználó üresre törölte ({"roots":[]});
 * az alapértelmezett zenei mappa csak akkor, ha még soha nem volt mentve (nincs/hibás a fájl).
 */
inline std::vector<std::string> startupRoots(const std::string& doc, const std::string& defaultDir) {
    json::Value v;
    if (!doc.empty() && json::parse(doc, v))
        if (const json::Value* r = v.get("roots"); r && r->type == json::Value::Type::Array) return parseRootsDoc(doc);
    std::vector<std::string> out;
    if (!defaultDir.empty()) out.push_back(defaultDir);
    return out;
}

inline std::string rootsDoc(const std::vector<std::string>& roots) {
    std::string s = "{\"roots\":[";
    for (size_t i = 0; i < roots.size(); ++i) s += (i ? ",\"" : "\"") + media::jsonEscape(roots[i]) + "\"";
    return s + "]}";
}

/**
 * A queue_play forrása a zenetárból: album (lemez / sorszám szerint), mappa (a benne lévő számok, almappák nélkül),
 * vagy azonosítók listája (az ismeretlenek kimaradnak). start: a kezdő szám indexe (a startId alapján, különben 0).
 */
inline std::vector<player::QueueItem> queueSource(const Index& idx, const std::string& source, const std::string& id,
                                                  const std::vector<std::string>& ids, const std::string& startId,
                                                  size_t& start) {
    std::vector<player::QueueItem> items;
    auto add = [&](size_t t) { if (items.size() < player::PlayQueue::kMaxItems) items.push_back(queueItem(idx.tracks[t])); };
    if (source == "album") {
        if (auto it = idx.albumById.find(id); it != idx.albumById.end())
            for (size_t t : idx.albums[it->second].tracks) add(t);
    } else if (source == "folder") {
        // CUE-s lemez: a számai szólnak; ha a felhasználó a nagy fájlt indítja, a számai helyett az, egyben
        std::string whole;
        if (auto s = idx.trackById.find(startId); s != idx.trackById.end() && idx.tracks[s->second].whole) whole = idx.tracks[s->second].path;
        if (auto it = idx.folderById.find(id); it != idx.folderById.end())
            for (size_t t : idx.folders[it->second].tracks) {
                const Track& tr = idx.tracks[t];
                if (tr.whole ? tr.path == whole : whole.empty() || tr.audioPath != whole) add(t);
            }
    } else if (source == "tracks") {
        for (const auto& tid : ids)
            if (auto it = idx.trackById.find(tid); it != idx.trackById.end()) add(it->second);
    }
    start = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (!startId.empty() && items[i].id == startId) { start = i; break; }
    return items;
}

/** Egy lista tartalma: a tárolt számok, okos listánál a szabályok szerint most kiszámolva. */
inline std::vector<player::QueueItem> listItems(const player::Playlist& p, MusicLibrary& lib, const player::PlayStats& stats) {
    if (!p.smart) return p.items;
    json::Value v;
    SmartRules r;
    std::string e;
    if (!json::parse(p.rules, v) || !parseSmartRules(v, r, e)) return {};
    return evaluateSmart(r, *lib.snapshot(), stats.snapshot(), static_cast<int64_t>(std::time(nullptr)));
}

/**
 * Az üzenet forrásának tételei: a zenetárból (album, folder, tracks), egy listából (playlist) vagy a mostani sorból
 * (queue). start: a "start" azonosítójú tétel indexe (különben 0).
 * Videó (videos nem null): "files" + "paths" a helyben megnyitott fájlok (útvonal a hálózatról nem jöhet), "videos" + "ids"
 * a már ismertek és a zenetár filmjei, a saját gépről vagy rendszergazda jogú eszközről; "url" + "url" egy http(s) cím, helyből. error: az első hiba ("remote", "file", "not_video",
 * "unknown", "no_video", "full", "bad_url"). guest: nem rendszergazda távoli eszköz, filmet nem
 * indíthat ("remote").
 */
inline std::vector<player::QueueItem> messageItems(const json::Value& msg, MusicLibrary& lib, player::PlayQueue& queue,
                                                   player::PlaylistStore& lists, const player::PlayStats& stats,
                                                   size_t& start, player::VideoStore* videos = nullptr,
                                                   bool remote = true, std::string* error = nullptr, bool guest = true) {
    auto str = [&](const char* k) { const json::Value* v = msg.get(k); return v ? v->stringOr("") : std::string(); };
    const std::string source = str("source"), startId = str("start");
    std::vector<player::QueueItem> items;
    start = 0;
    if (source == "playlist") {
        player::Playlist p;
        if (lists.get(str("id"), p)) items = listItems(p, lib, stats);
    } else if (source == "queue") {
        items = queue.items();
    } else if (source == "files" || source == "videos") {
        const bool files = source == "files";
        std::string first = !videos ? "no_video" : (files ? remote : guest) ? "remote" : "";
        if (const json::Value* a = msg.get(files ? "paths" : "ids"); first.empty() && a && a->type == json::Value::Type::Array)
            for (const auto& v : a->arr) {
                player::QueueItem it;
                std::string e = "unknown";
                if (items.size() >= 1000) { if (first.empty()) first = "full"; break; }
                if (files ? videos->add(v.stringOr(""), it, &e) : videos->item(v.stringOr(""), it)) items.push_back(std::move(it));
                else if (first.empty()) first = e;
            }
        if (error) *error = first;
    } else if (source == "url") {
        player::QueueItem it;
        std::string e = !videos ? "no_video" : remote ? "remote" : "";   // hálózati címet is csak ennek a gépnek az ablaka adhat
        if (e.empty() && videos->addUrl(str("url"), it, &e)) items.push_back(std::move(it));
        if (error) *error = e;
    } else if (source == "phone_track") {
        player::QueueItem it;
        it.id = str("track_id").empty() ? str("id") : str("track_id");
        it.title = str("title").empty() ? "Phone Track" : str("title");
        it.artist = str("artist");
        it.album = str("album");
        const json::Value* durV = msg.get("duration");
        it.duration = durV ? durV->numberOr(0.0) : 0.0;
        if (!it.id.empty()) items.push_back(std::move(it));
    } else if (source == "phone_tracks") {
        if (const json::Value* arr = msg.get("items"); arr && arr->type == json::Value::Type::Array) {
            for (const auto& el : arr->arr) {
                if (items.size() >= player::PlayQueue::kMaxItems) break;
                auto s = [](const json::Value& o, const char* k) {
                    const json::Value* x = o.get(k); return x ? x->stringOr("") : std::string();
                };
                player::QueueItem it;
                it.id = s(el, "id");
                it.title = s(el, "title").empty() ? "Phone Track" : s(el, "title");
                it.artist = s(el, "artist");
                it.album = s(el, "album");
                const json::Value* durV = el.get("duration");
                it.duration = durV ? durV->numberOr(0.0) : 0.0;
                if (!it.id.empty() && it.id.size() <= 64) items.push_back(std::move(it));
            }
        }
    } else {
        std::vector<std::string> ids;
        if (const json::Value* a = msg.get("ids"); a && a->type == json::Value::Type::Array)
            for (const auto& e : a->arr)
                if (e.type == json::Value::Type::String && !e.str.empty() && e.str.size() <= 64 &&
                    ids.size() < player::PlayQueue::kMaxItems)
                    ids.push_back(e.str);
        return queueSource(*lib.snapshot(), source, str("id"), ids, startId, start);
    }
    for (size_t i = 0; i < items.size(); ++i)
        if (!startId.empty() && items[i].id == startId) { start = i; break; }
    return items;
}

/**
 * Egyetlen film indítása: ha a film a zenetárban van, a mappájának többi filmje is a sorba kerül, sorrendben (start: a kért film). Nagy
 * mappából a film körüli kMaxFolderFilms darab. false: nincs a zenetárban, vagy egyedül van; ilyenkor nem változik semmi.
 */
inline constexpr size_t kMaxFolderFilms = 1000;
inline bool addFolderFilms(const Index& idx, const player::VideoStore& videos, std::vector<player::QueueItem>& items, size_t& start) {
    const auto v = idx.videoById.find(items[0].id);
    if (v == idx.videoById.end()) return false;
    for (const Folder& f : idx.folders) {
        const auto me = std::find(f.videos.begin(), f.videos.end(), v->second);
        if (me == f.videos.end()) continue;
        const size_t at = static_cast<size_t>(me - f.videos.begin());
        const auto [first, last] = player::windowAround(f.videos.size(), at, kMaxFolderFilms);
        std::vector<player::QueueItem> all;
        for (size_t i = first; i < last; ++i) {
            player::QueueItem it;
            if (i == at) { start = all.size(); all.push_back(items[0]); }
            else if (videos.item(idx.videos[f.videos[i]].id, it)) { it.beside = true; all.push_back(std::move(it)); }
        }
        if (all.size() < 2) return false;
        items = std::move(all);
        return true;
    }
    return false;
}

inline std::string playlistsJson(const player::PlaylistStore& lists, MusicLibrary& lib, const player::PlayStats& stats) {
    std::string s = "{\"type\":\"playlists\",\"rev\":" + std::to_string(lists.rev()) + ",\"items\":[";
    const auto all = lists.all();
    for (size_t i = 0; i < all.size(); ++i) {
        const auto& l = all[i];
        const auto items = listItems(l, lib, stats);
        double dur = 0.0;
        for (const auto& it : items) dur += it.duration;
        char d[32];
        std::snprintf(d, sizeof(d), "%.3f", dur);
        s += (i ? ",{" : "{") + std::string("\"id\":\"") + media::jsonEscape(l.id) + "\",\"name\":\"" +
             media::jsonEscape(l.name) + "\",\"smart\":" + (l.smart ? "true" : "false") + ",\"count\":" +
             std::to_string(items.size()) + ",\"duration\":" + d + ",\"created\":" + std::to_string(l.created) +
             ",\"updated\":" + std::to_string(l.updated) + "}";
    }
    return s + "]}";
}

/**
 * Egy lista a számaival (okos listánál a szabályokkal is); available: a szám megvan-e a zenetárban (bejárás közben a
 * régi index szerint).
 */
inline std::string playlistJson(const player::Playlist& l, const std::vector<player::QueueItem>& items, const Index& idx,
                                bool scanning, const MusicLibrary* lib = nullptr,
                                player::PhoneCache* phoneCache = nullptr, bool hasRemoteClient = false) {
    std::string s = "{\"type\":\"playlist\",\"id\":\"" + media::jsonEscape(l.id) + "\",\"name\":\"" +
                    media::jsonEscape(l.name) + "\",\"smart\":" + (l.smart ? "true" : "false");
    if (l.smart) {
        // a tárolt szabályok újra ellenőrizve, egységes alakban (a playlists.json kézzel is szerkeszthető)
        json::Value v;
        SmartRules r;
        std::string e;
        s += ",\"rules\":" + (json::parse(l.rules, v) && parseSmartRules(v, r, e) ? smartRulesJson(r) : std::string("null"));
    }
    s += ",\"created\":" + std::to_string(l.created) + ",\"updated\":" + std::to_string(l.updated) + ",\"scanning\":" +
         (scanning ? "true" : "false") + ",\"items\":[";
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        char d[32];
        std::snprintf(d, sizeof(d), "%.3f", it.duration);
        bool avail = false;
        std::string src = "library";
        bool matched = false;
        bool cached = false;

        if (it.id.rfind("p_", 0) == 0) {
            src = "phone";
            std::string matchId;
            if (lib && lib->matchLocalTrack(it.title, it.artist, it.duration, matchId)) {
                matched = true;
                avail = true;
                std::string matchPath;
                if (phoneCache && lib->trackPath(matchId, matchPath)) {
                    phoneCache->setAlias(it.id, matchPath);
                }
            } else if (phoneCache && phoneCache->hasTrack(it.id)) {
                cached = true;
                avail = true;
            } else if (hasRemoteClient) {
                avail = true;
            } else {
                avail = false;
            }
        } else {
            avail = (idx.trackById.count(it.id) > 0);
        }

        s += (i ? ",{" : "{") + std::string("\"id\":\"") + media::jsonEscape(it.id) + "\",\"title\":\"" +
             media::jsonEscape(it.title) + "\",\"artist\":\"" + media::jsonEscape(it.artist) + "\",\"album\":\"" +
             media::jsonEscape(it.album) + "\",\"duration\":" + d + ",\"available\":" +
             (avail ? "true" : "false") + ",\"source\":\"" + src + "\"" +
             (matched ? ",\"matched\":true" : "") +
             (cached ? ",\"cached\":true" : "") + "}";
    }
    return s + "]}";
}

/** Részlet ismétlése, időzített megállás és jelölések a hídon (az üzenetek a fájl elején). */
inline void attachPlayback(BridgeCallbacks& cb, MusicLibrary& lib, player::PlayQueue& queue, player::MarkStore& marks,
                           player::VideoStore* videos = nullptr) {
    cb.playbackStatus = [&queue] {
        const std::string loop = queue.loopJson(), stop = queue.stopAfterJson();
        return (loop.empty() ? "" : ",\"loop\":" + loop) + (stop.empty() ? "" : ",\"stopAfter\":" + stop);
    };
    cb.playbackRequest = [&lib, &queue, &marks, videos](const std::string& type, const json::Value& msg, bool guest) -> std::string {
        auto str = [&](const char* k) { const json::Value* v = msg.get(k); return v ? v->stringOr("") : std::string(); };
        auto num = [&](const char* k, double d) { const json::Value* v = msg.get(k); return v ? v->numberOr(d) : d; };
        if (type == "loop_set") {
            queue.setLoop(num("a", -1.0), num("b", -1.0));
            return {};
        }
        if (type == "stop_after") {
            using Stop = player::PlayQueue::StopAfter;
            const std::string mode = str("mode");
            const double minutes = num("minutes", 0.0);
            if (mode == "off") queue.setStopAfter(Stop::Off);
            else if (const json::Value* only = msg.get("only"); mode == "item" && only && only->b) queue.stayAfterCurrent();
            else if (mode == "item") queue.setStopAfter(Stop::Item);
            else if (mode == "time" && std::isfinite(minutes) && minutes > 0.0) queue.setStopAfter(Stop::Time, minutes);
            return {};
        }
        const std::string id = str("id");
        const auto reply = [&](const std::string& error) {
            std::string s = error == "remote" ? "{\"type\":\"marks\",\"id\":\"" + media::jsonEscape(id) + "\",\"items\":[]}" : marks.json(id);
            if (!error.empty()) s.insert(s.size() - 1, ",\"error\":\"" + error + "\"");
            return s;
        };
        // a filmek jelölései személyesebbek a zenénél, ahogy a filmlista is
        const bool video = player::VideoStore::isVideoId(id);
        if (video && guest) return reply("remote");
        const double nd = num("n", 0.0);
        const uint32_t n = nd >= 1.0 && nd < 4.0e9 ? static_cast<uint32_t>(nd) : 0;
        if (type == "marks_get") return reply({});
        if (type == "mark_rename") return reply(marks.rename(id, n, str("title")));
        if (type == "mark_remove") return reply(marks.remove(id, n));
        if (type != "mark_add") return reply("unsupported");
        player::QueueItem it;
        std::string path;
        const bool known = video ? videos && videos->item(id, it) : lib.snapshot()->trackById.count(id) > 0;
        if (!known) return reply("unknown");
        const bool url = video && videos->resolve(id, path) && player::isVideoUrl(path);   // hálózati filmhez semmit nem mentünk
        return reply(marks.add(id, num("t", -1.0), str("title"), !url));
    };
}

/**
 * A zenetár, a lejátszási sor és a listák üzenetei a hídon. saveRoots: a mappalista mentése (a platform tárolójába,
 * pl. library.json).
 */
inline void attachLibrary(BridgeCallbacks& cb, MusicLibrary& lib, player::PlayQueue& queue, player::PlaylistStore& lists,
                          player::PlayStats& stats, std::function<void(const std::string& doc)> saveRoots,
                          player::PhoneCache* phoneCache = nullptr, player::VideoStore* videos = nullptr) {
    if (videos) videos->setLibrary([&lib](const std::string& id, std::string& path) { return lib.videoPath(id, path); });
    cb.libraryArt = [&lib, phoneCache](const std::string& id, std::string& mime, std::string& bytes) {
        if (id.rfind("p_", 0) == 0 && phoneCache) {
            std::string path;
            if (phoneCache->resolve(id, path)) {
                auto d = player::openDecoder(path, nullptr, true);
                if (d && !d->tags().art.empty()) {
                    mime = d->tags().artMime;
                    bytes = d->tags().art;
                    return true;
                }
            }
            return false;
        }
        return lib.art(id, mime, bytes);
    };
    cb.queueStatus = [&queue] { return queue.statusJson(); };
    cb.playlistsStatus = [&lists, &stats] {
        return "{\"rev\":" + std::to_string(lists.rev()) + ",\"count\":" + std::to_string(lists.count()) +
               ",\"stats\":" + std::to_string(stats.rev()) + "}";
    };
    cb.libraryStatus = [&lib] { return lib.statusJson(); };
    cb.queueRequest = [&lib, &queue, &lists, &stats, phoneCache, videos, admin = cb.senderIsAdmin, connected = cb.hasRemoteClient](const std::string& type, const json::Value& msg, bool remote) -> std::string {
        std::string srcErr;   // a videóforrások (files, videos) első hibája
        const bool guest = remote && !(admin && admin->load());
        auto str = [&](const char* k) { const json::Value* v = msg.get(k); return v ? v->stringOr("") : std::string(); };
        auto idx = [&](const char* k) { const json::Value* v = msg.get(k); const double d = v ? v->numberOr(-1.0) : -1.0;
                                        return d >= 0 && d < 1e9 ? static_cast<long>(d) : -1L; };
        auto fail = [](const char* kind, const std::string& e) {
            return std::string("{\"type\":\"") + kind + "_result\",\"ok\":false,\"error\":\"" + media::jsonEscape(e) + "\"}";
        };
        if (type.rfind("playlist_", 0) == 0) {
            auto reply = [&](const std::string& id, const std::string& e) {
                if (!e.empty()) return fail("playlist", e);
                player::Playlist p;
                if (!lists.get(id, p)) return fail("playlist", "unknown");
                return playlistJson(p, listItems(p, lib, stats), *lib.snapshot(), lib.scanning(),
                                    &lib, phoneCache, connected && connected->load());
            };
            // okos lista szabályai az üzenetből: ellenőrzés, egységes alak (rulesOut); hibánál a hiba kódja
            auto rulesOf = [&](const json::Value& v, std::string& rulesOut) -> std::string {
                SmartRules r;
                std::string e;
                if (!parseSmartRules(v, r, e)) return "rules:" + e;
                rulesOut = smartRulesJson(r);
                return "";
            };
            const std::string id = str("id");
            if (type == "playlist_list") return playlistsJson(lists, lib, stats);
            if (type == "playlist_get") return reply(id, "");
            if (type == "playlist_create") {
                std::string newId;
                if (const json::Value* rv = msg.get("rules")) {
                    std::string rules;
                    const std::string e = rulesOf(*rv, rules);
                    if (!e.empty()) return fail("playlist", e);
                    return reply(newId, lists.createSmart(str("name"), rules, newId));
                }
                size_t start = 0;
                std::vector<player::QueueItem> items;
                if (!str("source").empty()) items = messageItems(msg, lib, queue, lists, stats, start);
                const std::string e = lists.create(str("name"), std::move(items), newId);
                return reply(newId, e);
            }
            if (type == "playlist_update") {
                // név és / vagy szabályok; előbb minden ellenőrzés, hogy hibánál ne változzon félig
                const json::Value* nv = msg.get("name");
                const json::Value* rv = msg.get("rules");
                if (!nv && !rv) return fail("playlist", "empty");
                std::string rules;
                if (rv) {
                    player::Playlist p;
                    if (!lists.get(id, p)) return fail("playlist", "unknown");
                    if (!p.smart) return fail("playlist", "notSmart");
                    const std::string e = rulesOf(*rv, rules);
                    if (!e.empty()) return fail("playlist", e);
                }
                if (nv && player::PlaylistStore::cleanName(nv->stringOr("")).empty()) return fail("playlist", "name");
                std::string e = nv ? lists.rename(id, nv->stringOr("")) : "";
                if (e.empty() && rv) e = lists.setRules(id, rules);
                return reply(id, e);
            }
            if (type == "playlist_rename") return reply(id, lists.rename(id, str("name")));
            if (type == "playlist_delete") {
                const std::string e = lists.remove(id);
                return e.empty() ? playlistsJson(lists, lib, stats) : fail("playlist", e);
            }
            if (type == "playlist_add") {
                size_t start = 0;
                auto items = messageItems(msg, lib, queue, lists, stats, start);
                return reply(id, lists.add(id, std::move(items), idx("position")));
            }
            if (type == "playlist_remove") {
                std::vector<size_t> indices;
                if (const json::Value* a = msg.get("indices"); a && a->type == json::Value::Type::Array)
                    for (const auto& e : a->arr) {
                        const double d = e.numberOr(-1.0);
                        if (d >= 0 && d < static_cast<double>(player::PlaylistStore::kMaxItems)) indices.push_back(static_cast<size_t>(d));
                    }
                return reply(id, lists.removeItems(id, std::move(indices)));
            }
            if (type == "playlist_move") {
                const long from = idx("from"), to = idx("to");
                if (from < 0 || to < 0) return fail("playlist", "index");
                return reply(id, lists.move(id, static_cast<size_t>(from), static_cast<size_t>(to)));
            }
            return fail("playlist", "unsupported");
        }
        if (type == "queue_get") return queue.json();
        if (type == "queue_play" || type == "queue_load" || type == "queue_set") {
            const bool doPlay = (type == "queue_play");
            size_t start = 0;
            auto items = messageItems(msg, lib, queue, lists, stats, start, videos, remote, &srcErr, guest);
            if (items.empty()) return fail("queue", srcErr.empty() ? "empty" : srcErr);
            for (const auto& it : items) {
                if (it.id.rfind("p_", 0) == 0) {
                    std::string matchId;
                    if (lib.matchLocalTrack(it.title, it.artist, it.duration, matchId)) {
                        std::string matchPath;
                        if (phoneCache && lib.trackPath(matchId, matchPath)) phoneCache->setAlias(it.id, matchPath);
                    }
                }
            }
            // Egyetlen kért film: a mappájának többi filmje is a sorba kerül (a zenetárból azonnal, különben a lemezről, amíg a film már megy)
            const std::string source = str("source"), film = items[0].id;
            const bool lone = doPlay && videos && items.size() == 1 && (source == "files" || source == "videos");
            const bool readFolder = lone && !addFolderFilms(*lib.snapshot(), *videos, items, start);
            std::string e;
            const bool ok = doPlay ? queue.play(std::move(items), start, &e)
                                   : queue.load(std::move(items), start, &e);
            if (!ok) return fail("queue", e);
            if (std::string path; readFolder && videos->resolve(film, path) && !player::isVideoUrl(path))
                queue.addBeside([path](const std::atomic<bool>& cancel) { return player::filmFolder(path, player::VideoStore::kMaxBeside, cancel); },
                                [videos](const player::FilmFolder& f) { return videos->beside(f); });
            return queue.json();
        }
        if (type == "queue_jump") {
            const long i = idx("index");
            std::string e;
            if (i < 0 || !queue.jump(static_cast<size_t>(i), &e)) return fail("queue", e.empty() ? "index" : e);
            return queue.json();
        }
        if (type == "queue_add") {
            size_t start = 0;
            auto items = messageItems(msg, lib, queue, lists, stats, start, videos, remote, &srcErr, guest);
            const json::Value* n = msg.get("next");
            const bool next = n && n->type == json::Value::Type::Bool && n->b;
            if (items.empty()) return fail("queue", srcErr.empty() ? "empty" : srcErr);
            for (const auto& it : items) {
                if (it.id.rfind("p_", 0) == 0) {
                    std::string matchId;
                    if (lib.matchLocalTrack(it.title, it.artist, it.duration, matchId)) {
                        std::string matchPath;
                        if (phoneCache && lib.trackPath(matchId, matchPath)) phoneCache->setAlias(it.id, matchPath);
                    }
                }
            }
            if (!queue.add(std::move(items), next)) return fail("queue", "full");
            return queue.json();
        }
        if (type == "queue_remove") {
            const long i = idx("index");
            if (i < 0 || !queue.remove(static_cast<size_t>(i))) return fail("queue", "index");
            return queue.json();
        }
        if (type == "queue_move") {
            const long from = idx("from"), to = idx("to");
            if (from < 0 || to < 0 || !queue.move(static_cast<size_t>(from), static_cast<size_t>(to))) return fail("queue", "index");
            return queue.json();
        }
        if (type == "queue_clear") {
            queue.clear();
            return queue.json();
        }
        if (type == "queue_repeat") {
            player::PlayQueue::Repeat r;
            if (!player::PlayQueue::parseRepeat(str("mode"), r)) return fail("queue", "mode");
            queue.setRepeat(r);
            return queue.json();
        }
        if (type == "queue_shuffle") {
            const json::Value* on = msg.get("on");
            if (!on || on->type != json::Value::Type::Bool) return fail("queue", "on");
            queue.setShuffle(on->b);
            return queue.json();
        }
        return fail("queue", "unsupported");
    };
    // remote itt: távoli és nem rendszergazda (a híd így hívja); neki a filmekről semmi nem megy ki
    cb.libraryRequest = [&lib, &queue, saveRoots, videos](const std::string& type, const json::Value& msg, bool remote) -> std::string {
        auto str = [&](const char* k) { const json::Value* v = msg.get(k); return v ? v->stringOr("") : std::string(); };
        auto num = [&](const char* k, double d) { const json::Value* v = msg.get(k); return v ? v->numberOr(d) : d; };
        auto err = [](const char* what) { return std::string("{\"type\":\"library_error\",\"error\":\"") + what + "\"}"; };
        if (type == "library" || type == "library_info") return lib.infoJson(!remote, videos && !remote);
        if (type == "library_set_roots") {
            if (remote) return err("remote");
            std::vector<std::string> roots;
            if (const json::Value* r = msg.get("roots"); r && r->type == json::Value::Type::Array)
                for (const auto& e : r->arr)
                    if (e.type == json::Value::Type::String && !e.str.empty() && e.str.size() < 4096) roots.push_back(e.str);
            lib.setRoots(roots);
            if (saveRoots) saveRoots(rootsDoc(lib.roots()));
            return lib.infoJson(true, videos != nullptr);
        }
        if (type == "library_browse") {
            if (remote) return err("remote");
            const std::string rawPath = str("path");
            const std::string normPath = rawPath.empty() ? std::string() : MusicLibrary::normalizeRootPath(rawPath);
            auto browseErr = [&](const char* what) {
                return std::string("{\"type\":\"library_error\",\"op\":\"library_browse\",\"path\":\"") +
                       media::jsonEscape(normPath.empty() ? rawPath : normPath) + "\",\"error\":\"" + what + "\"}";
            };
            // Path traversal védelem: útvonal-elemként '..' vagy '%2e' nem engedélyezett (sem nyersen, sem normalizálva)
            if (hasPathTraversal(rawPath) || hasPathTraversal(normPath)) {
                return browseErr("denied");
            }

            struct BrowseEntry {
                std::string name;
                std::string path;
            };
            std::vector<BrowseEntry> list;

            if (normPath.empty()) {
#ifdef _WIN32
                char driveBuf[512] = {0};
                DWORD dLen = GetLogicalDriveStringsA(sizeof(driveBuf) - 1, driveBuf);
                for (DWORD i = 0; i < dLen; ) {
                    std::string drv = driveBuf + i;
                    if (!drv.empty()) {
                        std::string clean = drv;
                        if (clean.back() == '\\') clean.pop_back();
                        list.push_back({ clean, drv });
                    }
                    i += static_cast<DWORD>(drv.size() + 1);
                }
#else
                const char* home = std::getenv("HOME");
                if (home && *home) {
                    std::error_code ec;
                    if (std::filesystem::is_directory(home, ec) && !ec) list.push_back({ "Home", home });
                }
                for (const char* p : { "/mnt", "/media" }) {
                    std::error_code ec;
                    if (std::filesystem::is_directory(p, ec) && !ec) list.push_back({ p + 1, p });
                }
                const char* user = std::getenv("USER");
                if (user && *user) {
                    std::string mediaUser = std::string("/media/") + user;
                    std::error_code ec;
                    if (std::filesystem::is_directory(mediaUser, ec) && !ec) list.push_back({ std::string("media/") + user, mediaUser });
                }
#ifdef __APPLE__
                {
                    std::error_code ec;
                    if (std::filesystem::is_directory("/Volumes", ec) && !ec) list.push_back({ "Volumes", "/Volumes" });
                }
#endif
#endif
            } else {
                std::error_code ec;
                std::filesystem::path p = fromUtf8(normPath);
                const auto st = std::filesystem::status(p, ec);
                if (ec) {
                    const bool denied = (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted);
                    return browseErr(denied ? "denied" : "notfound");
                }
                if (!std::filesystem::exists(st) || !std::filesystem::is_directory(st)) {
                    return browseErr("notfound");
                }

                auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                // skip_permission_denied nélkül nyitjuk meg magát a célmappát, hogy EACCES/EPERM (pl. macOS TCC) azonnal denied legyen
                std::filesystem::directory_iterator it(p, ec);
                if (ec) {
                    const bool denied = (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted);
                    return browseErr(denied ? "denied" : "notfound");
                }

                std::filesystem::directory_iterator end;
                while (!ec && it != end) {
                    if (std::chrono::steady_clock::now() > deadline) return browseErr("timeout");
                    std::error_code sec;
                    auto status = it->symlink_status(sec);
                    if (!sec && !std::filesystem::is_symlink(status) && std::filesystem::is_directory(status)) {
                        std::string fname = utf8(it->path().filename());
                        if (!fname.empty() && fname[0] != '.') {
                            list.push_back({ fname, utf8(it->path()) });
                        }
                    }
                    it.increment(ec);
                    if (ec) break;
                }
                std::sort(list.begin(), list.end(), [](const BrowseEntry& a, const BrowseEntry& b) {
                    return a.name < b.name;
                });
            }

            std::string res = "{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(normPath) + "\",\"folders\":[";
            for (size_t i = 0; i < list.size(); ++i) {
                if (i) res += ",";
                res += "{\"name\":\"" + media::jsonEscape(list[i].name) + "\",\"path\":\"" + media::jsonEscape(list[i].path) + "\"}";
            }
            res += "]}";
            return res;
        }
        if (type == "library_rescan") {
            if (remote) return err("remote");
            lib.rescan();
            return lib.infoJson(true, videos != nullptr);
        }
        if (type == "library_albums")
            return lib.albumsJson(static_cast<size_t>(std::max(0.0, num("offset", 0))), static_cast<size_t>(std::max(1.0, num("limit", 100))));
        if (type == "library_album") {
            const std::string s = lib.albumJson(str("id"));
            return s.empty() ? err("unknown") : s;
        }
        if (type == "library_folder") {
            const json::Value* want = msg.get("videos");
            const bool films = videos && !remote && want && want->type == json::Value::Type::Bool && want->b;
            const std::string s = lib.folderJson(str("id"), films, [&](const std::string& id, double& d, double& p) { videos->known(id, d, p); });
            return s.empty() ? err("unknown") : s;
        }
        if (type == "library_play") {
            const std::string id = str("id");
            std::vector<player::QueueItem> items;
            if (id.rfind("p_", 0) == 0) {
                player::QueueItem it;
                it.id = id;
                it.title = str("title").empty() ? "Phone Track" : str("title");
                it.artist = str("artist");
                it.album = str("album");
                const json::Value* durV = msg.get("duration");
                it.duration = durV ? durV->numberOr(0.0) : 0.0;
                items.push_back(std::move(it));
            } else {
                size_t start = 0;
                items = queueSource(*lib.snapshot(), "tracks", "", { id }, "", start);
            }
            std::string e;
            if (items.empty()) return "{\"type\":\"player_result\",\"ok\":false,\"error\":\"unknown\"}";
            if (!queue.play(std::move(items), 0, &e))
                return "{\"type\":\"player_result\",\"ok\":false,\"error\":\"" + media::jsonEscape(e) + "\"}";
            return "{\"type\":\"player_result\",\"ok\":true}";
        }
        return err("unsupported");
    };

    if (phoneCache) {
        cb.phoneTrackRequest = [&lib, phoneCache](const std::string& type, const json::Value& msg, bool) -> std::string {
            auto str = [&](const char* k) { const json::Value* v = msg.get(k); return v ? v->stringOr("") : std::string(); };
            auto num = [&](const char* k, double d) { const json::Value* v = msg.get(k); return v ? v->numberOr(d) : d; };

            if (type == "phone_track_offer") {
                const std::string id = str("id");
                const std::string title = str("title");
                const std::string artist = str("artist");
                const double duration = num("duration", 0.0);
                const uint64_t size = static_cast<uint64_t>(std::max(0.0, num("size", 0.0)));
                const std::string ext = str("ext");

                if (!player::PhoneCache::sanitizeId(id) || !player::PhoneCache::sanitizeExt(ext)) {
                    return "{\"type\":\"phone_track_error\",\"id\":\"" + media::jsonEscape(id) + "\",\"error\":\"invalid_request\"}";
                }

                // 1. Okos párosítás helyi számmal: ha megvan a PC-n, nem kell átküldeni
                std::string localId;
                if (lib.matchLocalTrack(title, artist, duration, localId)) {
                    return "{\"type\":\"phone_track_have\",\"id\":\"" + media::jsonEscape(id) +
                           "\",\"local_id\":\"" + media::jsonEscape(localId) +
                           "\",\"title\":\"" + media::jsonEscape(title) + "\"}";
                }

                // 2. Gyorsítótár ellenőrzése: ha már átküldték korábban és a méret egyezik
                if (phoneCache->hasTrack(id, ext, size)) {
                    return "{\"type\":\"phone_track_ready\",\"id\":\"" + media::jsonEscape(id) + "\",\"status\":\"cached\"}";
                }

                // 3. Feltöltés kérése darabokban
                return "{\"type\":\"phone_track_send\",\"id\":\"" + media::jsonEscape(id) + "\",\"offset\":0,\"chunk_size\":65536}";
            }
            if (type == "phone_track_import") {
                const std::string id = str("id");
                const std::string ext = str("ext");
                const std::string title = str("title");
                const std::string artist = str("artist");
                const std::string album = str("album");
                std::string cachedPath;
                if (!phoneCache->resolve(id, cachedPath)) {
                    return "{\"type\":\"phone_track_error\",\"id\":\"" + media::jsonEscape(id) + "\",\"error\":\"not_cached\"}";
                }
                std::string outPath;
                const std::string filename = (title.empty() ? id : title) + "." + (ext.empty() ? "flac" : ext);
                if (!lib.importTrack(cachedPath, artist, album, filename, outPath)) {
                    return "{\"type\":\"phone_track_error\",\"id\":\"" + media::jsonEscape(id) + "\",\"error\":\"import_failed\"}";
                }
                phoneCache->setAlias(id, outPath);
                return "{\"type\":\"phone_track_imported\",\"id\":\"" + media::jsonEscape(id) + "\",\"ok\":true,\"path\":\"" +
                       media::jsonEscape(outPath) + "\"}";
            }
            return "{\"type\":\"phone_track_error\",\"error\":\"unsupported\"}";
        };

        cb.phoneTrackBinary = [phoneCache](const std::string& data) -> std::string {
            player::AepfHeader hdr;
            if (!player::parseAepfFrame(data, hdr)) {
                return "{\"type\":\"phone_track_error\",\"error\":\"invalid_aepf_frame\"}";
            }
            auto res = phoneCache->writeChunk(hdr.id, hdr.ext, hdr.offset, hdr.totalSize, hdr.data, hdr.dataLen, hdr.eof());
            if (!res.ok) {
                return "{\"type\":\"phone_track_error\",\"id\":\"" + media::jsonEscape(hdr.id) + "\",\"error\":\"" +
                       media::jsonEscape(res.error) + "\"}";
            }
            if (res.completed) {
                return "{\"type\":\"phone_track_ready\",\"id\":\"" + media::jsonEscape(hdr.id) + "\",\"status\":\"ready\"}";
            }
            return "";
        };
    }
}

} // namespace ee_analyzer::library
