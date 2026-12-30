#pragma once
/**
 * @file volume_store.hpp
 * @brief A lejátszó digitális hangerejének megőrzése két indítás között.
 *
 * ASIO-n és kizárólagos módban a hangerőt a program szabályozza. Mentés nélkül minden indítás 100 %-on kezdődne: aki lehalkítva
 * hallgatott, annál az első szám teljes szinten szólna. A motor a visszaállítást a kimenet első nyitása ELŐTT végzi.
 *
 * - A változás bármely szálról jelezhető (changed); az írás a motor fő ciklusából megy (poll), az utolsó változás után késleltetve.
 * - Hiányzó, hibás vagy tartományon kívüli tartalomnál nincs érték: a hangerő marad az alapértéken.
 */
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <optional>
#include <string>

#include "mini_json.hpp"

namespace ee_analyzer::player {

class VolumeStore {
public:
    struct Value {
        double level = 1.0;    // 0..1, a felület csúszkája
        bool muted = false;
    };
    using Save = std::function<bool(const std::string& doc)>;
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kSaveDelay{ 600 };   // a csúszka húzása közben ne írjon folyamatosan

    explicit VolumeStore(Save save) : save_(std::move(save)) {}

    static std::optional<Value> parse(const std::string& doc) {
        json::Value v;
        if (doc.empty() || !json::parse(doc, v) || v.type != json::Value::Type::Object) return std::nullopt;
        const json::Value* l = v.get("level");
        const json::Value* m = v.get("muted");
        if (!l || l->type != json::Value::Type::Number || !std::isfinite(l->num) || l->num < 0.0 || l->num > 1.0) return std::nullopt;
        if (m && m->type != json::Value::Type::Bool) return std::nullopt;
        return Value{ l->num, m && m->b };
    }
    static std::string format(const Value& v) {
        // egész tízezredekből: a tizedesjel a rendszer nyelvétől függetlenül pont
        const int n = static_cast<int>(std::lround(std::clamp(v.level, 0.0, 1.0) * 10000.0));
        std::string frac = std::to_string(n % 10000);
        frac.insert(0, 4 - frac.size(), '0');
        return "{\"level\":" + std::to_string(n / 10000) + "." + frac + ",\"muted\":" + (v.muted ? "true" : "false") + "}";
    }

    /** A mentett érték; üres, ha nincs vagy hibás. A visszaállított értéket nem írja ki újra. */
    std::optional<Value> load(const std::string& doc) {
        const auto v = parse(doc);
        std::lock_guard<std::mutex> lk(m_);
        if (v) written_ = format(*v);
        return v;
    }
    /** Új érték (bármely szálról). */
    void changed(double level, bool muted, Clock::time_point now = Clock::now()) {
        std::lock_guard<std::mutex> lk(m_);
        pending_ = format(Value{ level, muted });
        at_ = now;
    }
    /** A motor fő ciklusa hívja; force: leállás, azonnal ír. Hamis: az írás nem sikerült (a következő változásig nem próbálja újra). */
    bool poll(bool force, Clock::time_point now = Clock::now()) {
        std::string doc;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (pending_.empty() || (!force && now - at_ < kSaveDelay)) return true;
            doc.swap(pending_);
            if (doc == written_) return true;
            written_ = doc;
        }
        return !save_ || save_(doc);
    }

private:
    Save save_;
    std::mutex m_;
    std::string pending_, written_;
    Clock::time_point at_{};
};

} // namespace ee_analyzer::player