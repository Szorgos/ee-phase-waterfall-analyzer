/**
 * @file marks.cpp
 * @brief Jelölések (lásd marks.hpp).
 */
#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "media_session.hpp"
#include "mini_json.hpp"
#include "video_types.hpp"

namespace ee_analyzer::player {

namespace {
constexpr double kMaxSeconds = 1.0e6;

bool goodId(const std::string& id) { return !id.empty() && id.size() <= 64 && validUtf8(id); }
bool goodTime(double t) { return std::isfinite(t) && t >= 0.0 && t <= kMaxSeconds; }

/** A cím a határig vágva, egész karakternél; false: érvénytelen szöveg. */
bool cleanTitle(std::string& s) {
    if (!validUtf8(s)) return false;
    if (s.size() > MarkStore::kMaxTitleBytes) {
        size_t n = MarkStore::kMaxTitleBytes;
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
        s.resize(n);
    }
    for (char& c : s) if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    return true;
}

template <typename Marks>
std::string marksJson(const Marks& marks) {
    std::string s = "[";
    for (const auto& m : marks) {
        char t[32];
        std::snprintf(t, sizeof(t), "%.3f", m.t);
        s += std::string(s.size() > 1 ? "," : "") + "{\"n\":" + std::to_string(m.n) + ",\"t\":" + t + ",\"title\":\"" + media::jsonEscape(m.title) + "\"}";
    }
    return s + "]";
}
} // namespace

MarkStore::Entry* MarkStore::findLocked(const std::string& id) {
    for (auto& e : items_) if (e.id == id) return &e;
    return nullptr;
}

std::string MarkStore::json(const std::string& id) const {
    std::lock_guard<std::mutex> lk(m_);
    const Entry* e = const_cast<MarkStore*>(this)->findLocked(id);
    return "{\"type\":\"marks\",\"id\":\"" + media::jsonEscape(validUtf8(id) ? id : std::string()) + "\",\"items\":" +
           (e ? marksJson(e->marks) : std::string("[]")) + "}";
}

void MarkStore::changedLocked(const std::string& id) {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const Entry& e) { return e.id == id; });
    if (it == items_.end()) return;
    const bool keep = it->keep;
    std::rotate(items_.begin(), it, it + 1);
    if (items_.size() > kMaxIds) items_.pop_back();
    if (keep && save_) save_(docLocked());
}

std::string MarkStore::add(const std::string& id, double t, const std::string& title, bool keep) {
    std::string name = title;
    if (!goodId(id) || !goodTime(t) || !cleanTitle(name)) return "bad";
    std::lock_guard<std::mutex> lk(m_);
    Entry* e = findLocked(id);
    if (!e) {
        items_.push_back({});
        e = &items_.back();
        e->id = id;
        e->keep = keep;
    }
    if (e->marks.size() >= kMaxPerId) return "full";
    const auto at = std::upper_bound(e->marks.begin(), e->marks.end(), t, [](double x, const Mark& m) { return x < m.t; });
    e->marks.insert(at, Mark{ e->next++, t, std::move(name) });
    changedLocked(id);
    return {};
}

std::string MarkStore::rename(const std::string& id, uint32_t n, const std::string& title) {
    std::string name = title;
    if (!cleanTitle(name)) return "bad";
    std::lock_guard<std::mutex> lk(m_);
    if (Entry* e = findLocked(id))
        for (Mark& m : e->marks)
            if (m.n == n) {
                m.title = std::move(name);
                changedLocked(id);
                return {};
            }
    return "unknown";
}

std::string MarkStore::remove(const std::string& id, uint32_t n) {
    std::lock_guard<std::mutex> lk(m_);
    if (Entry* e = findLocked(id))
        if (std::erase_if(e->marks, [&](const Mark& m) { return m.n == n; }) > 0) {
            changedLocked(id);
            return {};
        }
    return "unknown";
}

std::string MarkStore::docLocked() const {
    std::string s = "{\"version\":1,\"items\":[";
    bool first = true;
    for (const auto& e : items_) {
        if (!e.keep || e.marks.empty()) continue;
        s += std::string(first ? "" : ",") + "{\"id\":\"" + media::jsonEscape(e.id) + "\",\"marks\":" + marksJson(e.marks) + "}";
        first = false;
    }
    return s + "]}";
}

std::string MarkStore::doc() const {
    std::lock_guard<std::mutex> lk(m_);
    return docLocked();
}

bool MarkStore::load(const std::string& doc) {
    json::Value v;
    if (doc.empty() || !json::parse(doc, v)) return false;
    const json::Value* arr = v.get("items");
    if (!arr || arr->type != json::Value::Type::Array) return false;
    std::vector<Entry> items;
    for (const auto& x : arr->arr) {
        if (items.size() >= kMaxIds) break;
        Entry e;
        e.id = x.get("id") ? x.get("id")->stringOr("") : "";
        const json::Value* marks = x.get("marks");
        if (!goodId(e.id) || !marks || marks->type != json::Value::Type::Array) continue;
        for (const auto& y : marks->arr) {
            Mark m;
            m.t = y.get("t") ? y.get("t")->numberOr(-1.0) : -1.0;
            m.title = y.get("title") ? y.get("title")->stringOr("") : "";
            if (e.marks.size() >= kMaxPerId || !goodTime(m.t) || !cleanTitle(m.title)) continue;
            m.n = e.next++;   // a fájl kézzel is szerkeszthető: a sorszám mindig egyedi
            e.marks.push_back(std::move(m));
        }
        std::stable_sort(e.marks.begin(), e.marks.end(), [](const Mark& a, const Mark& b) { return a.t < b.t; });
        if (!e.marks.empty()) items.push_back(std::move(e));
    }
    std::lock_guard<std::mutex> lk(m_);
    items_ = std::move(items);
    return true;
}

} // namespace ee_analyzer::player
