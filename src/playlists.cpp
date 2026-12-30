/**
 * @file playlists.cpp
 * @brief A 2.x lejátszási listái (lásd playlists.hpp).
 */
#include "playlists.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "mini_json.hpp"

namespace ee_analyzer::player {

namespace {
std::string q(const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; }

int64_t now() { return static_cast<int64_t>(std::time(nullptr)); }

std::string itemJson(const QueueItem& it) {
    char d[32];
    std::snprintf(d, sizeof(d), "%.3f", it.duration);
    return "{\"id\":" + q(it.id) + ",\"title\":" + q(it.title) + ",\"artist\":" + q(it.artist) + ",\"album\":" +
           q(it.album) + ",\"duration\":" + d + "}";
}
} // namespace

PlaylistStore::PlaylistStore(Save save) : save_(std::move(save)), next_(static_cast<uint64_t>(now()) * 1000) {}

std::string PlaylistStore::cleanName(const std::string& name) {
    size_t a = 0, b = name.size();
    while (a < b && static_cast<unsigned char>(name[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(name[b - 1]) <= ' ') --b;
    std::string s = name.substr(a, b - a);
    for (char& c : s) if (static_cast<unsigned char>(c) < ' ') c = ' ';   // vezérlőkarakter nem lehet a névben
    if (s.size() > kMaxName) {
        size_t cut = kMaxName;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;   // UTF-8 karakterhatár
        s.resize(cut);
    }
    return s;
}

Playlist* PlaylistStore::findLocked(const std::string& id) {
    for (auto& l : lists_) if (l.id == id) return &l;
    return nullptr;
}

void PlaylistStore::changedLocked() {
    ++rev_;
    if (save_) save_(docLocked());
}

std::string PlaylistStore::doc() const {
    std::lock_guard<std::mutex> lk(m_);
    return docLocked();
}

std::string PlaylistStore::docLocked() const {
    std::string s = std::string("{\"version\":2,\"seeded\":") + (seeded_ ? "true" : "false") + ",\"lists\":[";
    for (size_t i = 0; i < lists_.size(); ++i) {
        const Playlist& l = lists_[i];
        s += (i ? ",{" : "{") + std::string("\"id\":") + q(l.id) + ",\"name\":" + q(l.name) + ",\"created\":" +
             std::to_string(l.created) + ",\"updated\":" + std::to_string(l.updated);
        if (l.smart) s += ",\"smart\":true,\"rules\":" + q(l.rules);   // a szabályok JSON-ja szövegként
        s += ",\"items\":[";
        for (size_t k = 0; k < l.items.size(); ++k) s += (k ? "," : "") + itemJson(l.items[k]);
        s += "]}";
    }
    return s + "]}";
}

bool PlaylistStore::load(const std::string& doc) {
    json::Value v;
    if (doc.empty() || !json::parse(doc, v)) return false;
    const json::Value* arr = v.get("lists");
    if (!arr || arr->type != json::Value::Type::Array) return false;
    std::vector<Playlist> lists;
    for (const auto& e : arr->arr) {
        if (lists.size() >= kMaxLists) break;
        auto str = [](const json::Value& o, const char* k) { const json::Value* x = o.get(k); return x ? x->stringOr("") : std::string(); };
        Playlist l;
        l.id = str(e, "id");
        l.name = cleanName(str(e, "name"));
        if (l.id.size() < 2 || l.id.size() > 32 || l.id[0] != 'p' || l.name.empty()) continue;
        if (std::any_of(lists.begin(), lists.end(), [&](const Playlist& x) { return x.id == l.id; })) continue;
        if (const json::Value* c = e.get("created")) l.created = static_cast<int64_t>(c->numberOr(0.0));
        if (const json::Value* u = e.get("updated")) l.updated = static_cast<int64_t>(u->numberOr(0.0));
        if (const json::Value* sm = e.get("smart"); sm && sm->type == json::Value::Type::Bool && sm->b) {
            l.smart = true;
            l.rules = str(e, "rules");
            if (l.rules.empty() || l.rules.size() > 16384) continue;
        }
        if (const json::Value* items = e.get("items"); !l.smart && items && items->type == json::Value::Type::Array)
            for (const auto& it : items->arr) {
                if (l.items.size() >= kMaxItems) break;
                QueueItem qi;
                qi.id = str(it, "id");
                if (qi.id.empty() || qi.id.size() > 64) continue;
                qi.title = str(it, "title");
                qi.artist = str(it, "artist");
                qi.album = str(it, "album");
                if (const json::Value* d = it.get("duration")) qi.duration = d->numberOr(0.0);
                l.items.push_back(std::move(qi));
            }
        lists.push_back(std::move(l));
    }
    const json::Value* sd = v.get("seeded");
    std::lock_guard<std::mutex> lk(m_);
    for (auto& l : lists) l.rev = ++next_;
    lists_ = std::move(lists);
    steps_.clear();
    seeded_ = sd && sd->type == json::Value::Type::Bool && sd->b;
    ++rev_;
    return true;
}

std::string PlaylistStore::newIdLocked() {
    std::string id;
    do {
        char b[24];
        std::snprintf(b, sizeof(b), "p%016llx", static_cast<unsigned long long>(rng_()));
        id = b;
    } while (findLocked(id));
    return id;
}

std::string PlaylistStore::createSmart(const std::string& name, const std::string& rules, std::string& id) {
    const std::string n = cleanName(name);
    if (n.empty()) return "name";
    if (rules.empty()) return "rules";
    std::lock_guard<std::mutex> lk(m_);
    if (lists_.size() >= kMaxLists) return "full";
    id = newIdLocked();
    Playlist l;
    l.id = id;
    l.name = n;
    l.created = l.updated = now();
    l.smart = true;
    l.rules = rules;
    lists_.push_back(std::move(l));
    changedLocked();
    return "";
}

std::string PlaylistStore::setRules(const std::string& id, const std::string& rules) {
    if (rules.empty()) return "rules";
    std::lock_guard<std::mutex> lk(m_);
    Playlist* l = findLocked(id);
    if (!l) return "unknown";
    if (!l->smart) return "notSmart";
    l->rules = rules;
    l->updated = now();
    changedLocked();
    return "";
}

void PlaylistStore::seedOnce(const std::vector<std::pair<std::string, std::string>>& lists) {
    std::lock_guard<std::mutex> lk(m_);
    if (seeded_) return;
    for (const auto& [name, rules] : lists) {
        if (lists_.size() >= kMaxLists) break;
        Playlist l;
        l.id = newIdLocked();
        l.name = cleanName(name);
        l.created = l.updated = now();
        l.smart = true;
        l.rules = rules;
        lists_.push_back(std::move(l));
    }
    seeded_ = true;
    changedLocked();
}

bool PlaylistStore::relocalizeDefaults(const std::vector<std::pair<std::string, std::string>>& target,
                                       const std::vector<std::pair<std::string, std::string>>& other) {
    std::lock_guard<std::mutex> lk(m_);
    bool changed = false;
    for (auto& l : lists_) {
        if (!l.smart) continue;
        for (size_t k = 0; k < target.size() && k < other.size(); ++k) {
            if (l.name != other[k].first || l.rules != other[k].second) continue;
            const std::string n = cleanName(target[k].first);
            if (n != l.name) {
                l.name = n;
                changed = true;
            }
            break;
        }
    }
    if (changed) changedLocked();
    return changed;
}

/** A listába a felhasználó tette: a mappából hozzávett film jele (beside) itt már nem számít. */
static void asked(std::vector<QueueItem>& items) { for (auto& it : items) it.beside = false; }

std::string PlaylistStore::create(const std::string& name, std::vector<QueueItem> items, std::string& id) {
    asked(items);
    const std::string n = cleanName(name);
    if (n.empty()) return "name";
    std::lock_guard<std::mutex> lk(m_);
    if (lists_.size() >= kMaxLists) return "full";
    id = newIdLocked();
    Playlist l;
    l.id = id;
    l.name = n;
    l.created = l.updated = now();
    if (items.size() > kMaxItems) items.resize(kMaxItems);
    l.items = std::move(items);
    l.rev = ++next_;
    lists_.push_back(std::move(l));
    changedLocked();
    return "";
}

std::string PlaylistStore::rename(const std::string& id, const std::string& name) {
    const std::string n = cleanName(name);
    if (n.empty()) return "name";
    std::lock_guard<std::mutex> lk(m_);
    Playlist* l = findLocked(id);
    if (!l) return "unknown";
    l->name = n;
    l->updated = now();
    changedLocked();
    return "";
}

std::string PlaylistStore::remove(const std::string& id) {
    std::lock_guard<std::mutex> lk(m_);
    auto it = std::find_if(lists_.begin(), lists_.end(), [&](const Playlist& l) { return l.id == id; });
    if (it == lists_.end()) return "unknown";
    lists_.erase(it);
    std::erase_if(steps_, [&](const Step& s) { return s.list == id; });
    changedLocked();
    return "";
}

Playlist* PlaylistStore::editLocked(const std::string& id, uint64_t rev, std::string& error) {
    Playlist* l = findLocked(id);
    error = !l ? "unknown" : l->smart ? "smart" : rev && rev != l->rev ? "changed" : "";
    return error.empty() ? l : nullptr;
}

void PlaylistStore::replaceLocked(Playlist& l, std::vector<QueueItem> items, const char* op, size_t count) {
    l.items.swap(items);
    l.rev = ++next_;
    l.updated = now();
    steps_.push_back({ l.id, { l.rev, op, count }, std::move(items) });
    size_t kept = 0;
    for (const auto& s : steps_) kept += s.before.size();
    while (steps_.size() > kMaxUndo || (steps_.size() > 1 && kept > kMaxUndoItems)) {
        kept -= steps_.front().before.size();
        steps_.erase(steps_.begin());
    }
    changedLocked();
}

std::string PlaylistStore::add(const std::string& id, std::vector<QueueItem> items, long position, uint64_t rev, bool* truncated) {
    asked(items);
    std::lock_guard<std::mutex> lk(m_);
    std::string error;
    Playlist* l = editLocked(id, rev, error);
    if (!l) return error;
    if (items.empty()) return "empty";
    if (l->items.size() >= kMaxItems) return "full";
    if (l->items.size() + items.size() > kMaxItems) {
        items.resize(kMaxItems - l->items.size());
        if (truncated) *truncated = true;
    }
    const size_t at = position < 0 || static_cast<size_t>(position) > l->items.size() ? l->items.size()
                                                                                      : static_cast<size_t>(position);
    std::vector<QueueItem> all = l->items;
    all.insert(all.begin() + static_cast<std::ptrdiff_t>(at), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
    replaceLocked(*l, std::move(all), "add", items.size());
    return "";
}

std::string PlaylistStore::removeItems(const std::string& id, std::vector<size_t> indices, uint64_t rev) {
    std::lock_guard<std::mutex> lk(m_);
    std::string error;
    Playlist* l = editLocked(id, rev, error);
    if (!l) return error;
    std::vector<char> drop(l->items.size(), 0);
    for (size_t i : indices) if (i < drop.size()) drop[i] = 1;
    std::vector<QueueItem> left;
    left.reserve(l->items.size());
    for (size_t i = 0; i < drop.size(); ++i) if (!drop[i]) left.push_back(l->items[i]);
    const size_t removed = l->items.size() - left.size();
    if (!removed) return "index";
    replaceLocked(*l, std::move(left), "remove", removed);
    return "";
}

std::string PlaylistStore::move(const std::string& id, size_t from, size_t to, uint64_t rev) {
    return moveItems(id, { from }, to > from ? to + 1 : to, rev);   // itt a to a mozgatás utáni hely
}

std::string PlaylistStore::moveItems(const std::string& id, std::vector<size_t> indices, size_t before, uint64_t rev) {
    std::lock_guard<std::mutex> lk(m_);
    std::string error;
    Playlist* l = editLocked(id, rev, error);
    if (!l) return error;
    const size_t n = l->items.size();
    if (indices.empty() || before > n) return "index";
    std::vector<char> moved(n, 0);
    for (size_t i : indices) {
        if (i >= n) return "index";
        moved[i] = 1;
    }
    std::vector<size_t> order;
    order.reserve(n);
    const auto take = [&](size_t a, size_t b, char which) { for (size_t i = a; i < b; ++i) if (moved[i] == which) order.push_back(i); };
    take(0, before, 0);
    take(0, n, 1);
    take(before, n, 0);
    if (std::is_sorted(order.begin(), order.end())) return "";   // a helyén maradt
    std::vector<QueueItem> all;
    all.reserve(n);
    for (size_t i : order) all.push_back(l->items[i]);
    replaceLocked(*l, std::move(all), "move", static_cast<size_t>(std::count(moved.begin(), moved.end(), 1)));
    return "";
}

bool PlaylistStore::lastChange(const std::string& id, Change& out) const {
    std::lock_guard<std::mutex> lk(m_);
    for (auto s = steps_.rbegin(); s != steps_.rend(); ++s)
        if (s->list == id) { out = s->change; return true; }
    return false;
}

std::string PlaylistStore::undo(const std::string& id, uint64_t step) {
    std::lock_guard<std::mutex> lk(m_);
    Playlist* l = findLocked(id);
    if (!l) return "unknown";
    const auto s = std::find_if(steps_.rbegin(), steps_.rend(), [&](const Step& x) { return x.list == id; });
    if (s == steps_.rend()) return "nothing";
    if (step && step != s->change.step) return "changed";
    l->items = std::move(s->before);
    l->rev = ++next_;
    l->updated = now();
    steps_.erase(std::next(s).base());
    changedLocked();
    return "";
}
bool PlaylistStore::get(const std::string& id, Playlist& out) const {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& l : lists_)
        if (l.id == id) { out = l; return true; }
    return false;
}

std::vector<Playlist> PlaylistStore::all() const {
    std::lock_guard<std::mutex> lk(m_);
    return lists_;
}

size_t PlaylistStore::count() const {
    std::lock_guard<std::mutex> lk(m_);
    return lists_.size();
}

uint64_t PlaylistStore::rev() const {
    std::lock_guard<std::mutex> lk(m_);
    return rev_;
}

} // namespace ee_analyzer::player
