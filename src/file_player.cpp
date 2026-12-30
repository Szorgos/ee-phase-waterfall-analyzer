/**
 * @file file_player.cpp
 * @brief A beépített zenelejátszó magja (platformfüggetlen); a hangkimenet a PlayerOutput.
 */
#include "file_player.hpp"

#include <algorithm>

#include "cue_sheet.hpp"
#include "music_library.hpp"
#include "page_lock.hpp"
#include "load_meter.hpp"
#include "preload_copy.hpp"
#include "watchdog.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <system_error>
#if defined(__linux__)
#include <sched.h>
#endif

namespace ee_analyzer::player {

namespace {
constexpr size_t kChunkFrames = 4096;   // egyszerre ennyi keretet dekódol a szál
constexpr size_t kFlushChunkFrames = kChunkFrames * 4;   // a szűrő kiürítésekor egy lépés legfeljebb ennyi keret
/** Részlet ismétlése: a varrat átvezetése, 5 ms. */
constexpr uint64_t loopFadeFrames(uint32_t rate) { return std::min<uint64_t>(rate / 200, kChunkFrames); }
constexpr int kMaxSkip = 16;            // a sorban egymás után legfeljebb ennyi nem nyitható számot ugrik át

std::string fileStem(const std::string& path) {
    std::string virtIso;
    uint32_t trkNo = 0;
    const std::string& base = splitVirtualPath(path, virtIso, trkNo, false) || cue::splitPath(path, virtIso, trkNo) ? virtIso : path;
    const size_t slash = base.find_last_of("/\\");
    std::string s = slash == std::string::npos ? base : base.substr(slash + 1);
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos && dot > 0) s.resize(dot);
    return s;
}

bool isDsdFilePath(const std::string& path) {
    std::string isoPath;
    uint32_t trkNo = 0;
    if (splitVirtualPath(path, isoPath, trkNo, true)) return true;
    const size_t slash = path.find_last_of("/\\");
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return ext == "dsf" || ext == "dff";
}

/** DoP 1.1 csend (kDsdSilenceByte = 0xAA, váltakozó 0x05/0xFA jelölővel, soha nem nulla PCM minta). */
uint8_t fillDopSilenceFrames(int32_t* outStereo, size_t frames, uint8_t startPhase) {
    static constexpr uint8_t kSilenceBytes[4] = {
        dsd::kDsdSilenceByte, dsd::kDsdSilenceByte,
        dsd::kDsdSilenceByte, dsd::kDsdSilenceByte
    };
    uint8_t phase = startPhase & 1u;
    for (size_t i = 0; i < frames; ++i) {
        phase = dsd::packDopFrames(kSilenceBytes, 1, 2, phase, outStereo + 2 * i);
    }
    return phase;
}

/** Ogg tárolójú fájl-e (a kiterjesztés szerint). */
bool isOggPath(const std::string& path) {
    if (path.size() < 4 || path[path.size() - 4] != '.') return false;
    std::string e = path.substr(path.size() - 3);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == "ogg" || e == "oga";
}

/** A betöltő szál legfeljebb ilyen sűrűn nézi a gép szabad memóriáját. */
constexpr auto kMemoryCheck = std::chrono::seconds(2);
} // namespace

FilePlayer::FilePlayer(std::unique_ptr<PlayerOutput> out) : out_(std::move(out)) {
    thread_ = std::thread([this] { decodeLoop(); });
}

FilePlayer::~FilePlayer() {
    {
        std::lock_guard<std::mutex> lk(m_);
        stopLocked();
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard<std::mutex> lk(preMu_);
        preQuit_ = true;
    }
    preCv_.notify_all();
    if (preThread_.joinable()) preThread_.join();
    unlockRingLocked();
}

// ---------------------------------------------------------------- a számok betöltése a memóriába

void FilePlayer::setPreload(bool on) {
    if (on) {
        std::lock_guard<std::mutex> lk(preMu_);
        // A vezérlő szál indítja, nem a dekódoló: annak a magra rögzítését (dedicatedCore) a betöltő szál örökölné
        if (!preThread_.joinable()) preThread_ = std::thread([this] { preloadLoop(); });
        preAsked_ = false;
    }
    preload_ = on;   // kikapcsoláskor a dekódoló szál vonja vissza a kérést
}

void FilePlayer::setPreloadProvider(PreloadProvider next) {
    {
        std::lock_guard<std::mutex> lk(preProviderMu_);
        preProvider_ = std::move(next);
    }
    preAsked_ = false;
}

void FilePlayer::setPreloadOptions(preload::Options opt) {
    std::lock_guard<std::mutex> lk(preMu_);
    preOpt_ = std::move(opt);
}

void FilePlayer::dropPreloadLocked() {
    preState_ = PreState::None;
    prePath_.clear();
    preMem_.reset();   // a szóló számnak saját hivatkozása van; a területet a betöltő szál szabadítja fel (memAll_)
}

void FilePlayer::postPreload(bool active, uint64_t afterToken, std::shared_ptr<preload::TrackMemory> cur) {
    {
        std::lock_guard<std::mutex> lk(preMu_);
        preActive_ = active;
        preAfter_ = afterToken;
        preCur_ = std::move(cur);
        ++preGen_;
    }
    preCv_.notify_all();
}

void FilePlayer::updatePreloadLocked() {
    const State st = state_.load();
    if (!preload_.load() || segs_.empty() || (st != State::Playing && st != State::Paused)) {
        if (prePosted_) postPreload(false, 0, nullptr);
        prePosted_ = false;
        preAsked_ = false;
        return;
    }
    const Segment& last = segs_.back();
    const uint64_t pos = base_.load() + rd_.load(), end = (last.jumps.empty() ? last.start : last.jumps.back().start) + last.total;
    remainSec_ = last.total > 0 && rate_ > 0 && end > pos ? static_cast<double>(end - pos) / rate_ : 0.0;
    // Ha a következő szám már az idővonalon van (vagy új hangfolyamra vár), a kérés a váltásig marad: addig a mostani következő
    // töltődik tovább, és az előző memóriája a váltáskor szabadul fel
    if (segs_.size() != 1 || pending_ || preAsked_.exchange(true)) return;
    prePosted_ = true;
    postPreload(true, last.token, last.mem);
}

std::string FilePlayer::preloadTarget(uint64_t afterToken) {
    std::lock_guard<std::mutex> lk(preProviderMu_);
    std::string path, iso;
    uint32_t trk = 0;
    if (!preProvider_ || !preProvider_(afterToken, path)) return {};
    // több GB-os SACD ISO-t nem töltünk be; a CUE-s lemez következő száma ugyanabban a fájlban van, mint a mostani
    return splitVirtualPath(path, iso, trk, true) || cue::isTrackPath(path) ? std::string() : path;
}

std::shared_ptr<preload::TrackMemory> FilePlayer::newMemory(const std::string& path, uint64_t bytes, preload::Skip& why) {
    if (bytes == 0) {
        why = preload::Skip::ReadError;
        return nullptr;
    }
    preload::Options opt;
    { std::lock_guard<std::mutex> lk(preMu_); opt = preOpt_; }
    if (bytes > preload::resolveLimits(opt, opt.memory ? opt.memory() : preload::systemMemory()).maxBytes) {
        why = preload::Skip::TooBig;
        return nullptr;
    }
    auto mem = std::make_shared<preload::TrackMemory>(path, bytes, memBudget_, std::move(opt));
    std::lock_guard<std::mutex> lk(preMu_);
    memAll_.push_back(mem);
    return mem;
}

bool FilePlayer::nextIsUrgent() const {
    // A fej betöltésének háromszorosa és 15 s a felpörgésre; mérés híján 5 MB/s-mal számolva
    const double speed = preSpeed_ > 0.0 ? preSpeed_ : 5e6;
    const double lead = std::clamp(3.0 * static_cast<double>(preload::kHeadBytes) / speed + 15.0, 30.0, 120.0);
    return remainSec_.load() < lead;
}

void FilePlayer::pickNextMemory(std::unique_lock<std::mutex>& lk, uint64_t gen) {
    const uint64_t after = preAfter_;
    const auto cur = preCur_;
    lk.unlock();
    const std::string path = preloadTarget(after);
    lk.lock();
    if (preQuit_ || preGen_ != gen || (preState_ != PreState::None && path == prePath_)) return;
    dropPreloadLocked();
    prePath_ = path;
    if (path.empty()) {
        preState_ = PreState::Failed;   // nincs következő szám, vagy nem tölthető be: a következő kérésig nincs teendő
        return;
    }
    preState_ = PreState::Loading;
    if (cur && cur->path() == path) {   // egy szám ismétlése: ugyanaz a memória
        preMem_ = cur;
        return;
    }
    const preload::Options opt = preOpt_;
    lk.unlock();
    preload::Skip why = preload::Skip::None;
    const uint64_t bytes = preload::fileBytes(path);
    auto mem = newMemory(path, bytes, why);
    if (!mem && bytes > preload::kHeadBytes) {
        // Az egész nem fér be: csak az eleje kerül be, közvetlenül a váltás előtt
        mem = std::make_shared<preload::TrackMemory>(path, bytes, memBudget_, opt, preload::kHeadBytes);
        mem->setSkip(why);
    }
    if (mem) {   // a mappa képe is most, amíg a lemez úgyis jár: számváltáskor a dekódoló szál ne várjon rá
        std::string mime, cover;
        library::folderCover(path, mime, cover);
        mem->setCover(std::move(mime), std::move(cover));
    }
    lk.lock();
    if (preGen_ != gen) {   // közben más kérés jött: a következő kör újra választ
        dropPreloadLocked();
        return;
    }
    preMem_ = std::move(mem);
    if (preMem_ && std::find(memAll_.begin(), memAll_.end(), preMem_) == memAll_.end()) memAll_.push_back(preMem_);
    if (!preMem_ || preMem_->skip() != preload::Skip::None) preState_ = PreState::Failed;
}

bool FilePlayer::loadStep(std::unique_lock<std::mutex>& lk, uint64_t gen) {
    const auto cur = preCur_, next = preMem_;
    // A szóló számnak eddig csak az eleje fért be, az előző mellett: annak a helye most már szabad
    if (cur && cur->skip() == preload::Skip::NoSpace && cur->granted() && preGrowGen_ != gen) {
        preGrowGen_ = gen;
        lk.unlock();
        if (cur->grow()) cur->setSkip(preload::Skip::None);
        lk.lock();
        return true;
    }
    const bool curTodo = cur && cur->skip() == preload::Skip::None && !cur->complete();
    const bool own = next && next != cur;
    const uint64_t headBytes = own ? std::min<uint64_t>(preload::kHeadBytes, next->size()) : 0;
    const auto headTodo = [&] { return own && next->loadedBytes() < headBytes; };
    const bool headOnly = own && next->skip() != preload::Skip::None;
    const auto stale = [&] {
        std::lock_guard<std::mutex> l(preMu_);
        return preQuit_ || preGen_ != gen || std::chrono::steady_clock::now() - preMemCheck_ > kMemoryCheck;
    };
    const bool urgent = headTodo() && preState_ != PreState::None && nextIsUrgent() && !(headOnly && next->skip() == preload::Skip::ReadError);
    if (curTodo && !urgent) {
        lk.unlock();
        using Load = preload::TrackMemory::Load;
        if (!cur->grant()) {
            cur->setSkip(preload::Skip::NoSpace);
        } else {
            // Nem fér bele a mostani a következő eleje előtt, ha lassú a forrás: olyankor félbemarad, és utána folytatódik
            const Load r = cur->load([&] { return stale() || (headTodo() && next->skip() != preload::Skip::ReadError && nextIsUrgent()); });
            if (r == Load::Failed) cur->setSkip(preload::Skip::ReadError);
            if (cur->bytesPerSecond() > 0.0) preSpeed_ = cur->bytesPerSecond();
        }
        lk.lock();
        return true;
    }
    if (!own) {
        if (next && preState_ == PreState::Loading && (cur->complete() || cur->skip() != preload::Skip::None))
            preState_ = cur->complete() ? PreState::Done : PreState::Failed;
        return false;
    }
    if (headOnly ? !urgent : preState_ != PreState::Loading) return false;
    lk.unlock();
    const auto wait = [&] {
        // A lejátszó olvasása az első: amíg a puffere félig üres (pl. ugyanarról a lassú lemezről olvas), a betöltés vár
        for (;;) {
            if (stale()) return true;
            const bool low = state_.load() == State::Playing && !eof_.load() && bufferedFrames() < ringCap_.load() / 2;
            if (!low) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    };
    preload::Skip why = preload::Skip::None;
    bool done = false;
    if (!next->grant()) {
        why = preload::Skip::NoSpace;
    } else {
        const auto r = next->load(wait, urgent ? headBytes : UINT64_MAX);
        if (r == preload::TrackMemory::Load::Failed) why = preload::Skip::ReadError;
        done = next->complete();
        if (next->bytesPerSecond() > 0.0) preSpeed_ = next->bytesPerSecond();
    }
    std::shared_ptr<preload::TrackMemory> head;
    if (why == preload::Skip::NoSpace && !headOnly && next->size() > preload::kHeadBytes) {
        preload::Options opt;
        { std::lock_guard<std::mutex> l(preMu_); opt = preOpt_; }
        head = std::make_shared<preload::TrackMemory>(next->path(), next->size(), memBudget_, std::move(opt), preload::kHeadBytes);
        head->setSkip(why);
        std::string mime, cover;
        if (next->cover(mime, cover)) head->setCover(std::move(mime), std::move(cover));
    } else if (why != preload::Skip::None) {
        next->setSkip(why);
    }
    lk.lock();
    if (preMem_ != next) return true;   // közben átvette a lejátszó, vagy más szám következik
    if (head) {
        memAll_.push_back(head);
        preMem_ = std::move(head);
        preState_ = PreState::Failed;
    } else if (why != preload::Skip::None) {
        if (why == preload::Skip::NoSpace) preMem_.reset();
        preState_ = PreState::Failed;
    } else if (done) {
        preState_ = PreState::Done;
    }
    return true;
}

void FilePlayer::relieveMemory(std::unique_lock<std::mutex>& lk) {
    preMemCheck_ = std::chrono::steady_clock::now();
    if (memAll_.empty()) return;
    const auto cur = preCur_;
    const preload::Options opt = preOpt_;
    lk.unlock();
    const preload::MemoryInfo info = opt.memory ? opt.memory() : preload::systemMemory();
    const bool low = info.available < preload::resolveLimits(opt, info).reserveBytes / 2;
    lk.lock();
    if (!low) return;
    // 2 hivatkozás: a memAll_ és a preMem_; ha a lejátszó már átvette, az a szóló (vagy mindjárt szóló) szám
    if (preMem_ && preMem_ != cur && preMem_->granted() && preMem_.use_count() == 2) {
        preMem_.reset();
        preState_ = PreState::Failed;
        return;
    }
    if (!cur || !cur->granted()) return;
    lk.unlock();
    if (cur->release()) cur->setSkip(preload::Skip::NoSpace);   // a fájlból folytatódik; ha az nem érhető el, marad
    lk.lock();
}

void FilePlayer::syncMemoryLocks(std::unique_lock<std::mutex>& lk) {
    preLockDirty_ = false;
    const std::shared_ptr<preload::TrackMemory> mems[] = { preCur_, preMem_ };
    lk.unlock();
    for (const auto& m : mems) {   // a szóló és a következő lehet ugyanaz: másodszor már nincs teendő
        if (!m) continue;
        if (memLock_.load()) m->lockPages();
        else m->unlockPages();
    }
    lk.lock();
}

void FilePlayer::setMemoryLock(bool on) {
    if (memLock_.exchange(on) == on) return;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (on) lockRingLocked();
        else unlockRingLocked();
    }
    {
        std::lock_guard<std::mutex> lk(preMu_);
        preLockDirty_ = true;
    }
    preCv_.notify_all();
}

void FilePlayer::lockRingLocked() {
    if (!memLock_.load()) return;
    if (!wideRing_.empty() && wideLockBytes_ == 0 && pagelock::lock(wideRing_.data(), wideRing_.size() * sizeof(double)))
        wideLockBytes_ = wideRing_.size() * sizeof(double);
    if (ringLockPtr_) return;
    const bool dop = dopActive_.load();
    void* p = dop ? static_cast<void*>(dopRing_.data()) : static_cast<void*>(ring_.data());
    const size_t n = dop ? dopRing_.size() * sizeof(int32_t) : ring_.size() * sizeof(float);
    if (!pagelock::lock(p, n)) return;
    ringLockPtr_ = p;
    ringLockBytes_ = n;
}

void FilePlayer::unlockRingLocked() {
    if (ringLockPtr_) pagelock::unlock(ringLockPtr_, ringLockBytes_);
    ringLockPtr_ = nullptr;
    ringLockBytes_ = 0;
    if (wideLockBytes_) pagelock::unlock(wideRing_.data(), wideLockBytes_);
    wideLockBytes_ = 0;
}

FilePlayer::LockInfo FilePlayer::memoryLockInfo() const {
    std::lock_guard<std::mutex> lk(m_);
    LockInfo k;
    k.want = dopActive_.load() ? dopRing_.size() * sizeof(int32_t) : ring_.size() * sizeof(float) + wideRing_.size() * sizeof(double);
    k.locked = ringLockBytes_ + wideLockBytes_;
    const Segment* a = state_.load() != State::Idle ? audibleLocked() : nullptr;
    if (a && a->mem && a->mem->skip() == preload::Skip::None) {
        k.want += a->mem->size();
        k.locked += a->mem->lockedBytes();
    }
    return k;
}

bool FilePlayer::audibleIsLive() const {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = state_.load() != State::Idle ? audibleLocked() : nullptr;
    return a && a->skip == preload::Skip::Live;
}

void FilePlayer::readSchedRT() noexcept {
    schedAsk_.store(false, std::memory_order_relaxed);
#if defined(__linux__)
    // A 0 a hívó szál; a glibc pthread_getschedparam-ja zárolna
    const int policy = ::sched_getscheduler(0);
    sched_param sp{};
    if (policy < 0 || ::sched_getparam(0, &sp) != 0) return;
    using K = ThreadSched::Kind;
    const int kind = policy & ~SCHED_RESET_ON_FORK;
    const K k = kind == SCHED_FIFO ? K::Fifo : kind == SCHED_RR ? K::Rr : K::Normal;
    sched_.store(static_cast<uint32_t>(k) | static_cast<uint32_t>(sp.sched_priority) << 8, std::memory_order_relaxed);
#endif
}

FilePlayer::ThreadSched FilePlayer::threadSched() const {
    ThreadSched t;
#if defined(__linux__)
    const uint32_t v = sched_.load(std::memory_order_relaxed);
    t.kind = static_cast<ThreadSched::Kind>(v & 0xff);
    t.priority = static_cast<int>(v >> 8);
#else
    if (out_ && out_->threadIsMmcss()) t.kind = ThreadSched::Kind::Mmcss;
#endif
    return t;
}

void FilePlayer::preloadLoop() {
    std::vector<std::shared_ptr<preload::TrackMemory>> dead;
    std::unique_lock<std::mutex> lk(preMu_);
    while (!preQuit_) {
        const uint64_t gen = preGen_;
        if (!preActive_) dropPreloadLocked();
        else pickNextMemory(lk, gen);
        for (auto it = memAll_.begin(); it != memAll_.end();) {   // amit már senki más nem tart
            if (it->use_count() == 1) {
                dead.push_back(std::move(*it));
                it = memAll_.erase(it);
            } else {
                ++it;
            }
        }
        if (!dead.empty()) {
            lk.unlock();
            dead.clear();
            lk.lock();
        }
        if (preQuit_ || preGen_ != gen) continue;
        if (std::chrono::steady_clock::now() - preMemCheck_ > kMemoryCheck) relieveMemory(lk);
        if (preQuit_ || preGen_ != gen) continue;
        syncMemoryLocks(lk);
        if (preQuit_ || preGen_ != gen) continue;
        if (preActive_ && loadStep(lk, gen)) continue;
        const auto changed = [&] { return preQuit_ || preGen_ != gen || preLockDirty_; };
        if (memAll_.empty()) preCv_.wait(lk, changed);
        else preCv_.wait_for(lk, kMemoryCheck, changed);   // a szabad memória, és a be nem férő szám elejének ideje
    }
    dropPreloadLocked();
    preCur_.reset();
    memAll_.clear();
}

std::shared_ptr<preload::TrackMemory> FilePlayer::takePreload(const std::string& path) {
    std::lock_guard<std::mutex> lk(preMu_);
    return path == prePath_ ? preMem_ : nullptr;
}

std::shared_ptr<preload::TrackMemory> FilePlayer::memoryInUseLocked(const std::string& path) const {
    for (const Segment& s : segs_)
        if (s.mem && s.path == path) return s.mem;
    return nullptr;
}

std::string FilePlayer::preloadJson() const {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = state_.load() != State::Idle ? audibleLocked() : nullptr;
    const char* state = "off";
    const char* reason = "";
    int pct = 0;
    if (a && a->mem && a->mem->complete()) {
        state = "memory";
        pct = 100;
    } else if (a && preload_.load()) {
        const preload::Skip why = a->mem ? a->mem->skip() : a->skip;
        if (why == preload::Skip::None) {
            state = "loading";
            pct = static_cast<int>(std::min<uint64_t>(99, a->mem->loadedBytes() * 100 / std::max<uint64_t>(a->bytes, 1)));
        } else {
            state = "skipped";
            reason = preload::skipName(why);
        }
    }
    char b[128];
    std::snprintf(b, sizeof(b), "{\"state\":\"%s\",\"reason\":\"%s\",\"pct\":%d,\"mb\":%.1f}", state, reason, pct,
                  a ? static_cast<double>(a->bytes) / (1024.0 * 1024.0) : 0.0);
    return b;
}

float FilePlayer::gainFor(const TrackTags& t) const {
    const int mode = rgMode_.load();
    if (mode == 0) return 1.0f;
    float g = mode == 2 && !std::isnan(t.rgAlbumGain) ? t.rgAlbumGain : t.rgTrackGain;
    float peak = mode == 2 && !std::isnan(t.rgAlbumGain) ? t.rgAlbumPeak : t.rgTrackPeak;
    if (std::isnan(g) && mode == 1 && !std::isnan(t.rgAlbumGain)) {   // a számé helyett az albumé: a csúcsával együtt
        g = t.rgAlbumGain;
        if (std::isnan(peak)) peak = t.rgAlbumPeak;
    }
    if (std::isnan(g)) return 1.0f;   // címke nélkül a szám érintetlen
    float lin = std::pow(10.0f, (g + rgPreampDb_.load()) / 20.0f);
    if (rgPreventClip_.load() && !std::isnan(peak) && peak > 0.0f) lin = std::min(lin, 1.0f / peak);
    return lin;
}

void FilePlayer::setReplayGain(int mode, float preampDb, bool preventClip) {
    rgMode_ = std::clamp(mode, 0, 2);
    rgPreampDb_ = std::clamp(preampDb, -15.0f, 15.0f);
    rgPreventClip_ = preventClip;
    std::lock_guard<std::mutex> lk(m_);
    for (Segment& s : segs_) if (s.dec) s.gain = gainFor(s.dec->tags());
    if (pending_ && pending_->dec) pending_->gain = gainFor(pending_->dec->tags());
}

float FilePlayer::currentGainDb() const {
    if (dopActive_.load()) return 0.0f;   // DoP módban a ReplayGain és minden mintamódosítás kimarad
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = audibleLocked();
    return a && a->gain > 0.0f ? 20.0f * std::log10(a->gain) : 0.0f;
}

bool FilePlayer::samplesIntact(const DirectOutput* direct) const {
    if (dopActive_.load() || outputReleased_.load() || state_.load() == State::Idle) return true;
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = audibleLocked();
    if (!a || !a->dec) return true;
    const bool wide = a->dec->wide();
    if (wide && !(direct && direct->takesExact && plainWideLocked(*a))) return false;
    if (a->gain != 1.0f || a->channels > 2) return false;
    if (!direct) return true;
    if (direct->volumeTouches || direct->intBits < 0) return false;
    if (direct->intBits == 0) return true;
    // Egész forrásnál a bitek száma dönt; lebegőpontos, veszteséges vagy átalakított mintavételűnél csak a mérés
    const uint32_t src = upsampleActive_.load() ? 0u : a->dec->bitsPerSample();
    return src > 0 && src <= (wide ? 32u : 24u) ? src <= static_cast<uint32_t>(direct->intBits) : direct->measuredExact;
}

std::string FilePlayer::dopFallbackReason() const {
    std::lock_guard<std::mutex> lk(m_);
    return dopFallback_;
}

void FilePlayer::setDsdDop(bool on) {
    if (dsdDop_.exchange(on) == on) return;
    reopenAudible(/*dsdOnly=*/true);
}

void FilePlayer::reopenOutput() {
    reopenAudible(/*dsdOnly=*/false);
}

bool FilePlayer::audibleIsPlainFile() const {
    std::unique_lock<std::mutex> lk(m_, std::try_to_lock);
    if (lk.owns_lock()) {
        const Segment* a = state_.load() != State::Idle ? audibleLocked() : nullptr;
        std::string iso;
        uint32_t trk = 0;
        plainFileSeen_.store(a && !a->path.empty() && a->total > 0 && !splitVirtualPath(a->path, iso, trk, true) &&
                                 !cue::isTrackPath(a->path),
                             std::memory_order_relaxed);
    }
    return plainFileSeen_.load(std::memory_order_relaxed);
}

bool FilePlayer::reopenForSettings() {
    return reopenAudible(/*dsdOnly=*/false, /*keepLeadOnRateChange=*/true);
}

bool FilePlayer::reopenAudible(bool dsdOnly, bool keepLeadOnRateChange) {
    // Elengedett kimenet (releaseOutput): most más használja a DAC-ot, nem nyitjuk meg; a play() az akkori
    // beállítással (WASAPI / ASIO) nyitja újra
    if (outputReleased_.load()) return false;
    dropPrefetched();
    std::string reopenPath;
    uint64_t reopenToken = 0;
    double reopenPos = 0.0;
    State prevState = State::Idle;
    uint32_t prevRate = 0;
    {
        std::lock_guard<std::mutex> lk(m_);
        prevState = state_.load();
        prevRate = rate_;
        const Segment* a = audibleLocked();
        if (prevState != State::Idle && a && (!dsdOnly || isDsdFilePath(a->path) || (a->dec && a->dec->dsdSampleRate() > 0))) {
            reopenPath = a->path;
            reopenToken = a->token;
            const uint64_t t = audibleFrame();
            reopenPos = rate_ ? static_cast<double>(trackFrame(*a, t)) / rate_ : 0.0;
        }
    }
    if (reopenPath.empty()) return false;
    if (!dsdOnly) forceNewStream_ = true;
    if (!openInternal(reopenPath, nullptr, reopenToken, /*bypassUpsample=*/false,
                      /*runBeforePlay=*/(prevState == State::Playing))) {
        return false;
    }
    if (reopenPos > 0.0) {
        // A tekerés eldobná az új hangfolyam eleji csendet. Ha a beállítás miatt a kimenet mintavétele változott, a
        // DAC (kizárólagos módban) most áll át az új órajelre: a csend a tekerés után is megmarad (terv 9.4 b).
        bool settle = false;
        if (keepLeadOnRateChange) {
            std::lock_guard<std::mutex> lk(m_);
            settle = rate_ != prevRate;
        }
        seekInternal(reopenPos, settle);
    }
    if (prevState == State::Paused) pauseInternal(/*fadeOut=*/false);
    return true;
}

std::unique_ptr<FilePlayer::Segment> FilePlayer::makeSegment(const std::string& path, std::string* error, uint64_t token,
                                                             bool bypassUpsample,
                                                             std::shared_ptr<preload::TrackMemory> mem,
                                                             AudioDecoder* previous) {
    std::string virtIso;
    uint32_t virtTrk = 0;
    const bool isCue = cue::isTrackPath(path);
    const bool isVirtual = isCue || splitVirtualPath(path, virtIso, virtTrk, true);
    preload::Skip skip = isCue ? preload::Skip::Cue : isVirtual ? preload::Skip::Sacd : preload::Skip::Direct;
    uint64_t bytes = 0;
    if (!preload_.load() || isVirtual) {
        mem.reset();
    } else {
        if (!mem) mem = takePreload(path);
        bytes = mem ? mem->size() : preload::fileBytes(path);
        if (!mem) mem = newMemory(path, bytes, skip);
        if (mem && !mem->complete() && isOggPath(path)) mem.reset();   // csak egyben olvasható a memóriából (VorbisDecoder)
    }
    auto dec = isCue && previous ? previous->openNext(path) : nullptr;   // a lemez következő száma: újranyitás nélkül
    if (!dec) dec = openDecoder(path, error, /*probe=*/false, mem);
    if (!dec && mem) {   // a betöltött bájtokból nem nyitható meg: a fájlból próbáljuk
        mem.reset();
        skip = preload::Skip::ReadError;
        dec = openDecoder(path, error);
    }
    if (!dec) return nullptr;
    auto s = std::make_unique<Segment>();
    s->mem = std::move(mem);
    s->skip = skip;
    s->bytes = bytes;
    s->gain = gainFor(dec->tags());
    s->path = path;
    s->channels = dec->channels();
    s->total = dec->totalFrames();
    s->title = dec->tags().title.empty() ? fileStem(path) : dec->tags().title;
    if (!dec->tags().art.empty()) s->artId = media::hashId(dec->tags().art);
    else {   // a mappa képe; a következő számét a betöltő szál már beolvasta
        if (!s->mem || !s->mem->cover(s->coverMime, s->cover)) library::folderCover(path, s->coverMime, s->cover);
        if (!s->cover.empty()) s->artId = media::hashId(s->cover);
    }
    s->token = token;
    s->bypassUpsample = bypassUpsample;
    const bool nativeDsd = dsdDop_.load() && (isDsdFilePath(path) || (isCue && dec->dsdSampleRate() > 0));
    if (nativeDsd && !out_->dopAllowed()) {
        s->dsdRate = dec->dsdSampleRate();
        s->dopFallback = "volume";       // lehalkítva: natívan teljes szinten szólna
    } else if (nativeDsd) {
        std::string rawErr;
        auto raw = dsd::openDsdRawFile(path, &rawErr, s->mem);
        if (raw) {
            s->dsdRate = raw->info().dsdSampleRate;
            if (raw->info().channels >= 1 && raw->info().channels <= 2 && raw->info().dopSampleRate > 0) {
                s->dopRate = raw->info().dopSampleRate;
                s->dopTotal = (raw->totalChannelBytes() + 1ULL) / 2ULL;
                s->dopRaw = std::move(raw);
            } else {
                s->dopFallback = "format";
            }
        } else {
            s->dopFallback = "format";
        }
    }
    s->dec = std::move(dec);
    return s;
}

void FilePlayer::setBeforePlayCallback(BeforePlayCallback cb) {
    std::lock_guard<std::mutex> lk(beforePlayMu_);
    beforePlay_ = std::move(cb);
}

void FilePlayer::setPlayGate(std::function<std::string()> gate) {
    std::lock_guard<std::mutex> lk(beforePlayMu_);
    playGate_ = std::move(gate);
}

std::string FilePlayer::invokeBeforePlay() {
    BeforePlayCallback cb;
    std::function<std::string()> gate;
    {
        std::lock_guard<std::mutex> lk(beforePlayMu_);
        cb = beforePlay_;
        gate = playGate_;
    }
    if (cb) cb();
    return gate ? gate() : std::string();
}

bool FilePlayer::open(const std::string& path, std::string* error, uint64_t token, bool bypassUpsample) {
    { std::lock_guard<std::mutex> lk(m_); loopA_ = loopB_ = -1.0; }
    return openInternal(path, error, token, bypassUpsample, /*runBeforePlay=*/true);
}

bool FilePlayer::openInternal(const std::string& path, std::string* error, uint64_t token, bool bypassUpsample, bool runBeforePlay) {
    std::string err;
    std::shared_ptr<preload::TrackMemory> have;
    {
        std::lock_guard<std::mutex> lk(m_);
        have = memoryInUseLocked(path);
    }
    // A fájl megnyitása a m_ zár nélkül; a betöltés soha nem ezen a szálon fut, ezért az indítás nem vár rá
    auto seg = makeSegment(path, &err, token, bypassUpsample, std::move(have));
    if (!seg) {
        if (error) *error = err;
        return false;
    }
    // Csak sikeres fájlmegnyitás után (és a m_ zár nélkül) állítjuk meg a külső lejátszókat
    if (runBeforePlay)
        if (const std::string why = invokeBeforePlay(); !why.empty()) {
            if (error) *error = why;
            return false;
        }
    return openSegment(std::move(seg), error);
}

bool FilePlayer::openStream(std::unique_ptr<AudioDecoder> dec, const std::string& title, std::string* error, uint64_t token) {
    if (!dec || dec->channels() == 0 || dec->sampleRate() == 0) {
        if (error) *error = "format";
        return false;
    }
    if (const std::string why = invokeBeforePlay(); !why.empty()) {
        if (error) *error = why;
        return false;
    }
    auto s = std::make_unique<Segment>();
    s->channels = dec->channels();
    s->total = 0;           // ismeretlen hossz: nem tekerhető
    s->title = title;
    s->token = token;
    s->skip = preload::Skip::Live;
    s->dec = std::move(dec);
    return openSegment(std::move(s), error);
}

bool FilePlayer::openSegment(std::unique_ptr<Segment> seg, std::string* error) {
    std::lock_guard<std::mutex> lk(m_);
    const State st = state_.load();
    const bool curDop = dopActive_.load();
    const bool nextDop = seg->dopRaw != nullptr;
    const uint32_t nextSrcRate = nextDop ? seg->dopRate : seg->dec->sampleRate();
    bool nextFilterOnly = false;
    const uint32_t nextTargetRate = decideTargetRate(nextSrcRate, seg->bypassUpsample, nextDop || (seg->dsdRate > 0), &nextFilterOnly);
    // reopenOutput(): a kimenetet mindenképp újra kell nyitni (pl. WASAPI ↔ ASIO), a szám cseréje nem elég
    const bool forceNew = forceNewStream_.exchange(false);
    // A szűrő a DAC rátáján mód váltása (be / ki) azonos mintavételnél is új átalakítót kér
    if (!forceNew && !outputReleased_.load() && st != State::Idle && !segs_.empty() && curDop == nextDop &&
        nextTargetRate == rate_ && out_->settlesOnRateChange() &&
        (!upsampleActive_.load() || nextSrcRate == upsampleSrcRate_.load()) && nextFilterOnly == isUpsampleFilterOnly()) {
        replaceTrackLocked(std::move(seg), st != State::Playing);
        return true;
    }
    const bool modeChanged = (st != State::Idle && curDop != nextDop);
    stopLocked();
    return startStreamLocked(std::move(seg), error, modeChanged);
}

void FilePlayer::replaceTrackLocked(std::unique_ptr<Segment> seg, bool streamStopped) {
    ++pauseWaitEpoch_;
    preAsked_ = false;
    pausePending_.store(false, std::memory_order_release);
    settleEpoch_.fetch_add(1, std::memory_order_relaxed);   // kézi számváltás: a puffer ürül és újratölt
    // Friss szűrő: a régi szám benne maradt vége ne szóljon az új elején, és a kiürített szűrő ne kapjon bemenetet (#161).
    // A kimenet zárja előtt: a szűrőt csak a dekóder használja (m_ alatt), a hangszál közben a régi pufferből szól.
    if (upsampleActive_.load()) upsampler_.clear();
    out_->lock();                       // a render most nem fut: a puffer biztonságosan üríthető
    out_->clearDspPauseFade();
    resetFadeRtLocked();
    const bool dop = dopActive_.load() && seg->dopRaw != nullptr;
    if (dop) {
        seg->total = seg->dopTotal;
        dopDsdRate_ = seg->dsdRate;
        dopFallback_.clear();
    } else {
        dopDsdRate_ = seg->dsdRate;
        dopFallback_ = seg->dopFallback;
        if (upsampleActive_.load() && seg->total > 0 && upsampleSrcRate_.load() > 0) {
            seg->total = static_cast<uint64_t>(std::round(static_cast<double>(seg->dec->totalFrames()) * rate_ / upsampleSrcRate_.load()));
        }
    }
    seg->start = 0;
    seg->end = UINT64_MAX;
    segs_.clear();
    segs_.push_back(std::move(*seg));
    pending_.reset();
    wr_ = rd_ = played_ = base_ = 0;
    eof_ = finished_ = draining_ = false;
    out_->flush();                      // az előző szám pufferben maradt része ne szóljon
    // Ha a kimenet állt (szünet / a szám vége), az újrainduláskor a DAC újra szinkronizál: teljes csenddel kezd.
    // Azonos DSD-fokozatú számok közötti lejátszás közbeni váltáskor a kimenet nem nyílik újra, de egy rövid,
    // páros keretszámú DSD-csend elsimítja a két független sigma-delta bitfolyam közötti átmenetet.
    const uint64_t settleFrames = static_cast<uint64_t>(rate_) * kRateSettleMs / 1000;
    const uint64_t dsdSwitchFrames = (static_cast<uint64_t>(rate_) * kDsdSwitchSilenceMs / 1000) & ~uint64_t(1);
    leadTotal_ = streamStopped ? (dop ? (settleFrames & ~uint64_t(1)) : settleFrames)
                               : (dop ? dsdSwitchFrames : 0);
    leadIn_ = leadTotal_.load();
    if (dop) dopPhase_ = dopRenderPhase_;
    out_->unlock();
    prefillLocked();
    state_ = State::Playing;
    out_->setActive(true);
    cv_.notify_all();
}

bool FilePlayer::startStreamLocked(std::unique_ptr<Segment> seg, std::string* error, bool modeChanged) {
    ++pauseWaitEpoch_;
    preAsked_ = false;
    pausePending_.store(false, std::memory_order_release);
    if (out_) out_->clearDspPauseFade();
    resetFadeRtLocked();
    settleEpoch_.fetch_add(1, std::memory_order_relaxed);   // új hangfolyam: indulás, új mintavétel, újranyitás
    if (seg->dopRaw) {
        std::string dopErr;
        if (out_->openDop(seg->dopRate, [this](int32_t* d, size_t n) { renderDop(d, n); }, &dopErr)) {
            dopActive_ = true;
            dopDsdRate_ = seg->dsdRate;
            dopFallback_.clear();
            rate_ = seg->dopRate;
            engineInUse_.store(-1, std::memory_order_relaxed);
            precisionInUse_.store(0, std::memory_order_relaxed);
            targetRateInUse_.store(seg->dopRate, std::memory_order_relaxed);
            seg->total = seg->dopTotal;
            seg->start = 0;
            seg->end = UINT64_MAX;
            segs_.clear();
            segs_.push_back(std::move(*seg));
            pending_.reset();
            ringFrames_ = std::max<size_t>(rate_, kChunkFrames * 2);
            ringCap_ = ringFrames_;
            unlockRingLocked();
            dropWideRingLocked();
            dopRing_.assign(ringFrames_ * 2, 0);
            lockRingLocked();
            wr_ = rd_ = played_ = base_ = 0;
            eof_ = finished_ = draining_ = false;
            dopPhase_ = 0;
            dopRenderPhase_ = 0;
            leadIn_ = 0;
            leadTotal_ = 0;
            if (out_->settlesOnRateChange() || modeChanged) {
                // DoP-indítás és PCM<->DoP váltás: kRateSettleMs DoP-csend (kDsdSilenceByte = 0xAA csomagolva,
                // páros keretszámmal, hogy a csend után az első DoP adatkeret is 0x05 jelölővel induljon).
                leadTotal_ = (static_cast<uint64_t>(rate_) * kRateSettleMs / 1000) & ~uint64_t(1);
                leadIn_ = leadTotal_.load();
            }
            prefillLocked();
            state_ = State::Playing;
            out_->setActive(true);
            cv_.notify_all();
            return true;
        }
        // A hangeszköz nem fogadta el a DoP formátumot / mintavételt: visszalépés PCM-átalakításra
        seg->dopRaw.reset();
        seg->dopFallback = dopErr.empty() ? "format" : dopErr;
    }
    dopActive_ = false;
    dopDsdRate_ = seg->dsdRate;
    dopFallback_ = seg->dopFallback;
    const uint32_t srcRate = seg->dec->sampleRate();
    const bool isDsd = (seg->dsdRate > 0);
    bool filterOnly = false;
    const uint32_t targetRate = decideTargetRate(srcRate, seg->bypassUpsample, isDsd, &filterOnly);

    if (targetRate != srcRate || filterOnly) {   // felfelé, lefelé (a kimenet a forrást nem tudja), vagy szűrő a DAC rátáján
        upsampleActive_ = true;
        upsampleFilterOnly_ = filterOnly;
        upsampleSrcRate_ = srcRate;
        upsampleTargetRate_ = targetRate;
        // Szálak: 2 = kért; automatikus = 2 szál a nagy célmintavételeknél (≥ 352,8 kHz), ha van legalább 4 mag.
        // Szűrő a DAC rátáján: a felhasználói szűrő a köztes 2·srcRate-en számol, a döntés ehhez igazodik.
        const uint32_t workRate = filterOnly ? srcRate * 2 : targetRate;
        const int thr = upsampleOpts_.upsampleThreads == 2 ? 2
                      : upsampleOpts_.upsampleThreads == 1 ? 1
                      : (workRate >= 352800 && load::logicalCores() >= 4 ? 2 : 1);
        upsampler_.setThreads(thr);
        upsampleThreadsUsed_ = thr;
        if (filterOnly) {
            upsampler_.initFilterOnly(srcRate, 2, upsampleOpts_);
        } else {
            // Lefelé a külön választott motor számol (a szűrő többi beállítása közös)
            audioopt::AudioOptions convOpts = upsampleOpts_;
            if (targetRate < srcRate && upsampleOpts_.downsampleEngine >= 0) convOpts.upsampleEngine = upsampleOpts_.downsampleEngine;
            upsampler_.initWithOptions(srcRate, targetRate, 2, convOpts);
        }
        engineInUse_.store(upsampler_.engineType(), std::memory_order_relaxed);
        precisionInUse_.store(upsampleOpts_.upsamplePrecision, std::memory_order_relaxed);
        targetRateInUse_.store(targetRate, std::memory_order_relaxed);
        rate_ = targetRate;
        if (seg->total > 0) {
            seg->total = static_cast<uint64_t>(std::round(static_cast<double>(seg->dec->totalFrames()) * targetRate / srcRate));
        }
    } else {
        upsampleActive_ = false;
        upsampleFilterOnly_ = false;
        upsampleSrcRate_ = srcRate;
        upsampleTargetRate_ = srcRate;
        engineInUse_.store(-1, std::memory_order_relaxed);
        precisionInUse_.store(0, std::memory_order_relaxed);
        targetRateInUse_.store(srcRate, std::memory_order_relaxed);
        upsampler_.reset();
        rate_ = srcRate;
    }

    seg->start = 0;
    seg->end = UINT64_MAX;
    segs_.clear();
    segs_.push_back(std::move(*seg));
    pending_.reset();
    ringFrames_ = std::max<size_t>(rate_, kChunkFrames * 2);   // kb. 1 s
    ringCap_ = ringFrames_;
    unlockRingLocked();
    dropWideRingLocked();
    ring_.assign(ringFrames_ * 2, 0.0f);
    lockRingLocked();
    modRing_.assign(ringFrames_, 0u);
    preDspModified_.store(false, std::memory_order_relaxed);
    wr_ = rd_ = played_ = base_ = 0;
    eof_ = finished_ = draining_ = false;
    std::string err;
    leadIn_ = 0;
    leadTotal_ = 0;
    outputHeld_ = false;
    if (!out_->openWide(rate_, plainWideLocked(segs_.front()), [this](float* s, double* x, size_t n) { return renderWide(s, x, n); }, &err)) {
        if (out_->heldBack()) {
            // Hangerő-védelem: a szám betöltve, a helyén szünetel. Igaz a válasz, hogy a sor ne ugorja át sorban a számokat.
            outputReleased_ = outputHeld_ = true;
            state_ = State::Paused;
            if (error) *error = err;
            cv_.notify_all();
            return true;
        }
        segs_.clear();
        state_ = State::Idle;
        engineInUse_.store(-1, std::memory_order_relaxed);
        precisionInUse_.store(0, std::memory_order_relaxed);
        targetRateInUse_.store(0, std::memory_order_relaxed);
        if (error) *error = err.empty() ? "A hangkimenet nem nyitható meg." : err;
        return false;
    }
    // Kattanásmentes indulás: kizárólagos módban (és DoP<->PCM váltáskor) minden új hangfolyam rövid csenddel kezd,
    // amíg a DAC az új órajelre és üzemmódra áll és elnémítását feloldja
    if (out_->settlesOnRateChange() || modeChanged) {
        leadTotal_ = static_cast<uint64_t>(rate_) * kRateSettleMs / 1000;
        leadIn_ = leadTotal_.load();
    }
    prefillLocked();                     // az első adag már az indítás előtt a pufferben van
    state_ = State::Playing;
    out_->setActive(true);
    cv_.notify_all();
    return true;
}

void FilePlayer::setNextProvider(NextProvider next) {
    std::lock_guard<std::mutex> lk(m_);
    next_ = std::move(next);
}

void FilePlayer::dropPrefetched() {
    std::lock_guard<std::mutex> lk(m_);
    preAsked_ = false;                  // a betöltő szál is újra kérdez: más szám esetén a mostani betöltése megszakad
    if (state_.load() == State::Idle || state_.load() == State::Ended || segs_.empty()) return;
    pending_.reset();
    out_->lock();                       // a render most nem fut: a puffer vége biztonságosan visszavehető
    // Az a szakasz marad utolsónak, amelyből a kimenet éppen olvas (a már átadott minták nem vehetők vissza)
    const uint64_t readPos = base_.load() + rd_.load();
    size_t j = 0;
    while (j + 1 < segs_.size() && readPos >= segs_[j].end) ++j;
    while (segs_.size() > j + 1) segs_.pop_back();
    Segment& s = segs_.back();
    if (s.end != UINT64_MAX) {
        // a szám dekódolása véget ért: a puffer a végénél vágódik, a dekóder a fájl végén áll (a következő read 0),
        // így a lejátszó a szám végén újra a sortól kérdezi a következőt
        const uint64_t boundary = s.end - base_.load();
        if (boundary >= rd_.load() && boundary <= wr_.load()) wr_ = boundary;
        s.end = UINT64_MAX;
        eof_ = finished_ = false;
        if (draining_.load()) askAfterDrain_ = true;   // a megkezdett kiürítés végigfut, utána kérdezzük a sort
    }
    out_->unlock();
    cv_.notify_all();
}

void FilePlayer::stopLocked() {
    ++pauseWaitEpoch_;
    pausePending_.store(false, std::memory_order_release);
    if (out_) out_->clearDspPauseFade();
    armFadeLocked(FadeCmd::None);
    pending_.reset();
    dopActive_ = false;
    dopDsdRate_ = 0;
    dopFallback_.clear();
    outputReleased_ = false;
    engineInUse_.store(-1, std::memory_order_relaxed);
    precisionInUse_.store(0, std::memory_order_relaxed);
    targetRateInUse_.store(0, std::memory_order_relaxed);
    if (state_.load() == State::Idle) return;
    state_ = State::Idle;
    out_->close();
    resetFadeRtLocked();
    segs_.clear();
}

bool FilePlayer::releaseOutput() {
    std::lock_guard<std::mutex> lk(m_);
    const State s = state_.load();
    if (s == State::Idle || outputReleased_.load()) return true;
    if (s == State::Playing) return false;
    // A hallott hely a bezárás előtt (utána a kimenet fogyasztásszámlálója nullázódik)
    const Segment* a = audibleLocked();
    uint64_t rel = 0;
    bool seekable = false;
    if (a) {
        const uint64_t t = audibleFrame();
        rel = trackFrame(*a, t);
        seekable = a->total > 0;
        if (seekable) rel = std::min(rel, a->total);
    }
    // A puffer és a dekóder a hallott helyről indul újra (a kimenetnek már átadott, de el nem hangzott rész sem vész el);
    // még a nyitott kimeneten, hogy a hallott szám (nem egy korábbi szakasz) maradjon az idővonalon. Élő folyamnál
    // (internetrádió) nincs tekerés: a folytatás a puffer elejéről szól.
    if (seekable) seekLocked(rel);
    out_->close();
    outputReleased_ = true;
    return true;
}

void FilePlayer::holdOutput() {
    pauseInternal(/*fadeOut=*/false);   // a kimenet áll: nincs mit halkítani
    if (state_.load() == State::Paused && releaseOutput()) outputHeld_ = true;
}

bool FilePlayer::reopenReleasedAsPcmLocked() {
    const Segment* a = audibleLocked();
    if (!a || !a->dec || rate_ == 0) return false;
    const double pos = static_cast<double>(trackFrame(*a, audibleFrame())) / rate_;
    auto seg = std::make_unique<Segment>(std::move(segs_[audibleIndexLocked()]));
    seg->dopRaw.reset();
    seg->dopFallback = "volume";
    seg->total = seg->dec->totalFrames();
    seg->srcPos = 0;
    seg->jumps.clear();
    seg->fresh = true;
    if (!startStreamLocked(std::move(seg), nullptr, /*modeChanged=*/true)) return false;
    seekLocked(static_cast<uint64_t>(std::llround(pos * rate_)), /*settleLead=*/true);
    return !outputReleased_.load();
}

bool FilePlayer::reopenReleasedLocked() {
    outputReleased_ = outputHeld_ = false;
    std::string err;
    const bool dop = dopActive_.load();
    if (dop && !out_->dopAllowed()) return reopenReleasedAsPcmLocked();
    const bool ok = dop ? out_->openDop(rate_, [this](int32_t* d, size_t n) { renderDop(d, n); }, &err)
                        : out_->openWide(rate_, !segs_.empty() && plainWideLocked(*audibleLocked()), [this](float* s, double* x, size_t n) { return renderWide(s, x, n); }, &err);
    if (!ok) {
        if (out_->heldBack()) {          // hangerő-védelem: a hely megmarad, a következő play() újrapróbálja
            outputReleased_ = outputHeld_ = true;
            state_ = State::Paused;
            return false;
        }
        stopLocked();
        return false;
    }
    // Kattanásmentes folytatás: a DAC (kizárólagos módban) újra órajelre áll, a hangfolyam rövid csenddel kezd
    out_->lock();
    out_->clearDspPauseFade();
    resetFadeRtLocked();
    if (out_->settlesOnRateChange()) {
        const uint64_t lead = static_cast<uint64_t>(rate_) * kRateSettleMs / 1000;
        leadTotal_ = dop ? (lead & ~uint64_t(1)) : lead;
    } else {
        leadTotal_ = 0;
    }
    leadIn_ = leadTotal_.load();
    out_->unlock();
    return true;
}

void FilePlayer::stop() {
    std::lock_guard<std::mutex> lk(m_);
    stopLocked();
    loopA_ = loopB_ = -1.0;
    postPreload(false, 0, nullptr);     // a betöltő szál felszabadítja a számok memóriáját
}

void FilePlayer::armFadeLocked(FadeCmd cmd) noexcept {
    const uint32_t sr = rate_ > 0 ? rate_ : 48000u;
    fadeInLen_.store(resumeFadeInFrames(sr), std::memory_order_relaxed);
    fadeOutLen_.store(pauseFadeOutFrames(sr), std::memory_order_relaxed);
    fadeOutDone_.store(cmd != FadeCmd::FadeOut, std::memory_order_relaxed);
    fadeCmd_.store(cmd, std::memory_order_relaxed);
    fadeCmdGen_.fetch_add(1u, std::memory_order_release);
}

void FilePlayer::resetFadeRtLocked() noexcept {
    const uint32_t sr = rate_ > 0 ? rate_ : 48000u;
    fadeInLen_.store(resumeFadeInFrames(sr), std::memory_order_relaxed);
    fadeOutLen_.store(pauseFadeOutFrames(sr), std::memory_order_relaxed);
    fadeOutDone_.store(true, std::memory_order_relaxed);
    fadeCmd_.store(FadeCmd::None, std::memory_order_relaxed);
    const uint32_t g = fadeCmdGen_.fetch_add(1u, std::memory_order_release) + 1u;
    rtFadeGen_ = g;
    rtFadeMode_ = FadeCmd::None;
    rtFadeLen_ = 1u;
    rtFadeRem_ = 0u;
    rtGain_ = 1.0f;
}

void FilePlayer::play() {
    const State pre = state_.load(std::memory_order_acquire);
    if (pre == State::Idle || (pre == State::Playing && !pausePending_.load(std::memory_order_acquire))) return;
    // A m_ zár nélkül állítjuk meg a külső lejátszókat szünet / végéről újraindításkor
    if (!invokeBeforePlay().empty()) return;
    std::lock_guard<std::mutex> lk(m_);
    const State s = state_.load(std::memory_order_acquire);
    const bool interruptingPause = (s == State::Playing && pausePending_.load(std::memory_order_acquire));
    if (s == State::Idle || (s == State::Playing && !interruptingPause)) return;
    ++pauseWaitEpoch_;
    pausePending_.store(false, std::memory_order_release);
    if (out_) out_->clearDspPauseFade();
    const bool resumeFromPause = (s == State::Paused || interruptingPause);
    if (s == State::Ended) seekLocked(0);   // a vége után elölről (bitpontosan az első mintától)
    if (outputReleased_.load() && !reopenReleasedLocked()) return;   // a kimenetet közben más használta: újranyitás
    if (resumeFromPause && !dopActive_.load() && rate_ > 0) {
        armFadeLocked(FadeCmd::FadeIn);     // szünetből folytatáskor 5 ms felúsztatás
    } else {
        armFadeLocked(FadeCmd::None);
    }
    state_.store(State::Playing, std::memory_order_release);
    out_->setActive(true);
    cv_.notify_all();
}

void FilePlayer::pause() {
    pauseInternal(/*fadeOut=*/true);
}

void FilePlayer::pauseInternal(bool fadeOut) {
    std::unique_lock<std::mutex> lk(m_);
    if (state_.load(std::memory_order_acquire) != State::Playing) return;

    const bool dop = dopActive_.load();
    const uint64_t dspLat = (!dop && out_) ? out_->dspLatencyFrames() : 0;
    bool waitDspFade = false;
    bool waitRenderFade = false;

    if (fadeOut && !dop && rate_ > 0) {
        if (dspLat > 0 && out_) {
            // Késleltetett saját DSP-lánc (pl. hosszú FIR/SPM EQ vagy konvolver, akár 2 s):
            // a halkításnak a lánc végén is meg kell történnie a lekapcsolás és az ürítés előtt.
            waitDspFade = out_->startDspPauseFade(rate_);
        }
        if (leadIn_.load() == 0) {
            armFadeLocked(FadeCmd::FadeOut);
            waitRenderFade = true;
        }
    }

    if (waitDspFade || waitRenderFade) {
        const uint64_t myEpoch = ++pauseWaitEpoch_;
        pausePending_.store(true, std::memory_order_release);
        lk.unlock();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kPauseFadeTimeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            if (state_.load(std::memory_order_acquire) != State::Playing) break;
            const bool done = waitDspFade ? out_->dspPauseFadeDone()
                                          : fadeOutDone_.load(std::memory_order_acquire);
            if (done) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        lk.lock();
        pausePending_.store(false, std::memory_order_release);
        // Ha a várakozás alatt más vezérlőhívás (play / stop / open / seek) futott, nem írjuk felül az új állapotot.
        if (pauseWaitEpoch_ != myEpoch || state_.load(std::memory_order_acquire) != State::Playing) {
            cv_.notify_all();
            return;
        }
    } else {
        ++pauseWaitEpoch_;
        pausePending_.store(false, std::memory_order_release);
    }

    state_.store(State::Paused, std::memory_order_release);
    out_->setActive(false);
    if (out_) out_->clearDspPauseFade();

    // Késleltető DSP-lánc a kimeneten (a lejátszó hosszú szűrője, akár 2 s): a lánc szünetkor kiürül, hogy folytatáskor
    // ne a szünet előtt beolvasott, a láncban várakozó hang szóljon. A dekóder a hallott helyre áll vissza (a láncban
    // várakozó rész újra dekódolódik), így semmi nem vész el. Élő folyamnál (internetrádió) nincs tekerés: ott csak a
    // kimenet és a lánc ürül, a lejátszó pufferében várakozó rész folytatáskor szól.
    if (fadeOut && out_->dspLatencyFrames() > 0) {
        const Segment* a = audibleLocked();
        if (a && a->total > 0) {
            const uint64_t t = audibleFrame();
            seekLocked(std::min(trackFrame(*a, t), a->total));
        } else {
            out_->lock();
            base_ = played_.load();   // a kimenetnek átadott, el nem hangzott rész elveszett: a számláló innen indul
            out_->flush();
            out_->unlock();
        }
    }
    armFadeLocked(FadeCmd::Silence);
    cv_.notify_all();
}

void FilePlayer::toggle() {
    if (state_.load(std::memory_order_acquire) == State::Playing && !pausePending_.load(std::memory_order_acquire)) pause();
    else play();
}

void FilePlayer::seek(double seconds) {
    seekInternal(seconds, /*settleLead=*/false);
}

void FilePlayer::seekInternal(double seconds, bool settleLead) {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = audibleLocked();
    if (state_.load() == State::Idle || !a || a->total == 0 || rate_ == 0) return;
    const double s = std::clamp(seconds, 0.0, static_cast<double>(a->total) / rate_);
    seekLocked(std::min<uint64_t>(static_cast<uint64_t>(s * rate_ + 0.5), a->total), settleLead);
    if (state_.load() == State::Ended) {   // a vége után tekerve: szünet az új helyen
        state_ = State::Paused;
    }
    cv_.notify_all();
}

void FilePlayer::seekLocked(uint64_t frame, bool settleLead) {
    ++pauseWaitEpoch_;
    pausePending_.store(false, std::memory_order_release);
    settleEpoch_.fetch_add(1, std::memory_order_relaxed);   // tekerés: a puffer ürül és újratölt
    out_->lock();                       // a render most nem fut: a puffer biztonságosan üríthető
    out_->clearDspPauseFade();
    resetFadeRtLocked();
    // A hallott szám marad egyedül az idővonalon (a már előre dekódolt következő szám kiesik, a sor újra megadja)
    const size_t k = audibleIndexLocked();
    if (k > 0) segs_.erase(segs_.begin(), segs_.begin() + static_cast<std::ptrdiff_t>(k));
    while (segs_.size() > 1) segs_.pop_back();
    pending_.reset();
    Segment& s = segs_.front();
    s.jumps.clear();
    if (dopActive_.load() && s.dopRaw) {
        if (!s.dopRaw->seekByte(frame * 2ULL)) {
            s.dopRaw->seekByte(0);
            frame = 0;
        }
        s.srcPos = frame;
    } else {
        uint64_t seekFrame = frame;
        if (upsampleActive_.load() && upsampleSrcRate_.load() > 0 && rate_ > 0) {
            seekFrame = static_cast<uint64_t>(std::round(static_cast<double>(frame) * upsampleSrcRate_.load() / rate_));
        }
        if (!s.dec->seek(seekFrame)) {
            s.dec->seek(0);
            frame = seekFrame = 0;
        }
        s.srcPos = seekFrame;
        if (upsampleActive_.load()) {
            upsampler_.clear();
        }
    }
    s.start = 0;
    s.end = UINT64_MAX;
    wr_ = rd_ = 0;
    played_ = base_ = frame;
    eof_ = finished_ = draining_ = false;
    out_->flush();                      // a kimenet pufferében várakozó régi minták se szóljanak
    leadIn_ = 0;                        // tekeréskor az eleji csend elmarad (a flush a számlálót is nullázza)
    leadTotal_ = 0;
    if (settleLead && out_->settlesOnRateChange()) {
        // Rátaváltó újranyitás utáni tekerés (reopenForSettings): a DAC még az új órajelre áll, a csend újraindul.
        // DoP-nál páros keretszám, hogy a csend utáni első adatkeret jelölője a helyén maradjon (lásd startStreamLocked).
        const uint64_t lead = static_cast<uint64_t>(rate_) * kRateSettleMs / 1000;
        leadTotal_ = dopActive_.load() ? (lead & ~uint64_t(1)) : lead;
        leadIn_ = leadTotal_.load();
    }
    if (dopActive_.load()) dopPhase_ = dopRenderPhase_;
    out_->unlock();
    prefillLocked();
}

uint64_t FilePlayer::trackFrame(const Segment& s, uint64_t t) {
    uint64_t start = s.start;
    for (const Segment::Jump& j : s.jumps) {
        if (t < j.at) break;
        start = j.start;
    }
    return t > start ? t - start : 0;
}

bool FilePlayer::loopFramesLocked(const Segment& s, uint32_t rate, uint64_t& in, uint64_t& out) const {
    if (loopB_ < 0.0 || rate == 0 || !loopIsForLocked(s)) return false;
    in = static_cast<uint64_t>(std::llround(loopA_ * rate));
    out = static_cast<uint64_t>(std::llround(loopB_ * rate));
    return true;
}

bool FilePlayer::loop(double& a, double& b) const {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* s = state_.load() != State::Idle ? audibleLocked() : nullptr;
    if (!s || !loopIsForLocked(*s)) return false;
    a = loopA_;
    b = loopB_;
    return true;
}

bool FilePlayer::setLoop(double a, double b) {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* s = state_.load() != State::Idle ? audibleLocked() : nullptr;
    if (!s || s->total == 0 || rate_ == 0 || !std::isfinite(a) || !std::isfinite(b)) return false;
    const double length = static_cast<double>(s->total) / rate_;
    if (a >= 0.0 && b >= 0.0) b = std::min(b, length);
    if (a >= length || (a >= 0.0 && b >= 0.0 && b - a < kMinLoopSeconds)) return false;
    loopA_ = a < 0.0 ? -1.0 : a;
    loopB_ = a < 0.0 || b < 0.0 ? -1.0 : b;
    loopToken_ = s->token;
    loopPath_ = s->path;
    const uint64_t at = std::min(trackFrame(*s, audibleFrame()), s->total);
    const Segment& last = segs_.back();
    const bool dop = dopActive_.load() && last.dopRaw;
    uint64_t in = 0, out = 0;
    uint64_t to = at;
    bool redo = !last.jumps.empty();         // a pufferben a korábbi részlet varrata vár: a hallott helytől újra
    if (loopFramesLocked(*s, dop ? s->dopRate : s->dec->sampleRate(), in, out)) {
        if (static_cast<double>(at) / rate_ >= loopB_) {
            to = static_cast<uint64_t>(std::llround(loopA_ * rate_));   // a B-n túl: azonnal az A-ra
            redo = true;
        } else if (&last != s || pending_ || eof_.load() || draining_.load() || last.srcPos + loopFadeFrames(dop ? 0 : s->dec->sampleRate()) > out) {
            redo = true;                     // a dekóder már a B-n túl jár
        }
    }
    if (redo) {
        seekLocked(to);
        if (state_.load() == State::Ended) state_ = State::Paused;   // mint a tekerésnél
    }
    cv_.notify_all();
    return true;
}

uint64_t FilePlayer::audibleFrame() const {
    const uint64_t base = base_.load(), played = played_.load();
    const uint64_t given = played > base ? played - base : 0;
    uint64_t consumed = out_->consumedFrames();
    if (consumed != UINT64_MAX) {
        // A hangfolyam eleji csend nem része a számnak, és a kimenet DSP-lánca (a lejátszó hosszú szűrője) is késleltet:
        // a megszólalt keretek eleje a lánc üres késleltető vonalából jött
        const uint64_t skip = leadTotal_.load() + out_->dspLatencyFrames();
        consumed = consumed > skip ? consumed - skip : 0;
    }
    return base + std::min(given, consumed);
}

size_t FilePlayer::audibleIndexLocked() const {
    const uint64_t t = audibleFrame();
    for (size_t i = 0; i < segs_.size(); ++i)
        if (t < segs_[i].end) return i;
    return segs_.empty() ? 0 : segs_.size() - 1;
}

const FilePlayer::Segment* FilePlayer::audibleLocked() const {
    return segs_.empty() ? nullptr : &segs_[audibleIndexLocked()];
}

void FilePlayer::command(const std::string& action, double value) {
    if (action == "play") play();
    else if (action == "pause") pause();
    else if (action == "toggle") toggle();
    else if (action == "stop") stop();   // leállít és elengedi a kimenetet (a sor megmarad: „Folytatás a sorból”)
    else if (action == "seek") seek(value);
}

uint64_t FilePlayer::currentToken() const {
    std::lock_guard<std::mutex> lk(m_);
    if (state_.load() == State::Idle) return 0;
    const Segment* a = audibleLocked();
    return a ? a->token : 0;
}

double FilePlayer::position() const {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = audibleLocked();
    if (rate_ == 0 || !a) return 0.0;
    const uint64_t t = audibleFrame();
    const double p = static_cast<double>(trackFrame(*a, t)) / rate_;
    return a->total ? std::min(p, static_cast<double>(a->total) / rate_) : p;
}

uint32_t FilePlayer::streamRate() const {
    std::lock_guard<std::mutex> lk(m_);
    return state_.load() == State::Idle ? 0 : rate_;
}

double FilePlayer::duration() const {
    std::lock_guard<std::mutex> lk(m_);
    const Segment* a = audibleLocked();
    return rate_ && a ? static_cast<double>(a->total) / rate_ : 0.0;
}

media::Info FilePlayer::info() const {
    media::Info m;
    std::lock_guard<std::mutex> lk(m_);
    const State s = state_.load();
    const Segment* a = audibleLocked();
    if (s == State::Idle || !a || !a->dec) return m;
    const uint64_t t = audibleFrame();
    m.available = true;
    m.app = "Aqulify";
    m.title = a->title;
    m.artist = a->dec->tags().artist;
    m.album = a->dec->tags().album;
    if (a->dec->isLive()) {
        // internetrádió: a „most szól” menet közben változik (ICY / Vorbis-megjegyzés), az album az állomás neve
        std::string t, ar, al;
        a->dec->liveInfo(t, ar, al);
        if (!t.empty()) m.title = t;
        m.artist = ar;
        m.album = al.empty() ? a->title : al;
        m.live = true;
    }
    m.duration = rate_ ? static_cast<double>(a->total) / rate_ : 0.0;
    m.position = rate_ ? static_cast<double>(trackFrame(*a, t)) / rate_ : 0.0;
    if (m.duration > 0.0) m.position = std::min(m.position, m.duration);
    m.positionAt = std::chrono::steady_clock::now();
    m.playing = s == State::Playing;
    m.canPlay = !m.playing;
    m.canPause = m.playing;
    m.canSeek = a->total > 0;
    m.artId = a->artId;
    m.path = a->path;
    const uint32_t dsd = a->dsdRate > 0 ? a->dsdRate : a->dec->dsdSampleRate();
    if (dsd > 0) {
        m.fmtDsd = dsd;
        m.fmtRate = dsd;
    } else {
        m.fmtBits = a->dec->bitsPerSample();
        m.fmtRate = a->dec->sampleRate();   // a fájl saját mintavétele (nem a felmintavételezett kimeneté)
    }
    return m;
}

bool FilePlayer::art(const std::string& id, std::string& mime, std::string& bytes) const {
    std::lock_guard<std::mutex> lk(m_);
    if (id.empty()) return false;
    for (const Segment& s : segs_) {
        if (s.dec && id == s.artId) {
            const bool embedded = !s.dec->tags().art.empty();
            mime = embedded ? s.dec->tags().artMime : s.coverMime;
            bytes = embedded ? s.dec->tags().art : s.cover;
            return true;
        }
    }
    return false;
}

bool FilePlayer::appendNextLocked() {
    if (!next_ || segs_.empty()) return false;
    uint64_t after = segs_.back().token;
    const bool curDop = dopActive_.load();
    for (int i = 0; i < kMaxSkip; ++i) {
        std::string path;
        uint64_t token = 0;
        if (!next_(after, path, token)) return false;
        auto seg = makeSegment(path, nullptr, token, /*bypassUpsample=*/false, memoryInUseLocked(path),
                               segs_.back().dec.get());
        if (!seg) { after = token; continue; }
        const bool nextDop = seg->dopRaw != nullptr;
        const uint32_t nextSrcRate = nextDop ? seg->dopRate : seg->dec->sampleRate();
        bool nextFilterOnly = false;
        const uint32_t nextTargetRate = decideTargetRate(nextSrcRate, seg->bypassUpsample, nextDop || (seg->dsdRate > 0), &nextFilterOnly);
        if (nextDop != curDop || nextTargetRate != rate_ || (upsampleActive_.load() && nextSrcRate != upsampleSrcRate_.load()) ||
            nextFilterOnly != isUpsampleFilterOnly()) {
            pending_ = std::move(seg);           // eltérő mód vagy mintavétel: új hangfolyamon
            return false;
        }
        if (nextDop) seg->total = seg->dopTotal;
        else if (upsampleActive_.load() && seg->total > 0 && upsampleSrcRate_.load() > 0) {
            seg->total = static_cast<uint64_t>(std::round(static_cast<double>(seg->dec->totalFrames()) * rate_ / upsampleSrcRate_.load()));
        }
        seg->start = segs_.back().end;
        seg->end = UINT64_MAX;
        segs_.push_back(std::move(*seg));
        preAsked_ = false;
        return true;
    }
    return false;
}

void FilePlayer::markTrackStartsLocked(uint64_t w, size_t written) {
    // Felmintavételezéskor egy szám a szűrő késleltetésével odébb kezdődik, és egy nagyon rövid szám mintái már a következő
    // szám olvasása közben jönnek ki: ezért minden, még nem jelzett számot megnézünk (legfeljebb néhány van)
    const uint64_t at = base_.load() + w;
    for (Segment& s : segs_) {
        const uint64_t off = s.start > at ? s.start - at : 0;
        if (!s.fresh || off >= written) continue;
        modRing_[static_cast<size_t>((w + off) % ringFrames_)] |= kFrameTrackStart;
        s.fresh = false;
    }
}

void FilePlayer::prefillLocked() {
    // Időkorlát (kPrefillMaxMs): ha a dekódolás lassabb a valós időnél, és a kimenet közben már fogyaszt (tekerés,
    // számváltás meglévő hangfolyamon), a puffer soha nem telne meg, és a hívó (a vezérlő szál) a zárral együtt
    // örökre itt maradna. A korlát után a dekódoló szál tölt tovább, a szokásos időszeletekben.
    bool more = false;
    fillLocked(std::chrono::steady_clock::now() + std::chrono::milliseconds(kPrefillMaxMs), &more);
}

void FilePlayer::dropWideRingLocked() {
    std::vector<double>().swap(wideRing_);
}

bool FilePlayer::plainWideLocked(const Segment& s) const {
    return s.channels <= 2 && s.gain == 1.0f && !upsampleActive_.load() && s.dec && s.dec->wide() && !s.dec->isLive();
}

void FilePlayer::writeWideLocked(uint64_t w, size_t frames, uint32_t channels) {
    if (wideRing_.empty()) {
        wideRing_.assign(ringFrames_ * 2, 0.0);
        lockRingLocked();
    }
    const double* x = decodeWide_.data();
    for (size_t i = 0; i < frames; ++i, x += channels) {
        const size_t idx = static_cast<size_t>((w + i) % ringFrames_) * 2;
        wideRing_[idx] = x[0];
        wideRing_[idx + 1] = x[channels - 1];   // monónál ugyanaz mindkét oldalon
    }
}

size_t FilePlayer::readPcmLocked(Segment& s, bool* jumped, uint64_t* in, bool* exact) {
    uint64_t out = 0;
    const uint32_t rate = s.dec->sampleRate(), ch = s.channels;
    size_t want = kChunkFrames;
    const bool wide = plainWideLocked(s) && out_->takesExact();
    const auto readPart = [&](size_t n) {
        if (!wide) return s.dec->read(decodeBuf_.data(), n);
        if (decodeWide_.size() < kChunkFrames * ch) decodeWide_.resize(kChunkFrames * ch);
        const size_t got = s.dec->readWide(decodeWide_.data(), n);
        for (size_t i = 0; i < got * ch; ++i) decodeBuf_[i] = static_cast<float>(decodeWide_[i]);
        *exact = got > 0;
        return got;
    };
    const uint64_t fade = loopFadeFrames(rate);
    const bool looping = loopFramesLocked(s, rate, *in, out) && s.srcPos < out;
    if (looping) {
        if (s.srcPos + fade >= out) {
            const auto readAll = [&](float* buf, size_t n) {
                size_t have = 0;
                while (have < n) {
                    const size_t g = s.dec->read(buf + have * ch, n - have);
                    if (g == 0) break;
                    have += g;
                }
                return have;
            };
            // A B előtti utolsó 5 ms elhalkul, és közben megszólal, ami az A előtt van: így a folytatás pontosan az A mintája
            const size_t n = readAll(decodeBuf_.data(), static_cast<size_t>(out - s.srcPos));
            s.srcPos += n;
            if (n > 0) {
                const size_t lead = static_cast<size_t>(std::min<uint64_t>(n, *in));
                loopBuf_.assign(n * ch, 0.0f);   // a szám elején, az A előtt csend van
                if (!s.dec->seek(*in - lead) || readAll(loopBuf_.data() + (n - lead) * ch, lead) != lead) {
                    loopA_ = loopB_ = -1.0;      // nem tekerhető: az ismétlés véget ér, a szám a mostani helytől megy tovább
                    s.dec->seek(s.srcPos);
                    return n;
                }
                for (size_t i = 0; i < n; ++i) {
                    const float g = static_cast<float>(i + 1) / static_cast<float>(n + 1);
                    for (uint32_t c = 0; c < ch; ++c) {
                        float& x = decodeBuf_[i * ch + c];
                        x = x * (1.0f - g) + loopBuf_[i * ch + c] * g;
                    }
                }
                s.srcPos = *in;
                *jumped = true;
                return n;
            }
            // Korai fájlvég pontosan az átvezetés kezdetén: az alábbi visszaugrás kezeli
        } else {
            want = static_cast<size_t>(std::min<uint64_t>(want, out - fade - s.srcPos));
        }
    }
    const size_t got = (looping && s.srcPos + fade >= out) ? 0 : readPart(want);
    if (got > 0) {
        s.srcPos += got;
        return got;
    }
    // Pontatlan hosszúságú fájl (pl. VBR MP3): a dekóder a B pont előtt elfogyott; visszaugrás az A pontra.
    // Végtelen ciklus nem lehet: ha innen sem jön minta, a szám véget ér.
    if (looping) {
        // a valódi vég innentől a B: a következő körökben már van átvezetés
        if (s.srcPos > *in + 2 * fade) {
            loopB_ = static_cast<double>(s.srcPos) / rate;
            out = s.srcPos;      // a most következő adag se fusson túl rajta: rövid részletnél az ismétlés véget érne
        }
        if (!s.dec->seek(*in)) {
            loopA_ = loopB_ = -1.0;
            return 0;
        }
        s.srcPos = *in;
        const size_t retryWant = (s.srcPos + fade < out)
            ? static_cast<size_t>(std::min<uint64_t>(kChunkFrames, out - fade - s.srcPos))
            : static_cast<size_t>(std::min<uint64_t>(kChunkFrames, out - s.srcPos));
        const size_t again = readPart(retryWant);
        if (again == 0) {
            loopA_ = loopB_ = -1.0;
            return 0;
        }
        s.srcPos += again;
        // A varrat az új adag elején van (wr_ növelése előtt), ezért itt rögzítjük
        const bool up = upsampleActive_.load();
        const uint64_t at = base_.load() + wr_.load() +
                            (up ? static_cast<uint64_t>(std::llround(std::max(0.0, upsampler_.delayFrames()))) : 0);
        const uint64_t inOut = up && rate > 0 ? static_cast<uint64_t>(std::llround(static_cast<double>(*in) * rate_ / rate)) : *in;
        s.jumps.push_back({ at, at > inOut ? at - inOut : 0 });
        return again;
    }
    return 0;
}

bool FilePlayer::fillLocked(std::chrono::steady_clock::time_point sliceEnd, bool* sliceExpired) {
    // Időszelet / időkorlát: a megtelt puffer ellenőrzése UTÁN, a következő adag ELŐTT nézzük, így egy megkezdett
    // adag mindig befejeződik, és a megtelt puffer soha nem számít lejárt szeletnek.
    const auto sliceOver = [&]() {
        if (!sliceExpired || std::chrono::steady_clock::now() < sliceEnd) return false;
        *sliceExpired = true;
        return true;
    };
    if (dopActive_.load()) {
        while (!eof_.load() && !segs_.empty()) {
            Segment& s = segs_.back();
            const uint64_t w = wr_.load(), r = rd_.load(std::memory_order_acquire);
            const size_t free = ringFrames_ - static_cast<size_t>(w - r);
            if (free < kChunkFrames) return true;
            if (sliceOver()) return true;
            const uint32_t srcCh = s.dopRaw ? s.dopRaw->info().channels : 0;
            if (!s.dopRaw || srcCh == 0 || srcCh > 2) {
                s.end = base_.load() + w;
                if (!appendNextLocked()) { eof_ = true; break; }
                continue;
            }
            const uint64_t cpuStart = decoderCpuMeter_.beginSpan();
            // 1 DoP keret = 2 DSD bájt csatornánként (MSB-first); ReplayGain és mintamódosítás nélkül
            if (dopRawBuf_.size() < kChunkFrames * 2 * srcCh)
                dopRawBuf_.assign(kChunkFrames * 2 * srcCh, dsd::kDsdSilenceByte);
            uint64_t in = 0, out = 0;
            size_t want = kChunkFrames;
            if (loopFramesLocked(s, rate_, in, out) && s.srcPos <= out) {
                if (s.srcPos == out) {       // részlet ismétlése: DSD-n nem lehet átvezetni, az ugrás a két bitfolyam közt van
                    if (s.dopRaw->seekByte(in * 2ULL)) {
                        s.srcPos = in;
                        s.jumps.push_back({ base_.load() + w, base_.load() + w - in });
                    } else {
                        loopA_ = loopB_ = -1.0;
                        s.dopRaw->seekByte(out * 2ULL);
                    }
                    continue;
                }
                want = static_cast<size_t>(std::min<uint64_t>(want, out - s.srcPos));
            }
            const size_t gotBytes = s.dopRaw->read(dopRawBuf_.data(), want * 2);
            if (gotBytes == 0) {
                s.end = base_.load() + w;
                if (!appendNextLocked()) { eof_ = true; break; }
                continue;
            }
            if (gotBytes & 1u) {
                for (uint32_t c = 0; c < srcCh; ++c)
                    dopRawBuf_[gotBytes * srcCh + c] = dsd::kDsdSilenceByte;
            }
            const size_t gotFrames = (gotBytes + 1) / 2;
            s.srcPos += gotFrames;
            // A DsdRawSource bájtonként váltogatja a csatornákat ([L0, R0, L1, R1]); a packDopFrames
            // csatornánként 2 egymást követő DSD bájtot vár ([L0, L1, R0, R1]).
            if (dopPackBuf_.size() < gotFrames * 4) dopPackBuf_.resize(gotFrames * 4);
            for (size_t f = 0; f < gotFrames; ++f) {
                if (srcCh == 1) {
                    const uint8_t b0 = dopRawBuf_[2 * f];
                    const uint8_t b1 = dopRawBuf_[2 * f + 1];
                    dopPackBuf_[4 * f + 0] = b0;
                    dopPackBuf_[4 * f + 1] = b1;
                    dopPackBuf_[4 * f + 2] = b0;
                    dopPackBuf_[4 * f + 3] = b1;
                } else {
                    dopPackBuf_[4 * f + 0] = dopRawBuf_[(2 * f) * 2 + 0];
                    dopPackBuf_[4 * f + 1] = dopRawBuf_[(2 * f + 1) * 2 + 0];
                    dopPackBuf_[4 * f + 2] = dopRawBuf_[(2 * f) * 2 + 1];
                    dopPackBuf_[4 * f + 3] = dopRawBuf_[(2 * f + 1) * 2 + 1];
                }
            }
            if (dopFrameBuf_.size() < gotFrames * 2) dopFrameBuf_.resize(gotFrames * 2);
            dopPhase_ = dsd::packDopFrames(dopPackBuf_.data(), gotFrames, 2, dopPhase_, dopFrameBuf_.data());
            for (size_t i = 0; i < gotFrames; ++i) {
                const size_t idx = static_cast<size_t>((w + i) % ringFrames_) * 2;
                dopRing_[idx] = dopFrameBuf_[2 * i];
                dopRing_[idx + 1] = dopFrameBuf_[2 * i + 1];
            }
            wr_.store(w + gotFrames, std::memory_order_release);
            decoderCpuMeter_.endSpanFrames(cpuStart, gotFrames, rate_);
        }
        return false;
    }
    while (!eof_.load() && !segs_.empty()) {
        Segment& s = segs_.back();
        const uint64_t w = wr_.load(), r = rd_.load(std::memory_order_acquire);
        const size_t free = ringFrames_ - static_cast<size_t>(w - r);
        const size_t ratioCeil = upsampleActive_.load()
            ? static_cast<size_t>(std::ceil(static_cast<double>(rate_) / std::max<uint32_t>(1u, upsampleSrcRate_.load())))
            : 1u;
        const size_t minFree = std::max<size_t>(kChunkFrames * ratioCeil + 1024, upsampleActive_.load() ? 16384u : kChunkFrames);
        if (free < minFree) return true;
        if (sliceOver()) return true;
        if (draining_.load()) {
            const uint64_t cpuStart = decoderCpuMeter_.beginSpan();
            // A szám vége felmintavételezéskor: a szűrő kiürítése lépésenként, legfeljebb annyi, amennyi elfér; amíg a
            // libsoxr ad mintát, a szám nem ért véget (hosszú szűrőnél egyetlen hívás nem üríti ki, a vége elveszne)
            if (upsampleOutBuf_.size() < kFlushChunkFrames * 2) upsampleOutBuf_.resize(kFlushChunkFrames * 2);
            const size_t cap = std::min(free, upsampleOutBuf_.size() / 2);
            size_t flFrames = 0;
            upsampler_.flush(upsampleOutBuf_.data(), cap, flFrames);
            for (size_t i = 0; i < flFrames; ++i) {
                const size_t pos = static_cast<size_t>((w + i) % ringFrames_);
                const size_t idx = pos * 2;
                ring_[idx] = upsampleOutBuf_[2 * i];
                ring_[idx + 1] = upsampleOutBuf_[2 * i + 1];
                modRing_[pos] = kFrameModified;   // felmintavételező szűrő kiürítése: a jel már módosult
            }
            markTrackStartsLocked(w, flFrames);
            wr_.store(w + flFrames, std::memory_order_release);
            // A1: a szűrő kiürítésekor (drain) a bemeneti keretek hangideje már el lett könyvelve,
            // ezért itt csak a szál CPU-idejét adjuk hozzá (nincs dupla hangidő).
            decoderCpuMeter_.endSpanCpuOnly(cpuStart);
            if (flFrames == 0) {
                s.end = base_.load() + wr_.load();
                draining_ = false;
                if (askAfterDrain_) { askAfterDrain_ = false; if (appendNextLocked()) continue; }
                eof_ = true;
                break;
            }
            continue;
        }
        const uint64_t cpuStart = decoderCpuMeter_.beginSpan();
        if (decodeBuf_.size() < kChunkFrames * s.channels) decodeBuf_.assign(kChunkFrames * s.channels, 0.0f);
        bool jumped = false, exact = false;
        uint64_t loopIn = 0;
        const size_t got = readPcmLocked(s, &jumped, &loopIn, &exact);
        if (got == 0) {
            // A szám vége az idővonalon: felmintavételezéskor a libsoxr szűrő késleltetése (soxr_delay)
            // még az előző szám mintáit tartja vissza, így a számhatár ennyivel később lép ki a kimeneten (K6)
            const uint64_t delayOut = upsampleActive_.load()
                ? static_cast<uint64_t>(std::llround(std::max(0.0, upsampler_.delayFrames())))
                : 0;
            s.end = base_.load() + w + delayOut;
            if (appendNextLocked()) {
                continue; // szünetmentes átmenet azonos forrással, a szűrő folytonos marad (K7)
            }
            if (upsampleActive_.load()) {
                askAfterDrain_ = false;
                draining_ = true;   // a következő körökben a szűrő kiürítése (lásd fent)
                continue;
            }
            eof_ = true;
            break;
        }
        const uint32_t srcCh = s.channels;
        const float gain = s.gain;
        if (gain != 1.0f) for (size_t i = 0; i < got * srcCh; ++i) decodeBuf_[i] *= gain;

        if (stereoMixBuf_.size() < got * 2) stereoMixBuf_.resize(got * 2);
        const float* in = decodeBuf_.data();
        const float dmGain = s.dec->downmixGain();
        const bool ch4LrcCs = (srcCh == 4) && s.dec->fourChannelIsLrcCs();
        for (size_t i = 0; i < got; ++i, in += srcCh) {
            float l, rr;
            if (srcCh == 1) l = rr = in[0];
            else if (srcCh == 2) { l = in[0]; rr = in[1]; }
            else if (srcCh == 4 && ch4LrcCs) {
                // 4.0 MPEG/ALAC/AAC (L, R, C, Cs): a középső és a hátsó középső mindkét oldalra kerül, túlvezérlés nélkül
                constexpr float k = 0.70710678f;
                constexpr float kCs = 0.5f;
                constexpr float norm = 1.0f / (1.0f + k + kCs);
                l = norm * (in[0] + k * in[2] + kCs * in[3]);
                rr = norm * (in[1] + k * in[2] + kCs * in[3]);
            } else if (srcCh == 4) {
                // 4.0 Quad (FL, FR, RL, RR: FLAC, WAV, Vorbis, Opus): túlvezérlés nélkül
                constexpr float k = 0.70710678f;
                constexpr float norm = 1.0f / (1.0f + k);
                l = norm * (in[0] + k * in[2]);
                rr = norm * (in[1] + k * in[3]);
            } else if (srcCh == 7) {
                // 6.1 (L, R, C, LFE, BC, SL, SR): BC mindkét oldalra halkabban, SL balra, SR jobbra
                constexpr float k = 0.70710678f;
                constexpr float kBc = 0.5f;
                l = (in[0] + k * in[2] + kBc * in[4] + k * in[5]) * dmGain;
                rr = (in[1] + k * in[2] + kBc * in[4] + k * in[6]) * dmGain;
            } else {
                // 3, 5, 6 (5.1), 8 (7.1): nem-AAC formátumokon dmGain == 1.0 (bitre azonos a korábbival),
                // 5+ csatornás AAC-nél dmGain == 0.32037724 (a korábbi FAAD2 DM_MUL hangerővel azonos)
                constexpr float k = 0.70710678f;
                l = in[0]; rr = in[1];
                if (srcCh >= 3) { l += k * in[2]; rr += k * in[2]; }
                if (srcCh >= 6) { l += k * in[4]; rr += k * in[5]; }
                else if (srcCh == 5) { l += k * in[3]; rr += k * in[4]; }
                if (dmGain != 1.0f) { l *= dmGain; rr *= dmGain; }
            }
            stereoMixBuf_[2 * i] = l;
            stereoMixBuf_[2 * i + 1] = rr;
        }

        const uint32_t decRate = s.dec->sampleRate();
        if (upsampleActive_.load()) {
            size_t neededOut = std::max<size_t>(
                static_cast<size_t>(std::ceil(got * (static_cast<double>(rate_) / decRate))) + 256,
                16384u);
            if (upsampleOutBuf_.size() < neededOut * 2) upsampleOutBuf_.resize(neededOut * 2);
            const size_t cap = std::min(free, upsampleOutBuf_.size() / 2);
            size_t outFrames = 0;
            upsampler_.process(stereoMixBuf_.data(), got, upsampleOutBuf_.data(), cap, outFrames);
            for (size_t i = 0; i < outFrames; ++i) {
                const size_t pos = static_cast<size_t>((w + i) % ringFrames_);
                const size_t idx = pos * 2;
                ring_[idx] = upsampleOutBuf_[2 * i];
                ring_[idx + 1] = upsampleOutBuf_[2 * i + 1];
                modRing_[pos] = kFrameModified;   // fel-/le-mintavételezés vagy szűrő a DAC rátáján
            }
            markTrackStartsLocked(w, outFrames);
            wr_.store(w + outFrames, std::memory_order_release);
        } else {
            uint8_t segMod = (gain != 1.0f || srcCh != 2 || s.dsdRate > 0 || jumped) ? kFrameModified : uint8_t{0};
            if (exact) {
                writeWideLocked(w, got, srcCh);
                segMod |= kFrameExact;
            }
            for (size_t i = 0; i < got; ++i) {
                const size_t pos = static_cast<size_t>((w + i) % ringFrames_);
                const size_t idx = pos * 2;
                ring_[idx] = stereoMixBuf_[2 * i];
                ring_[idx + 1] = stereoMixBuf_[2 * i + 1];
                modRing_[pos] = segMod;
            }
            markTrackStartsLocked(w, got);
            wr_.store(w + got, std::memory_order_release);
        }
        if (jumped) {
            // A varrat az idővonalon: felmintavételezéskor a szűrő késleltetésével később (mint a szám vége)
            const bool up = upsampleActive_.load();
            const uint64_t at = base_.load() + wr_.load() +
                                (up ? static_cast<uint64_t>(std::llround(std::max(0.0, upsampler_.delayFrames()))) : 0);
            const uint64_t inOut = up && decRate > 0 ? static_cast<uint64_t>(std::llround(static_cast<double>(loopIn) * rate_ / decRate)) : loopIn;
            s.jumps.push_back({ at, at > inOut ? at - inOut : 0 });
        }
        decoderCpuMeter_.endSpanFrames(cpuStart, got, decRate > 0 ? decRate : rate_);
    }
    return false;
}

bool FilePlayer::renderWide(float* stereo, double* exact, size_t frames) {
    if (state_.load(std::memory_order_acquire) != State::Playing) {
        std::memset(stereo, 0, frames * 2 * sizeof(float));
        reportInputModified(false);
        return false;
    }
    if (schedAsk_.load(std::memory_order_relaxed)) readSchedRT();
    const uint32_t gen = fadeCmdGen_.load(std::memory_order_acquire);
    if (gen != rtFadeGen_) {
        rtFadeGen_ = gen;
        const FadeCmd cmd = fadeCmd_.load(std::memory_order_relaxed);
        if (cmd == FadeCmd::None) {
            rtFadeMode_ = FadeCmd::None;
            rtFadeLen_ = 1u;
            rtFadeRem_ = 0u;
            rtGain_ = 1.0f;
        } else if (cmd == FadeCmd::Silence) {
            rtFadeMode_ = FadeCmd::Silence;
            rtFadeLen_ = 1u;
            rtFadeRem_ = 0u;
            rtGain_ = 0.0f;
        } else if (cmd == FadeCmd::FadeIn) {
            const uint32_t len = std::max<uint32_t>(1u, fadeInLen_.load(std::memory_order_relaxed));
            const float startGain = (rtFadeMode_ == FadeCmd::FadeOut) ? rtGain_ : 0.0f;
            rtGain_ = startGain;
            rtFadeLen_ = len;
            rtFadeRem_ = static_cast<uint32_t>(
                std::clamp((1.0f - startGain) * static_cast<float>(len) + 0.5f, 0.0f, static_cast<float>(len)));
            if (rtFadeRem_ == 0u) {
                rtGain_ = 1.0f;
                rtFadeMode_ = FadeCmd::None;
            } else {
                rtFadeMode_ = FadeCmd::FadeIn;
            }
        } else if (cmd == FadeCmd::FadeOut) {
            const uint32_t len = std::max<uint32_t>(1u, fadeOutLen_.load(std::memory_order_relaxed));
            const float startGain = (leadIn_.load(std::memory_order_relaxed) > 0 || rtFadeMode_ == FadeCmd::Silence)
                                        ? 0.0f
                                        : ((rtFadeMode_ == FadeCmd::None) ? 1.0f : rtGain_);
            rtGain_ = startGain;
            rtFadeLen_ = len;
            rtFadeRem_ = static_cast<uint32_t>(
                std::clamp(startGain * static_cast<float>(len) + 0.5f, 0.0f, static_cast<float>(len)));
            rtFadeMode_ = FadeCmd::FadeOut;
            if (rtFadeRem_ == 0u) {
                rtGain_ = 0.0f;
                fadeOutDone_.store(true, std::memory_order_release);
            }
        }
    }
    if (rtFadeMode_ == FadeCmd::Silence || (rtFadeMode_ == FadeCmd::FadeOut && rtFadeRem_ == 0u)) {
        std::memset(stereo, 0, frames * 2 * sizeof(float));
        if (rtFadeMode_ == FadeCmd::FadeOut) fadeOutDone_.store(true, std::memory_order_release);
        reportInputModified(false);
        return false;
    }
    // A hangfolyam eleji csend (kattanásmentes váltás): a DAC ez alatt áll az új órajelre; a pozíciót nem lépteti
    size_t silent = 0;
    if (const uint64_t lead = leadIn_.load()) {
        const size_t z = static_cast<size_t>(std::min<uint64_t>(frames, lead));
        std::memset(stereo, 0, z * 2 * sizeof(float));
        leadIn_.store(lead - z);
        if (z == frames) {
            reportInputModified(false);
            return false;
        }
        stereo += 2 * z;
        frames -= z;
        silent = z;
    }
    const uint64_t r = rd_.load(), w = wr_.load(std::memory_order_acquire);
    const size_t avail = static_cast<size_t>(w - r);
    const size_t wantFrames = (rtFadeMode_ == FadeCmd::FadeOut)
                                  ? std::min<size_t>(frames, static_cast<size_t>(rtFadeRem_))
                                  : frames;
    const size_t n = std::min<size_t>(wantFrames, avail);
    uint8_t blkMod = 0u;
    const bool plain = rtFadeMode_ == FadeCmd::None;
    if (plain) {
        // Normál lejátszás: szorzás nélküli, bitpontos másolás
        for (size_t i = 0; i < n; ++i) {
            const size_t pos = static_cast<size_t>((r + i) % ringFrames_);
            const size_t idx = pos * 2;
            stereo[2 * i] = ring_[idx];
            stereo[2 * i + 1] = ring_[idx + 1];
            blkMod |= modRing_[pos];
        }
    } else if (rtFadeMode_ == FadeCmd::FadeIn) {
        const float inv = 1.0f / static_cast<float>(rtFadeLen_);
        for (size_t i = 0; i < n; ++i) {
            const size_t pos = static_cast<size_t>((r + i) % ringFrames_);
            const size_t idx = pos * 2;
            stereo[2 * i] = ring_[idx];
            stereo[2 * i + 1] = ring_[idx + 1];
            blkMod |= modRing_[pos];
            if (rtFadeMode_ == FadeCmd::FadeIn) {
                --rtFadeRem_;
                if (rtFadeRem_ == 0u) {
                    rtGain_ = 1.0f;
                    rtFadeMode_ = FadeCmd::None;
                } else {
                    rtGain_ = 1.0f - static_cast<float>(rtFadeRem_) * inv;
                    stereo[2 * i] *= rtGain_;
                    stereo[2 * i + 1] *= rtGain_;
                    blkMod |= kFrameModified;
                }
            }
        }
    } else { // FadeCmd::FadeOut
        const float inv = 1.0f / static_cast<float>(rtFadeLen_);
        for (size_t i = 0; i < n; ++i) {
            --rtFadeRem_;
            rtGain_ = static_cast<float>(rtFadeRem_) * inv;
            const size_t pos = static_cast<size_t>((r + i) % ringFrames_);
            const size_t idx = pos * 2;
            stereo[2 * i] = ring_[idx] * rtGain_;
            stereo[2 * i + 1] = ring_[idx + 1] * rtGain_;
            blkMod |= modRing_[pos] | kFrameModified;
        }
        if (n < wantFrames) {
            rtFadeRem_ = 0u;
            rtGain_ = 0.0f;
        }
        if (rtFadeRem_ == 0u) {
            fadeOutDone_.store(true, std::memory_order_release);
        }
    }
    if (n < frames) std::memset(stereo + 2 * n, 0, (frames - n) * 2 * sizeof(float));
    // A pontos minták kimásolása a rd_ léptetése előtt (utána az író felülírhatja a helyüket); nem széles forrásnál ennyi az egész
    const bool wide = exact && plain && (blkMod & kFrameExact) != 0u;
    if (wide) {
        constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
        std::fill(exact, exact + 2 * silent, kNone);
        double* x = exact + 2 * silent;
        for (size_t i = 0; i < n; ++i, x += 2) {
            const size_t pos = static_cast<size_t>((r + i) % ringFrames_);
            const bool have = (modRing_[pos] & kFrameExact) != 0u;
            x[0] = have ? wideRing_[pos * 2] : kNone;
            x[1] = have ? wideRing_[pos * 2 + 1] : kNone;
        }
        std::fill(x, x + 2 * (frames - n), kNone);
    }
    if (blkMod & kFrameTrackStart)
        if (const TrackStartFn fn = trackStartFn_.load(std::memory_order_acquire)) fn(trackStartCtx_.load(std::memory_order_relaxed));
    reportInputModified((blkMod & kFrameModified) != 0u);
    rd_.store(r + n, std::memory_order_release);
    played_.fetch_add(n);
    if (n < wantFrames && eof_.load()) {
        finished_ = true;
        cv_.notify_all();
    } else if (!eof_.load() && (w - r - n) < ringFrames_ / 2) {
        if (n < wantFrames) underruns_.fetch_add(1, std::memory_order_relaxed);   // hangkimaradás (a terhelés-tanácsadónak)
        cv_.notify_all();   // a puffer félig kiürült: a dekódoló szál ne a következő 20 ms-os ébredésre várjon
    }
    return wide;
}

void FilePlayer::renderDop(int32_t* stereoDop24, size_t frames) {
    if (state_.load() != State::Playing) {
        dopRenderPhase_ = fillDopSilenceFrames(stereoDop24, frames, dopRenderPhase_);
        return;
    }
    if (schedAsk_.load(std::memory_order_relaxed)) readSchedRT();
    // A hangfolyam eleji DoP-csend (kattanásmentes váltás): kDsdSilenceByte (0xAA) DoP-ba csomagolva, soha nem 0!
    if (const uint64_t lead = leadIn_.load()) {
        const size_t z = static_cast<size_t>(std::min<uint64_t>(frames, lead));
        dopRenderPhase_ = fillDopSilenceFrames(stereoDop24, z, dopRenderPhase_);
        leadIn_.store(lead - z);
        if (z == frames) return;
        stereoDop24 += 2 * z;
        frames -= z;
    }
    const uint64_t r = rd_.load(), w = wr_.load(std::memory_order_acquire);
    const size_t n = std::min<size_t>(frames, static_cast<size_t>(w - r));
    // A jelölőt (0x05 / 0xFA) itt, a kimenet saját fázisszámlálója szerint írjuk a szavakba: így a váltakozás akkor sem
    // törik meg, ha előtte páratlan számú csendkeret ment ki (pl. alulcsordulás), és a DAC nem esik ki a DoP-módból
    for (size_t i = 0; i < n; ++i) {
        const size_t idx = static_cast<size_t>((r + i) % ringFrames_) * 2;
        const uint32_t marker = ((dopRenderPhase_ + i) & 1u) ? 0xFAu : 0x05u;
        stereoDop24[2 * i] = static_cast<int32_t>((static_cast<uint32_t>(dopRing_[idx]) & 0xFFFFu) | (marker << 16));
        stereoDop24[2 * i + 1] = static_cast<int32_t>((static_cast<uint32_t>(dopRing_[idx + 1]) & 0xFFFFu) | (marker << 16));
    }
    dopRenderPhase_ = static_cast<uint8_t>((dopRenderPhase_ + n) & 1u);
    if (n < frames) {
        dopRenderPhase_ = fillDopSilenceFrames(stereoDop24 + 2 * n, frames - n, dopRenderPhase_);
    }
    rd_.store(r + n, std::memory_order_release);
    played_.fetch_add(n);
    if (n < frames && eof_.load()) {
        finished_ = true;
        cv_.notify_all();
    } else if (!eof_.load() && (w - r - n) < ringFrames_ / 2) {
        cv_.notify_all();
    }
}

void FilePlayer::decodeLoop() {
    aq::wd::Heartbeat hb("player-decoder");   // őrszem: a dekóder / sor szála (legalább 20 ms-onként jelez)
    std::unique_lock<std::mutex> lk(m_);
    bool more = false;   // az előző kör időszelete lejárt, mielőtt a puffer megtelt volna: van még tölteni való
    while (!quit_) {
        if (more) {
            // Időszeletelt töltés (kFillSliceMs): a zár rövid időre szabad, hogy a vezérlés (szünet, tekerés,
            // beállításváltás) és az állapotlekérdezés hozzáférjen. Szándékosan nem a cv_-n várunk: a render a félig
            // üres puffernél minden körben ébreszt, így a zár csak egy pillanatra lenne szabad, és a várakozó szál
            // lemaradhatna róla.
            lk.unlock();
            if (fillYieldSpin_.load(std::memory_order_relaxed)) {
                const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kFillYieldMs);
                do std::this_thread::yield(); while (std::chrono::steady_clock::now() < until);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(kFillYieldMs));
            }
            lk.lock();
            more = false;
        } else {
            cv_.wait_for(lk, std::chrono::milliseconds(20));
        }
        if (quit_) break;
        hb.beat("player: loop");
        // Dedikált mag (Linux / Windows): a beállítás változása a következő körben érvényes
        if (const int want = coreWanted_.load(); want != coreApplied_.load()) {
            if (load::pinCurrentThread(want)) coreApplied_ = (want >= 0 ? load::currentThreadAffinitySingle() : -1);
            else coreApplied_ = -1, coreWanted_ = -1;
        }
        if (segs_.empty()) {
            updatePreloadLocked();
            continue;
        }
        // a már elhangzott számok kiesnek (a hallott és a később következők maradnak)
        while (segs_.size() > 1 && audibleFrame() >= segs_.front().end) segs_.pop_front();
        // a már elhangzott varratok is: a szám eleje az utolsóhoz igazodik
        for (Segment& s = segs_.front(); !s.jumps.empty() && audibleFrame() >= s.jumps.front().at; s.jumps.pop_front())
            s.start = s.jumps.front().start;
        if (finished_.load() && state_.load() == State::Playing && !pausePending_.load(std::memory_order_relaxed)) {
            // a szám vége: megvárjuk, amíg a kimenet pufferéből az utolsó minta is elszól (különben a vége, pl.
            // WASAPI-nál kb. 100 ms, levágódna); utána a kimenet leáll, a pozíció a végén marad
            if (audibleFrame() < played_.load()) continue;
            if (pending_) {
                // a sor következő száma más mintavétellel / móddal: új hangfolyam (ha nem nyitható, a lejátszás leáll)
                std::unique_ptr<Segment> next = std::move(pending_);
                const bool modeChanged = (dopActive_.load() != (next->dopRaw != nullptr));
                hb.beat("player: next track (output reopen)");
                out_->close();
                dopActive_ = false;
                if (!startStreamLocked(std::move(next), nullptr, modeChanged)) out_->close();
                continue;
            }
            state_ = State::Ended;
            out_->setActive(false);
            continue;
        }
        if (!pausePending_.load(std::memory_order_relaxed) &&
            (state_.load() == State::Playing || state_.load() == State::Paused)) {
            hb.beat("player: decode");
            fillLocked(std::chrono::steady_clock::now() + std::chrono::milliseconds(kFillSliceMs), &more);
        }
        if (!more) updatePreloadLocked();   // csak teli puffernél: a szám indulását a betöltés nem lassítja
    }
}

uint32_t FilePlayer::decideTargetRate(uint32_t srcRate, bool bypassUpsample, bool isDsd, bool* filterOnly) const {
    audioopt::UpsampleRule rule = upsampleOpts_.upsampleRule;
    if (rule == audioopt::UpsampleRule::Off && upsampleEnabled_) {
        rule = audioopt::UpsampleRule::Double;
    }
    const std::vector<uint32_t> supported = out_
        ? out_->supportedRates()
        : std::vector<uint32_t>{ 44100, 48000, 88200, 96000, 176400, 192000 };
    uint32_t target = UpsampleEngine::selectTargetRate(srcRate, rule, supported, upsampleOpts_.upsampleCustom,
                                                       bypassUpsample, isDsd, &upsampleReason_,
                                                       upsampleOpts_.upsampleMaxRate,
                                                       upsampleOpts_.downsampleEngine >= 0);
#if defined(__linux__)
    target = UpsampleEngine::fixedRateTarget(srcRate, target, rule, supported, bypassUpsample, isDsd, upsampleOpts_, &upsampleReason_);
#endif
    if (filterOnly) {
        // Szűrő a DAC rátáján: a DAC a forrást tudja, nagyobbat nem. Ha a forrást sem tudja, a rendszer keverője
        // alakít (vagy a lefelé alakítás), ott a két átalakítás egymás után értelmetlen; a terhelés-tanácsadó felső
        // korlátja (upsampleMaxRate) a köztes 2·srcRate-re is érvényes.
        const uint32_t maxRate = upsampleOpts_.upsampleMaxRate;
        *filterOnly = target == srcRate && upsampleReason_ == "dac_unsupported" && srcRate > 0 && srcRate <= 192000 &&
                      std::find(supported.begin(), supported.end(), srcRate) != supported.end() &&
                      (maxRate == 0 || static_cast<uint64_t>(srcRate) * 2 <= maxRate);
    }
    return target;
}

void FilePlayer::setUpsample(bool on) {
    std::lock_guard<std::mutex> lk(m_);
    upsampleEnabled_ = on;
}

void FilePlayer::setUpsampleOptions(const audioopt::AudioOptions& opts) {
    std::lock_guard<std::mutex> lk(m_);
    upsampleOpts_ = opts;
    openOptions_.store({ static_cast<uint32_t>(std::max(0, opts.fixedRate)), static_cast<uint16_t>(opts.rateMode),
                         static_cast<uint16_t>(opts.keepAwake) });
    upsampleEnabled_ = (opts.upsampleRule != audioopt::UpsampleRule::Off);
    coreWanted_ = load::affinitySupported() ? opts.dedicatedCore : -1;
}

uint64_t FilePlayer::upsampleClippedSamples() const {
    std::lock_guard<std::mutex> lk(m_);
    return upsampler_.clippedSamples();
}

uint64_t FilePlayer::upsampleProcessedFrames() const {
    std::lock_guard<std::mutex> lk(m_);
    return upsampler_.processedFrames();
}

double FilePlayer::upsampleDelayMs() const {
    std::lock_guard<std::mutex> lk(m_);
    if (!upsampleActive_.load() || rate_ == 0) return 0.0;
    return 1000.0 * upsampler_.delayFrames() / static_cast<double>(rate_);
}

std::string FilePlayer::upsampleReason() const {
    std::lock_guard<std::mutex> lk(m_);
    // Szűrő a DAC rátáján: aktív átalakítás saját jelzéssel (a cél = a forrás mintavétele, a felületen külön sor)
    if (isUpsampleFilterOnly()) return "filter_only";
    return upsampleReason_;
}

} // namespace ee_analyzer::player
