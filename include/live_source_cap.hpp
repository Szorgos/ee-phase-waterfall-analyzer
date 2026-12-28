#pragma once
/**
 * @file live_source_cap.hpp
 * @brief Az élő korlát döntésének állapota (live_source.hpp) és JSON-alakja a felületnek.
 *
 * A SourceCap a Windows- és a macOS-motor közös része: a platform a pillanatnyi hangforrásokat adja (tick), a SourceCap
 * dönt, és csak változáskor szól a láncoknak. Szálbiztos; a visszahívást zár alatt, a tick / setPolicy szálán hívja.
 */
#include <algorithm>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "audio_options.hpp"
#include "live_source.hpp"

namespace ee_analyzer::livesrc {

/** BridgeCallbacks::liveCapStatus: {"active","reason","detection","sources":[{"app","name","kind","override","active"}]}. */
inline std::string statusJson(const Decision& d, bool detection, const std::vector<Source>& sources,
                              const std::map<std::string, int>& apps, const Policy& policy = {}) {
    std::string s = "{\"active\":";
    s += d.cap ? "true" : "false";
    s += ",\"reason\":\"";
    s += reasonName(d.reason);
    s += "\",\"detection\":";
    s += detection ? "true" : "false";
    s += ",\"sources\":[";
    bool first = true;
    for (const auto& src : sources) {
        if (src.ownVideo()) continue;   // nem más program: a felület nem kínálja besorolásra
        const std::string key = sourceKey(src);
        if (key.empty()) continue;
        auto ov = apps.find(key);
        if (!first) s += ',';
        first = false;
        s += "{\"app\":\"" + audioopt::jsonStringBody(key) + "\",\"name\":\"" + audioopt::jsonStringBody(src.name) +
             "\",\"kind\":\"" + (browserSource(src, apps, policy) ? "browser" : kindName(classify(src, apps))) +
             "\",\"override\":\"" + (ov == apps.end() ? "auto" : kindName(static_cast<Kind>(ov->second))) +
             "\",\"active\":" + (src.active ? "true" : "false") + "}";
    }
    s += "]}";
    return s;
}

class SourceCap {
public:
    explicit SourceCap(std::function<void(bool)> apply) : apply_(std::move(apply)) {}

    /** Üzemmód és programonkénti átírás (AudioOptions::liveCapMode / liveCapApps); azonnal újradönt. */
    void setPolicy(int64_t nowMs, int mode, std::map<std::string, int> apps) {
        std::lock_guard<std::mutex> lk(mu_);
        mode_ = static_cast<Mode>(mode);
        apps_ = std::move(apps);
        decideLocked(nowMs);
    }
    /** A pillanatnyi hangforrások (Source::sounding). detection: a rendszer meg tudta-e mondani őket. */
    void tick(int64_t nowMs, bool detection, const std::vector<Source>& raw) {
        std::lock_guard<std::mutex> lk(mu_);
        detection_ = detection;
        sources_ = tracker_.update(nowMs, raw);
        decideLocked(nowMs);
    }
    bool active() const {
        std::lock_guard<std::mutex> lk(mu_);
        return decision_.cap;
    }
    /** Kell-e még ütemezett tick: szól (vagy az előbb szólt) valami, vagy a feloldás ideje fut. Hamis: elég a következő hang. */
    bool pending() const {
        std::lock_guard<std::mutex> lk(mu_);
        if (decision_.cap && mode_ == Mode::Auto) return true;
        return std::any_of(sources_.begin(), sources_.end(), [](const Source& s) { return s.active; });
    }
    std::string status() const {
        std::lock_guard<std::mutex> lk(mu_);
        return statusJson(decision_, detection_, sources_, apps_, kPolicy);
    }

private:
    static constexpr Policy kPolicy{ true, false };

    void decideLocked(int64_t nowMs) {
        const bool was = decision_.cap;
        decision_ = decider_.update(nowMs, mode_, detection_, sources_, apps_, kPolicy);
        if (decision_.cap != was && apply_) apply_(decision_.cap);
    }

    mutable std::mutex mu_;
    std::function<void(bool)> apply_;
    Decider decider_;
    SourceTracker tracker_;
    Decision decision_;
    Mode mode_ = Mode::Auto;
    bool detection_ = false;   // az első tick-ig nem tudjuk
    std::map<std::string, int> apps_;
    std::vector<Source> sources_;
};

} // namespace ee_analyzer::livesrc
