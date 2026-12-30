/**
 * @file play_queue.cpp
 * @brief A 2.x lejátszási sora (lásd play_queue.hpp).
 */
#include "play_queue.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_set>
#include <utility>

#include "film_series.hpp"
#include "mini_json.hpp"

namespace ee_analyzer::player {

namespace {
constexpr int kMaxSkip = 16;   // egymás után legfeljebb ennyi nem nyitható tételt ugrik át

std::string q(const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; }

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.3f", v);
    return b;
}

std::string itemJson(const QueueItem& it) {
    return "{\"id\":" + q(it.id) + ",\"title\":" + q(it.title) + ",\"artist\":" + q(it.artist) + ",\"album\":" +
           q(it.album) + ",\"duration\":" + num(it.duration) + (it.kind == QueueItem::Kind::Video ? ",\"kind\":\"video\"}" : "}");
}
} // namespace

const char* PlayQueue::repeatName(Repeat r) {
    return r == Repeat::All ? "all" : r == Repeat::One ? "one" : "off";
}

bool PlayQueue::parseRepeat(const std::string& s, Repeat& out) {
    if (s == "off") out = Repeat::Off;
    else if (s == "all") out = Repeat::All;
    else if (s == "one") out = Repeat::One;
    else return false;
    return true;
}

PlayQueue::PlayQueue(FilePlayer& player, Resolve resolve, Save save)
    : player_(player), resolve_(std::move(resolve)), save_(std::move(save)) {
    // A lejátszó a szám végén ezt kérdezi: a következő tétel útvonala és jele (a lejátszó zárja alatt fut)
    player_.setNextProvider([this](uint64_t after, std::string& path, uint64_t& token) {
        const int r = nextAfter(after, path, token);
        if (r >= 0) return r > 0;
        std::lock_guard<std::mutex> fl(foreignM_);
        return foreign_ ? foreign_(after, path, token) : false;   // nem a sor száma (pl. UPnP)
    });
    // A következő szám betöltése a memóriába: a betöltő szál kérdezi, a lejátszó zárja nélkül. A telefonos számok kimaradnak:
    // azok a gép gyorsítótárából szólnak, a feloldásuk pedig a telefonnak küldene kérést.
    player_.setPreloadProvider([this](uint64_t after, std::string& path) {
        std::string id;
        {
            std::lock_guard<std::mutex> lk(m_);
            const int i = indexOfLocked(after);
            const int j = i < 0 || stopAfter_ == StopAfter::Item ? -1 : autoNextLocked(static_cast<size_t>(i));
            if (j < 0 || items_[static_cast<size_t>(j)].item.kind == QueueItem::Kind::Video) return false;
            id = items_[static_cast<size_t>(j)].item.id;
        }
        return id.rfind("p_", 0) != 0 && resolve_ && resolve_(id, path) && !path.empty();
    });
    tick_ = std::thread([this] { trackLoop(); });
}

bool PlayQueue::followsLocked(size_t a, size_t b, bool padded) const {
    return items_[a].item.kind == QueueItem::Kind::Video && items_[b].item.kind == QueueItem::Kind::Video &&
           seriesFollows(items_[a].item.title, items_[b].item.title, padded);   // a film címe a fájl neve
}

bool PlayQueue::paddedLocked() const {
    return std::any_of(items_.begin(), items_.end(), [](const Entry& e) { return paddedNumber(e.item.title); });
}

int PlayQueue::autoNextLocked(size_t i, bool failed) const {
    if (stayUid_ != 0 && items_[i].uid == stayUid_) return -1;
    if (repeat_ == Repeat::One && !failed) return static_cast<int>(i);
    const size_t n = items_.size();
    if (i + 1 < n && !items_[i + 1].item.beside) return static_cast<int>(i) + 1;
    const bool padded = paddedLocked();
    if (i + 1 < n && followsLocked(i, i + 1, padded)) return static_cast<int>(i) + 1;
    for (size_t j = i + 1; j < n; ++j) if (!items_[j].item.beside) return static_cast<int>(j);
    if (repeat_ != Repeat::All) return -1;
    size_t j = 0;
    while (j < n && items_[j].item.beside) ++j;
    if (j == n) j = i;
    while (j > 0 && items_[j - 1].item.beside && followsLocked(j - 1, j, padded)) --j;
    return failed && j == i ? -1 : static_cast<int>(j);
}

int PlayQueue::nextAfter(uint64_t after, std::string& path, uint64_t& token, QueueItem* item) const {
    std::string id;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (stopAfter_ == StopAfter::Item) return 0;   // a UPnP következő száma sem indul
        const int i = indexOfLocked(after);
        if (i < 0) return -1;
        const int next = autoNextLocked(static_cast<size_t>(i));   // a mappa nem kért filmje a zenét sem állíthatja meg
        if (next < 0) return 0;
        const size_t j = static_cast<size_t>(next);
        if (items_[j].item.kind == QueueItem::Kind::Video) return 0;   // videó: a sor szála indítja, a zene vége után
        id = items_[j].item.id;
        token = items_[j].uid;
        if (item) *item = items_[j].item;
    }
    path.clear();
    if (!resolve_ || !resolve_(id, path)) path.clear();   // ismeretlen tétel: üres útvonal, a lejátszó átugorja
    return 1;
}

bool PlayQueue::itemFor(uint64_t token, QueueItem& item) const {
    std::lock_guard<std::mutex> lk(m_);
    const int i = indexOfLocked(token);
    if (i < 0) return false;
    item = items_[static_cast<size_t>(i)].item;
    return true;
}

void PlayQueue::setOutput(QueueOutput* out) { out_.store(out); }

struct PlayQueue::BesideWork {
    std::mutex m;
    std::condition_variable cv;
    ReadFolder read;
    std::function<Beside(const FilmFolder&)> use;
    uint64_t uid = 0;                 // az egyedül elindított film jele
    std::atomic<bool> quit{ false };
    bool done = false;                // a szál véget ért
    PlayQueue* queue = nullptr;       // csak az m alatt, és csak ha nincs quit
};

PlayQueue::~PlayQueue() {
    if (beside_) {
        std::unique_lock<std::mutex> lk(beside_->m);
        beside_->quit = true;
        beside_->cv.notify_all();
        beside_->cv.wait_for(lk, std::chrono::milliseconds(kBesideStopMs), [this] { return beside_->done; });
    }
    {
        std::lock_guard<std::mutex> lk(tickM_);
        quit_ = true;
    }
    tickCv_.notify_all();
    if (tick_.joinable()) tick_.join();
    player_.setNextProvider(nullptr);
    player_.setPreloadProvider(nullptr);
}

void PlayQueue::setForeignNext(FilePlayer::NextProvider next) {
    std::lock_guard<std::mutex> lk(foreignM_);
    foreign_ = std::move(next);
}

void PlayQueue::setPlayedCallback(std::function<void(const std::string& id)> played) {
    std::lock_guard<std::mutex> lk(tickM_);
    played_ = std::move(played);
}

void PlayQueue::trackLoop() {
    auto last = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lk(tickM_);
    while (!quit_) {
        tickCv_.wait_for(lk, std::chrono::milliseconds(250));
        if (quit_) break;
        while (!tasks_.empty() && !quit_) {
            auto task = std::move(tasks_.front());
            tasks_.erase(tasks_.begin());
            lk.unlock();
            task();
            lk.lock();
        }
        if (quit_) break;
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        auto cb = played_;
        lk.unlock();
        // a lejátszó és a sor zárja a mérőszál saját zárja nélkül (a zárak sorrendje: lejátszó, utána a sor)
        stopAfterTick();   // a stepFromMusicEnd előtt: az még a mai állapot szerint indítaná a következő videót
        if (QueueOutput* v = video_.load()) {
            v->queueTick();
            stepFromMusicEnd();
        }
        const uint64_t token = out().currentToken();
        const media::Info info = out().info();
        if (tracker_.update(token, info.position, info.duration, info.playing, dt) && cb) {
            std::string id;
            {
                std::lock_guard<std::mutex> q(m_);
                const int i = indexOfLocked(token);
                if (i >= 0) id = items_[static_cast<size_t>(i)].item.id;
            }
            if (!id.empty() && QueueItem::kindOf(id) == QueueItem::Kind::Music) cb(id);   // a napló a zenetáré
        }
        lk.lock();
    }
}

int PlayQueue::indexOfLocked(uint64_t uid) const {
    if (uid == 0) return -1;
    auto it = pos_.find(uid);
    return it == pos_.end() ? -1 : static_cast<int>(it->second);
}

int PlayQueue::currentIndexLocked(uint64_t token, bool hasTrack) const {
    return indexOfLocked(hasTrack ? token : currentUid_);   // lejátszás nélkül: a legutóbbi (mentett) tétel
}

int PlayQueue::currentIndex() const {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    std::lock_guard<std::mutex> lk(m_);
    return currentIndexLocked(token, hasTrack);
}

size_t PlayQueue::size() const {
    std::lock_guard<std::mutex> lk(m_);
    return items_.size();
}

std::vector<QueueItem> PlayQueue::items() const {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<QueueItem> v;
    v.reserve(items_.size());
    for (const auto& e : items_) v.push_back(e.item);
    return v;
}

PlayQueue::Repeat PlayQueue::repeat() const {
    std::lock_guard<std::mutex> lk(m_);
    return repeat_;
}

bool PlayQueue::shuffle() const {
    std::lock_guard<std::mutex> lk(m_);
    return shuffle_;
}

void PlayQueue::reindexLocked() {
    pos_.clear();
    for (size_t i = 0; i < items_.size(); ++i) pos_[items_[i].uid] = i;
}

void PlayQueue::changedLocked() {
    ++rev_;
    if (save_) {
        save_(docLocked(indexOfLocked(currentUid_)));
        savedUid_ = currentUid_;
    }
}

std::vector<PlayQueue::Entry> PlayQueue::makeEntriesLocked(std::vector<QueueItem> items) {
    std::vector<Entry> v;
    v.reserve(items.size());
    for (auto& it : items) {
        it.kind = QueueItem::kindOf(it.id);
        v.push_back(Entry{ std::move(it), nextUid_++ });
    }
    return v;
}

void PlayQueue::shuffleAfterLocked(int keep) {
    const size_t from = keep < 0 ? 0 : static_cast<size_t>(keep) + 1;
    if (from < items_.size()) std::shuffle(items_.begin() + static_cast<std::ptrdiff_t>(from), items_.end(), rng_);
}

void PlayQueue::refreshPlayer() {
    if (out().hasTrack()) out().dropPrefetched();
}

void PlayQueue::setVideoOutput(QueueOutput* out) { video_.store(out); }

void PlayQueue::post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lk(tickM_);
        tasks_.push_back(std::move(task));
    }
    tickCv_.notify_all();
}

void PlayQueue::setCurrentUid(uint64_t uid) {
    std::lock_guard<std::mutex> lk(m_);
    currentUid_ = uid;
    if (save_) { save_(docLocked(indexOfLocked(uid))); savedUid_ = uid; }
}

bool PlayQueue::runAfterVideo(std::function<void()> fn) {
    QueueOutput* v = video_.load();
    if (!v || !v->running()) return false;
    const uint64_t gen = ++openGen_;
    if (v->hasTrack()) v->stop();
    post([this, v, gen, fn = std::move(fn)] {
        if (v->waitStopped(kVideoStopMs) && openGen_.load() == gen) fn();
    });
    return true;
}

/** Zene után videó: a lejátszó nem kapott következőt, a szám végigszólt; a videót a sor szála indítja (egyszer). */
void PlayQueue::stepFromMusicEnd() {
    if (&out() != &musicOut()) return;
    const uint64_t token = musicOut().currentToken();
    if (!musicOut().ended()) { endHandled_ = 0; return; }
    if (token == 0 || token == endHandled_) return;
    endHandled_ = token;   // ha most nincs folytatás, egy később hozzáadott videó sem indul el magától
    int next = -1;
    {
        std::lock_guard<std::mutex> lk(m_);
        const int i = indexOfLocked(token);
        next = i < 0 ? -1 : autoNextLocked(static_cast<size_t>(i));
        if (next < 0 || items_[static_cast<size_t>(next)].item.kind != QueueItem::Kind::Video) return;
    }
    openIndex(static_cast<size_t>(next), kAutoStep, nullptr);
}

void PlayQueue::setStopAfter(StopAfter mode, double minutes) {
    bool nextChanges;
    {
        std::lock_guard<std::mutex> lk(m_);
        nextChanges = (stopAfter_ == StopAfter::Item) != (mode == StopAfter::Item);
        stopAfter_ = mode;
        if (mode == StopAfter::Time)
            stopAt_ = std::chrono::steady_clock::now() +
                      std::chrono::milliseconds(static_cast<int64_t>(std::clamp(minutes, 0.0, kMaxStopMinutes) * 60000.0));
    }
    if (nextChanges) refreshPlayer();   // a már előre dekódolt következő szám sem szólhat meg, illetve újra jöhet
}

void PlayQueue::stayAfterCurrent() {
    const uint64_t token = out().currentToken();
    std::lock_guard<std::mutex> lk(m_);
    if (const int i = indexOfLocked(token); i >= 0 && items_[static_cast<size_t>(i)].item.kind == QueueItem::Kind::Video) stayUid_ = token;
}

std::string PlayQueue::stopAfterJson() const {
    std::lock_guard<std::mutex> lk(m_);
    if (stopAfter_ == StopAfter::Off) return "";
    if (stopAfter_ == StopAfter::Item) return "{\"mode\":\"item\"}";
    const double left = std::chrono::duration<double>(stopAt_ - std::chrono::steady_clock::now()).count();
    return "{\"mode\":\"time\",\"left\":" + std::to_string(static_cast<int>(std::ceil(std::max(0.0, left)))) + "}";
}

std::string PlayQueue::loopJson() const {
    double a = -1.0, b = -1.0;
    if (!out().loopPoints(a, b)) return "";
    return "{\"a\":" + num(a) + (b >= 0.0 ? ",\"b\":" + num(b) : std::string()) + "}";
}

void PlayQueue::stopAfterTick() {
    StopAfter mode;
    {
        std::lock_guard<std::mutex> lk(m_);
        mode = stopAfter_;
        if (mode == StopAfter::Off || (mode == StopAfter::Time && std::chrono::steady_clock::now() < stopAt_)) {
            stopIdleTicks_ = 0;
            return;
        }
    }
    QueueOutput& o = out();
    bool done;
    if (mode == StopAfter::Time) {
        const bool local = &o != &local_ && player_.isPlaying();   // a gépen szóló rádió vagy UPnP, streamer-cél mellett is
        done = local || o.info().playing;
        if (o.info().playing || &o == video_.load()) o.command("pause", 0.0);   // a most nyíló film is szünettel induljon
        if (local) player_.pause();
    } else {
        // a szám végigszólt; a filmét az afterVideo kezeli
        done = &o == &musicOut() && o.ended();
        if (done) endHandled_ = o.currentToken();
        else if (o.hasTrack()) { stopIdleTicks_ = 0; return; }
    }
    // Két tétel között rövid ideig nincs mit megállítani: a beállítás addig él, különben a következő tétel végigszólna
    if (!done && (opening_.load() > 0 || ++stopIdleTicks_ < 8)) return;
    stopIdleTicks_ = 0;
    std::lock_guard<std::mutex> lk(m_);
    if (stopAfter_ == mode && (mode == StopAfter::Item || std::chrono::steady_clock::now() >= stopAt_)) stopAfter_ = StopAfter::Off;
}

void PlayQueue::videoEnded(uint64_t token) {
    post([this, token] { afterVideo(token, false, false); });
}
void PlayQueue::videoFailed(uint64_t token, bool fatal) {
    post([this, token, fatal] { afterVideo(token, true, fatal); });
}

void PlayQueue::afterVideo(uint64_t token, bool failed, bool fatal) {
    int next = -1;
    {
        std::lock_guard<std::mutex> lk(m_);
        const int i = indexOfLocked(token);
        if (i < 0 || currentUid_ != token) return;   // közben más indult
        if (!failed && stopAfter_ == StopAfter::Item) {
            stopAfter_ = StopAfter::Off;
            return;
        }
        if (!failed) {
            videoFails_ = 0;
            next = autoNextLocked(static_cast<size_t>(i));
        } else if (!fatal && ++videoFails_ < kMaxSkip) {   // hibás fájl: a következő, egy tétel ismétlésénél is
            next = autoNextLocked(static_cast<size_t>(i), true);
        }
    }
    if (next >= 0) openIndex(static_cast<size_t>(next), kAutoStep, nullptr);
}

bool PlayQueue::openIndex(size_t index, int dir, std::string* error) {
    return openNow(index, dir, error, ++openGen_);
}

bool PlayQueue::openNow(size_t index, int dir, std::string* error, uint64_t gen) {
    struct Opening {
        std::atomic<int>& n;
        explicit Opening(std::atomic<int>& c) : n(c) { ++n; }
        ~Opening() { --n; }
    } opening(opening_);
    std::lock_guard<std::mutex> open(openM_);
    if (openGen_.load() != gen) return true;   // újabb indítás előzte meg
    std::string lastError = "unknown";
    std::vector<std::pair<QueueItem, std::string>> skipped;   // az átugrott tételek és okuk
    QueueOutput* const video = video_.load();
    for (int tries = 0; tries < kMaxSkip; ++tries) {
        QueueItem item;
        uint64_t uid;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (index >= items_.size()) break;
            item = items_[index].item;
            uid = items_[index].uid;
        }
        std::string path, e;
        bool ok = false;
        if (item.kind == QueueItem::Kind::Video) {
            if (!video) e = "no_video";
            else if (video->canOpen(&e) && resolve_ && resolve_(item.id, path)) {
                // a zene leáll, mielőtt a videó elindul (a rádió és a UPnP is a gép lejátszóján szól)
                if (player_.hasTrack()) player_.stop();
                if (QueueOutput* o = out_.load(); o && o->hasTrack()) o->stop();
                setCurrentUid(uid);   // előbb: a hiba jelzése azonnal is jöhet
                { std::lock_guard<std::mutex> lk(m_); stayUid_ = 0; }   // új indítás: a korábbi Mégse nem erre szólt
                videoCurrent_ = true;
                ok = video->open(path, item, uid, &e);
            }
        } else {
            if (video && video->running()) {
                // a zene csak a videó visszajelzett leállása után: a sor szálán, hogy a hívó (a híd szála) ne várjon
                if (video->hasTrack()) video->stop();
                setCurrentUid(uid);
                post([this, video, uid, dir, gen] {
                    if (!video->waitStopped(kVideoStopMs)) return;   // nem állt le: a zene nem indul rá
                    int i;
                    { std::lock_guard<std::mutex> lk(m_); i = indexOfLocked(uid); }
                    if (i >= 0) openNow(static_cast<size_t>(i), dir, nullptr, gen);
                });
                return true;
            }
            ok = resolve_ && resolve_(item.id, path) && musicOut().open(path, item, uid, &e);
            if (ok) { videoCurrent_ = false; videoFails_ = 0; }
        }
        if (ok) {
            for (const auto& s : skipped) out().skipped(s.first, s.second);
            setCurrentUid(uid);
            return true;
        }
        if (!e.empty()) lastError = e;
        skipped.emplace_back(std::move(item), e);
        if (dir == 0 || (dir < 0 && index == 0)) break;
        if (dir == kAutoStep) {   // magától: a nem nyitható tétel helyett sem indulhat olyan, amit nem kértek
            std::lock_guard<std::mutex> lk(m_);
            const int next = index < items_.size() ? autoNextLocked(index, true) : -1;
            if (next < 0) break;
            index = static_cast<size_t>(next);
        } else {
            index = dir < 0 ? index - 1 : index + 1;
        }
    }
    if (error) *error = lastError;
    if (!skipped.empty()) {
        out().nothingOpened(skipped.front().first, skipped.front().second, skipped.size());
        // a videó oka a videó állapotába is (a távirányító ebből tudja, hogy pl. nincs nyitott ablak)
        if (video && &out() != video && skipped.front().first.kind == QueueItem::Kind::Video)
            video->nothingOpened(skipped.front().first, skipped.front().second, skipped.size());
    }
    return false;
}
void PlayQueue::addBeside(ReadFolder read, std::function<Beside(const FilmFolder&)> use) {
    uint64_t uid;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (items_.size() != 1) return;
        uid = items_[0].uid;
    }
    const bool first = !beside_;
    if (first) { beside_ = std::make_shared<BesideWork>(); beside_->queue = this; }
    {
        std::lock_guard<std::mutex> lk(beside_->m);
        beside_->read = std::move(read);
        beside_->use = std::move(use);
        beside_->uid = uid;
    }
    if (first) std::thread(besideLoop, beside_).detach();
    beside_->cv.notify_all();
}

void PlayQueue::besideLoop(std::shared_ptr<BesideWork> w) {
    std::unique_lock<std::mutex> l(w->m);
    while (!w->quit) {
        if (!w->read) { w->cv.wait(l); continue; }
        const auto read = std::exchange(w->read, nullptr);
        const auto use = std::exchange(w->use, nullptr);
        const uint64_t uid = w->uid;
        l.unlock();
        const FilmFolder f = read(w->quit);   // elakadt meghajtónál itt állhat, a sor közben megszűnhet
        l.lock();
        if (!w->quit && f.paths.size() > 1) w->queue->insertBeside(uid, use(f));
    }
    w->done = true;
    w->cv.notify_all();
}

void PlayQueue::insertBeside(uint64_t uid, Beside b) {
    std::lock_guard<std::mutex> lk(m_);
    if (items_.size() != 1 || items_[0].uid != uid || (b.before.empty() && b.after.empty())) return;
    for (auto* v : { &b.before, &b.after }) for (auto& it : *v) it.beside = true;
    std::vector<Entry> before = makeEntriesLocked(std::move(b.before)), after = makeEntriesLocked(std::move(b.after));
    items_.insert(items_.begin(), std::make_move_iterator(before.begin()), std::make_move_iterator(before.end()));
    items_.insert(items_.end(), std::make_move_iterator(after.begin()), std::make_move_iterator(after.end()));
    shuffle_ = false;   // a részek sorrendben követik egymást
    original_.clear();
    reindexLocked();
    changedLocked();
}

bool PlayQueue::play(std::vector<QueueItem> items, size_t start, std::string* error) {
    if (items.empty()) {
        if (error) *error = "empty";
        return false;
    }
    if (items.size() > kMaxItems) items.resize(kMaxItems);
    const bool beside = std::any_of(items.begin(), items.end(), [](const QueueItem& it) { return it.beside; });
    {
        std::lock_guard<std::mutex> lk(m_);
        if (beside) shuffle_ = false;   // a részek sorrendben követik egymást
        items_ = makeEntriesLocked(std::move(items));
        start = std::min(start, items_.size() - 1);
        original_.clear();
        if (shuffle_) {
            // keverésnél a választott szám szól először, utána a többi véletlen sorrendben
            for (const auto& e : items_) original_.push_back(e.uid);
            std::rotate(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(start),
                        items_.begin() + static_cast<std::ptrdiff_t>(start) + 1);
            shuffleAfterLocked(0);
            start = 0;
        }
        reindexLocked();
        currentUid_ = items_[start].uid;
        changedLocked();
    }
    return openIndex(start, beside ? 0 : +1, error);   // a kért film helyett a mappa másik filmje ne induljon
}

bool PlayQueue::load(std::vector<QueueItem> items, size_t start, std::string* error) {
    if (items.empty()) {
        if (error) *error = "empty";
        return false;
    }
    if (items.size() > kMaxItems) items.resize(kMaxItems);
    {
        std::lock_guard<std::mutex> lk(m_);
        items_ = makeEntriesLocked(std::move(items));
        start = std::min(start, items_.size() - 1);
        original_.clear();
        if (shuffle_) {
            for (const auto& e : items_) original_.push_back(e.uid);
            std::rotate(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(start),
                        items_.begin() + static_cast<std::ptrdiff_t>(start) + 1);
            shuffleAfterLocked(0);
            start = 0;
        }
        reindexLocked();
        currentUid_ = items_[start].uid;
        changedLocked();
    }
    return true;
}

bool PlayQueue::jump(size_t index, std::string* error) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (index >= items_.size()) {
            if (error) *error = "index";
            return false;
        }
    }
    return openIndex(index, +1, error);
}

bool PlayQueue::next() {
    const int i = currentIndex();
    if (i < 0) return false;
    size_t j;
    {
        std::lock_guard<std::mutex> lk(m_);
        const size_t n = items_.size();
        if (static_cast<size_t>(i) + 1 < n) j = static_cast<size_t>(i) + 1;
        else if (repeat_ == Repeat::All && n > 0) j = 0;
        else return false;
    }
    return openIndex(j, +1, nullptr);
}

bool PlayQueue::previous() {
    const int i = currentIndex();
    if (i < 0 || !out().hasTrack()) return false;
    if (i == 0 || out().position() > kRestartSeconds) {
        out().seek(0.0);
        return true;
    }
    return openIndex(static_cast<size_t>(i) - 1, -1, nullptr);
}

bool PlayQueue::videoWaiting() const {
    if (!video_.load() || out().hasTrack()) return false;
    const int i = currentIndex();
    std::lock_guard<std::mutex> lk(m_);
    return i >= 0 && static_cast<size_t>(i) < items_.size() && items_[static_cast<size_t>(i)].item.kind == QueueItem::Kind::Video;
}

void PlayQueue::command(const std::string& action, double value) {
    if (action == "next") next();
    else if (action == "previous") previous();
    else if ((action == "play" || action == "toggle") && !out().hasTrack()) {
        // Streamer-cél vagy videó, betöltött tétel nélkül (pl. kiválasztás, Stop vagy bezárt ablak után): a sor hallott
        // tétele indul. A helyi zene viselkedése nem változik (ott a "play" betöltött szám nélkül nem csinál semmit).
        const int i = currentIndex();
        if (i >= 0 && (redirected() || videoWaiting())) openIndex(static_cast<size_t>(i), +1, nullptr);
    } else {
        out().command(action, value);
    }
}

bool PlayQueue::add(std::vector<QueueItem> items, bool next) {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    {
        std::lock_guard<std::mutex> lk(m_);
        if (items_.size() >= kMaxItems || items.empty()) return false;
        if (items_.size() + items.size() > kMaxItems) items.resize(kMaxItems - items_.size());
        const int cur = currentIndexLocked(token, hasTrack);
        if (cur >= 0) currentUid_ = items_[static_cast<size_t>(cur)].uid;
        std::vector<Entry> add = makeEntriesLocked(std::move(items));
        const size_t at = next && cur >= 0 ? static_cast<size_t>(cur) + 1 : items_.size();
        if (shuffle_) {
            // a keverés előtti sorrendben is ugyanígy: a hallott tétel után, illetve a végére
            auto o = original_.end();
            if (next && cur >= 0) {
                o = std::find(original_.begin(), original_.end(), currentUid_);
                if (o != original_.end()) ++o;
            }
            std::vector<uint64_t> uids;
            for (const auto& e : add) uids.push_back(e.uid);
            original_.insert(o, uids.begin(), uids.end());
        }
        items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(at), std::make_move_iterator(add.begin()),
                      std::make_move_iterator(add.end()));
        reindexLocked();
        changedLocked();
    }
    refreshPlayer();
    return true;
}

bool PlayQueue::remove(size_t index) {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    bool playingRemoved = false;
    size_t remaining = 0;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (index >= items_.size()) return false;
        const int cur = currentIndexLocked(token, hasTrack);
        const uint64_t uid = items_[index].uid;
        playingRemoved = hasTrack && cur == static_cast<int>(index);
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        original_.erase(std::remove(original_.begin(), original_.end(), uid), original_.end());
        reindexLocked();
        remaining = items_.size();
        if (currentUid_ == uid) currentUid_ = index < items_.size() ? items_[index].uid : 0;
        changedLocked();
    }
    if (playingRemoved) {
        // a hallott tétel törlése: a helyére lépő szól; ha nincs ilyen, a lejátszás leáll
        if (index < remaining) openIndex(index, +1, nullptr);
        else out().stop();
    } else {
        refreshPlayer();
    }
    return true;
}

bool PlayQueue::move(size_t from, size_t to) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (from >= items_.size() || to >= items_.size()) return false;
        if (from == to) return true;
        Entry e = std::move(items_[from]);
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(from));
        items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(to), std::move(e));
        reindexLocked();
        changedLocked();
    }
    refreshPlayer();
    return true;
}

void PlayQueue::clear() {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    bool fromQueue;
    {
        std::lock_guard<std::mutex> lk(m_);
        fromQueue = hasTrack && indexOfLocked(token) >= 0;
        items_.clear();
        pos_.clear();
        original_.clear();
        currentUid_ = 0;
        changedLocked();
    }
    if (fromQueue) out().stop();
}

void PlayQueue::setRepeat(Repeat mode) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (repeat_ == mode) return;
        repeat_ = mode;
        changedLocked();
    }
    refreshPlayer();   // a következő szám ettől függ (pl. egy szám ismétlése)
}

void PlayQueue::setShuffle(bool on) {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    {
        std::lock_guard<std::mutex> lk(m_);
        if (shuffle_ == on) return;
        const int cur = currentIndexLocked(token, hasTrack);
        if (cur >= 0) currentUid_ = items_[static_cast<size_t>(cur)].uid;
        if (on) {
            original_.clear();
            for (const auto& e : items_) original_.push_back(e.uid);
            // a hallott tétel a helyén marad, az utána következők keverednek (lejátszás nélkül az egész sor)
            shuffleAfterLocked(cur);
        } else {
            // az eredeti sorrend; a keverés közben hozzáadott, de az eredetiben nem szereplő tételek a végére
            std::vector<Entry> ordered;
            ordered.reserve(items_.size());
            std::unordered_set<uint64_t> used;
            for (uint64_t uid : original_) {
                const int i = indexOfLocked(uid);
                if (i >= 0 && used.insert(uid).second) ordered.push_back(std::move(items_[static_cast<size_t>(i)]));
            }
            for (auto& e : items_)
                if (e.uid != 0 && !used.count(e.uid)) ordered.push_back(std::move(e));
            items_ = std::move(ordered);
            original_.clear();
        }
        shuffle_ = on;
        reindexLocked();
        changedLocked();
    }
    refreshPlayer();
}

media::Info PlayQueue::mediaInfo() const {
    media::Info m = out().info();
    const uint64_t token = out().currentToken();
    std::lock_guard<std::mutex> lk(m_);
    const int i = indexOfLocked(token);
    const size_t n = items_.size();
    m.canNext = m.available && i >= 0 && (static_cast<size_t>(i) + 1 < n || repeat_ == Repeat::All);
    m.canPrevious = m.available && i >= 0;
    return m;
}

std::string PlayQueue::json(bool hideFilms) const {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    std::lock_guard<std::mutex> lk(m_);
    std::string s = "{\"type\":\"queue\",\"rev\":" + std::to_string(rev_) + ",\"index\":" +
                    std::to_string(currentIndexLocked(token, hasTrack)) + ",\"repeat\":\"" + repeatName(repeat_) +
                    "\",\"shuffle\":" + (shuffle_ ? "true" : "false") + ",\"items\":[";
    for (size_t i = 0; i < items_.size(); ++i) s += (i ? "," : "") + itemJson(hideFilms ? hiddenFilm(items_[i].item) : items_[i].item);
    return s + "]}";
}

std::string PlayQueue::statusJson() {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    std::lock_guard<std::mutex> lk(m_);
    if (items_.empty()) return "";
    const int i = currentIndexLocked(token, hasTrack);
    if (i >= 0) currentUid_ = items_[static_cast<size_t>(i)].uid;   // a szünetmentes továbblépés is
    if (save_ && i >= 0 && currentUid_ != savedUid_) {
        save_(docLocked(i));
        savedUid_ = currentUid_;
    }
    std::string next;
    if (hasTrack && i >= 0 && items_[static_cast<size_t>(i)].item.kind == QueueItem::Kind::Video && stopAfter_ == StopAfter::Off && repeat_ != Repeat::One) {
        const int j = autoNextLocked(static_cast<size_t>(i));
        if (j == i + 1 && followsLocked(static_cast<size_t>(i), static_cast<size_t>(j), paddedLocked())) next = ",\"nextEpisode\":" + std::to_string(j);
    }
    return "{\"rev\":" + std::to_string(rev_) + ",\"index\":" + std::to_string(i) + ",\"count\":" +
           std::to_string(items_.size()) + ",\"repeat\":\"" + repeatName(repeat_) + "\",\"shuffle\":" +
           (shuffle_ ? "true" : "false") + next + "}";
}

std::string PlayQueue::docLocked(int index) const {
    std::string s = "{\"version\":2,\"index\":" + std::to_string(index) + ",\"repeat\":\"" + repeatName(repeat_) +
                    "\",\"shuffle\":" + (shuffle_ ? "true" : "false") + ",\"items\":[";
    for (size_t i = 0; i < items_.size(); ++i) s += (i ? "," : "") + itemJson(items_[i].item);
    s += "]";
    std::string beside;
    for (size_t i = 0; i < items_.size(); ++i) if (items_[i].item.beside) beside += (beside.empty() ? "" : ",") + std::to_string(i);
    if (!beside.empty()) s += ",\"beside\":[" + beside + "]";
    if (shuffle_) {
        // a keverés előtti sorrend a tételek indexeivel
        s += ",\"original\":[";
        bool first = true;
        for (uint64_t uid : original_) {
            const int i = indexOfLocked(uid);
            if (i < 0) continue;
            s += (first ? "" : ",") + std::to_string(i);
            first = false;
        }
        s += "]";
    }
    return s + "}";
}

std::string PlayQueue::doc() const {
    const uint64_t token = out().currentToken();
    const bool hasTrack = out().hasTrack();
    std::lock_guard<std::mutex> lk(m_);
    return docLocked(currentIndexLocked(token, hasTrack));
}

bool PlayQueue::restore(const std::string& doc) {
    json::Value v;
    if (doc.empty() || !json::parse(doc, v)) return false;
    const json::Value* arr = v.get("items");
    if (!arr || arr->type != json::Value::Type::Array) return false;
    std::unordered_set<size_t> beside;
    if (const json::Value* b = v.get("beside"); b && b->type == json::Value::Type::Array)
        for (const auto& e : b->arr)
            if (const double d = e.numberOr(-1.0); d >= 0 && d < static_cast<double>(kMaxItems)) beside.insert(static_cast<size_t>(d));
    std::vector<QueueItem> items;
    for (const auto& e : arr->arr) {
        if (items.size() >= kMaxItems) break;
        auto str = [&](const char* k) { const json::Value* x = e.get(k); return x ? x->stringOr("") : std::string(); };
        QueueItem it;
        it.id = str("id");
        if (it.id.empty() || it.id.size() > 64) continue;
        it.title = str("title");
        it.artist = str("artist");
        it.album = str("album");
        if (const json::Value* d = e.get("duration")) it.duration = d->numberOr(0.0);
        it.beside = beside.count(static_cast<size_t>(&e - arr->arr.data())) > 0;
        items.push_back(std::move(it));
    }
    if (items.empty()) return false;
    const json::Value* iv = v.get("index");
    const double idx = iv ? iv->numberOr(0.0) : 0.0;
    Repeat rep = Repeat::Off;
    if (const json::Value* r = v.get("repeat")) parseRepeat(r->stringOr("off"), rep);
    const json::Value* sv = v.get("shuffle");
    const bool shuf = sv && sv->type == json::Value::Type::Bool && sv->b;
    std::lock_guard<std::mutex> lk(m_);
    items_ = makeEntriesLocked(std::move(items));   // új jelek: a lejátszó semmilyen régi jele nem tartozik ide
    reindexLocked();
    repeat_ = rep;
    shuffle_ = shuf;
    original_.clear();
    if (shuffle_) {
        std::unordered_set<size_t> seen;
        if (const json::Value* o = v.get("original"); o && o->type == json::Value::Type::Array)
            for (const auto& e : o->arr) {
                const double d = e.numberOr(-1.0);
                if (d >= 0 && d < static_cast<double>(items_.size()) && seen.insert(static_cast<size_t>(d)).second)
                    original_.push_back(items_[static_cast<size_t>(d)].uid);
            }
        if (original_.empty())
            for (const auto& e : items_) original_.push_back(e.uid);
    }
    const size_t i = idx >= 0 && idx < static_cast<double>(items_.size()) ? static_cast<size_t>(idx) : 0;
    currentUid_ = savedUid_ = items_[i].uid;
    ++rev_;
    return true;
}

} // namespace ee_analyzer::player
