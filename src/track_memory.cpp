/**
 * @file track_memory.cpp
 * @brief A lejátszott szám fájlja a memóriában (a leírás: track_memory.hpp).
 */
#include "track_memory.hpp"

#include "page_lock.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <new>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#endif

namespace ee_analyzer::player::preload {

namespace {

constexpr uint64_t kMB = 1ull << 20;

bool seekTo(std::FILE* f, uint64_t off) {
#ifdef _WIN32
    return _fseeki64(f, static_cast<__int64>(off), SEEK_SET) == 0;
#else
    return fseeko(f, static_cast<off_t>(off), SEEK_SET) == 0;
#endif
}

#ifdef _WIN32
/** A terület kizárása a rendszer hibajelentésének memóriaképéből; a régebbi Windowsokon nincs ilyen hívás. */
void excludeFromDump(void* p, size_t n, bool on) {
    const HMODULE k = ::GetModuleHandleW(L"kernel32.dll");
    if (!k || n > std::numeric_limits<DWORD>::max()) return;
    if (on) {
        using Fn = HRESULT(WINAPI*)(const void*, DWORD);
        if (const auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(k, "WerRegisterExcludedMemoryBlock"))))
            f(p, static_cast<DWORD>(n));
    } else {
        using Fn = HRESULT(WINAPI*)(const void*);
        if (const auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(k, "WerUnregisterExcludedMemoryBlock"))))
            f(p);
    }
}
#endif

uint8_t* mapRegion(size_t n) {
#ifdef _WIN32
    void* p = ::VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (p) excludeFromDump(p, n, true);
    return static_cast<uint8_t*>(p);
#else
    void* p = ::mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return nullptr;
#ifdef MADV_DONTDUMP
    ::madvise(p, n, MADV_DONTDUMP);
#endif
    return static_cast<uint8_t*>(p);
#endif
}

void unmapRegion(uint8_t* p, size_t n) {
#ifdef _WIN32
    excludeFromDump(p, n, false);
    ::VirtualFree(p, 0, MEM_RELEASE);
#else
    ::munmap(p, n);
#endif
}

#if defined(__linux__)
/** Egyetlen szám egy rendszerfájlból; false: nem olvasható vagy nem szám (pl. „max”). */
bool readNumber(const std::string& path, uint64_t& v) {
    std::ifstream f(path);
    return static_cast<bool>(f >> v);
}

/** „kulcs érték” sorokból az érték; 0: nincs. */
uint64_t readKeyed(const std::string& path, const std::string& key) {
    std::ifstream f(path);
    std::string k, rest;
    uint64_t v = 0;
    while (f >> k >> v) {
        if (k == key) return v;
        std::getline(f, rest);
    }
    return 0;
}

#endif

} // namespace

const char* skipName(Skip s) noexcept {
    switch (s) {
    case Skip::Direct: return "direct";
    case Skip::TooBig: return "too_big";
    case Skip::NoSpace: return "no_space";
    case Skip::ReadError: return "read_error";
    case Skip::Sacd: return "sacd";
    case Skip::Cue: return "cue";
    case Skip::Live: return "live";
    default: return "";
    }
}

#if defined(__linux__)
MemoryInfo cgroupMemory(const std::string& selfFile, const std::string& root) {
    MemoryInfo best{ UINT64_MAX, UINT64_MAX };
    std::ifstream self(selfFile);
    std::string line;
    while (std::getline(self, line)) {
        if (line.rfind("0::/", 0) != 0) continue;   // csak az egységes (v2) fa
        std::string dir = line.substr(3);
        while (!dir.empty() && dir != "/") {
            const std::string base = root + dir;
            uint64_t max = 0, cur = 0;
            if (readNumber(base + "/memory.max", max) && readNumber(base + "/memory.current", cur)) {
                // a fájlgyorsítótár régi része bármikor eldobható
                const uint64_t cache = readKeyed(base + "/memory.stat", "inactive_file");
                cur -= std::min(cur, cache);
                best.total = std::min(best.total, max);
                best.available = std::min(best.available, max > cur ? max - cur : 0);
            }
            dir.erase(dir.find_last_of('/'));
        }
    }
    return best;
}
#endif

MemoryInfo systemMemory() {
    MemoryInfo m;
#if defined(_WIN32)
    MEMORYSTATUSEX s{};
    s.dwLength = sizeof(s);
    if (::GlobalMemoryStatusEx(&s)) {
        m.total = s.ullTotalPhys;
        m.available = std::min<uint64_t>(s.ullAvailPhys, s.ullAvailPageFile);
    }
#elif defined(__APPLE__)
    size_t len = sizeof(m.total);
    if (::sysctlbyname("hw.memsize", &m.total, &len, nullptr, 0) != 0) m.total = 0;
    vm_statistics64_data_t vs{};
    mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
    if (::host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vs), &n) == KERN_SUCCESS)
        m.available = (static_cast<uint64_t>(vs.free_count) + vs.inactive_count + vs.purgeable_count) * static_cast<uint64_t>(::getpagesize());
#elif defined(__linux__)
    // Korlátozott csoportban a korlát számít a gép memóriájának: a tartalék és a felső határ is ahhoz igazodik
    const MemoryInfo cg = cgroupMemory();
    m.total = std::min(readKeyed("/proc/meminfo", "MemTotal:") * 1024, cg.total);
    m.available = std::min(readKeyed("/proc/meminfo", "MemAvailable:") * 1024, cg.available);
#endif
    return m;
}

Options resolveLimits(Options opt, const MemoryInfo& mem) {
    if (opt.maxBytes == 0) opt.maxBytes = std::clamp<uint64_t>(mem.total / 8, 64 * kMB, 2048 * kMB);
    if (opt.reserveBytes == 0) opt.reserveBytes = mem.total <= 2200 * kMB ? 256 * kMB : std::max<uint64_t>(mem.total / 4, 512 * kMB);
    return opt;
}

TrackMemory::TrackMemory(std::string path, uint64_t size, std::shared_ptr<Budget> budget, Options opt, uint64_t cap)
    : path_(std::move(path)), size_(size), cap_(std::min(cap, size)), budget_(std::move(budget)), opt_(std::move(opt)),
      blocks_(static_cast<size_t>((cap_ + kBlock - 1) / kBlock)) {}

TrackMemory::~TrackMemory() {
    freeRegion();
    if (file_) std::fclose(file_);
    if (loadFile_) std::fclose(loadFile_);
}

std::FILE* TrackMemory::openFile() const {
#if defined(__cpp_char8_t)
    const std::filesystem::path p(std::u8string(reinterpret_cast<const char8_t*>(path_.data()), path_.size()));
#else
    const std::filesystem::path p = std::filesystem::u8path(path_);
#endif
#ifdef _WIN32
    return _wfopen(p.c_str(), L"rb");
#else
    return std::fopen(p.c_str(), "rbe");
#endif
}

size_t TrackMemory::blockLen(size_t i) const {
    return static_cast<size_t>(std::min<uint64_t>(kBlock, cap_ - static_cast<uint64_t>(i) * kBlock));
}

bool TrackMemory::fits(uint64_t bytes) const {
    if (bytes > std::numeric_limits<size_t>::max()) return false;
    const MemoryInfo mem = opt_.memory ? opt_.memory() : systemMemory();
    const Options lim = resolveLimits(opt_, mem);
    const uint64_t own = region_ ? cap_ : 0;
    // A fájl eleje (kHeadBytes) a korláton felül is befér, ha van szabad memória
    if (bytes == size_ && budget_->held.load() - own + bytes > lim.maxBytes) return false;
    return mem.available >= bytes && mem.available - bytes >= lim.reserveBytes;
}

bool TrackMemory::grant() {
    if (granted()) return true;
    if (cap_ == 0 || !fits(cap_)) return false;
    std::unique_ptr<std::atomic<uint8_t>[]> st(new (std::nothrow) std::atomic<uint8_t>[blocks_]);
    uint8_t* p = st ? mapRegion(static_cast<size_t>(cap_)) : nullptr;
    if (!p) return false;
    for (size_t i = 0; i < blocks_; ++i) st[i].store(kEmpty, std::memory_order_relaxed);
    budget_->held += cap_;
    std::unique_lock<std::shared_mutex> lk(regionMu_);
    region_ = p;
    state_ = std::move(st);
    loaded_ = 0;
    granted_.store(true, std::memory_order_release);
    return true;
}

bool TrackMemory::grow() {
    if (!granted() || cap_ == size_ || !fits(size_)) return false;
    const size_t blocks = static_cast<size_t>((size_ + kBlock - 1) / kBlock);
    std::unique_ptr<std::atomic<uint8_t>[]> st(new (std::nothrow) std::atomic<uint8_t>[blocks]);
    uint8_t* p = st ? mapRegion(static_cast<size_t>(size_)) : nullptr;
    if (!p) return false;
    std::unique_lock<std::shared_mutex> lk(regionMu_);   // olvasó most nincs bent, így félkész blokk sem
    // Az utolsó, csonka blokk (ha a cap_ nem a blokkhatáron van) újra betöltődik
    const size_t keep = static_cast<size_t>(cap_ / kBlock);
    uint64_t have = 0;
    for (size_t i = 0; i < blocks; ++i) {
        const bool ready = i < keep && state_[i].load(std::memory_order_relaxed) == kReady;
        if (ready) std::memcpy(p + i * kBlock, region_ + i * kBlock, kBlock);
        st[i].store(ready ? kReady : kEmpty, std::memory_order_relaxed);
        have += ready ? kBlock : 0;
    }
    unmapRegion(region_, static_cast<size_t>(cap_));
    budget_->held += size_ - cap_;
    region_ = p;
    state_ = std::move(st);
    cap_ = size_;
    blocks_ = blocks;
    loaded_ = have;
    return true;
}

void TrackMemory::freeRegion() {
    if (!region_) return;
    unlockPages();
    unmapRegion(region_, static_cast<size_t>(cap_));
    region_ = nullptr;
    state_.reset();
    budget_->held -= cap_;
    granted_ = false;
    complete_ = false;
    loaded_ = 0;
}

bool TrackMemory::release() {
    {
        std::lock_guard<std::mutex> lk(fileMu_);
        if (!file_) {
            file_ = openFile();
            filePos_ = 0;
        }
        if (!file_) return false;
    }
    std::unique_lock<std::shared_mutex> lk(regionMu_);
    if (pinned_) return false;
    freeRegion();
    return true;
}

void TrackMemory::lockPages() {
    if (lockTried_ || !complete()) return;
    lockTried_ = true;
    locked_ = pagelock::lock(region_, static_cast<size_t>(cap_));
}

void TrackMemory::unlockPages() {
    lockTried_ = false;
    if (locked_.exchange(false)) pagelock::unlock(region_, static_cast<size_t>(cap_));
}

const uint8_t* TrackMemory::contiguous() {
    std::unique_lock<std::shared_mutex> lk(regionMu_);
    if (!complete()) return nullptr;
    pinned_ = true;
    return region_;
}

size_t TrackMemory::readFile(uint64_t offset, void* dst, size_t len) {
    std::lock_guard<std::mutex> lk(fileMu_);
    if (!file_) {
        file_ = openFile();
        filePos_ = 0;
        if (!file_) return 0;
    }
    if (opt_.onFileRead) opt_.onFileRead(path_, offset, len);
    // Folytatólagos olvasásnál nincs ugrás: az eldobná a leíró pufferét
    if (filePos_ != offset && !seekTo(file_, offset)) {
        filePos_ = UINT64_MAX;
        return 0;
    }
    const size_t got = std::fread(dst, 1, len, file_);
    if (got < len) std::clearerr(file_);
    filePos_ = offset + got;
    return got;
}

bool TrackMemory::readBlock(std::FILE*& f, size_t i) {
    const uint64_t off = static_cast<uint64_t>(i) * kBlock;
    const size_t n = blockLen(i);
    bool ok = false;
    if (&f == &file_) {
        ok = readFile(off, region_ + off, n) == n;
    } else {
        if (opt_.onFileRead) opt_.onFileRead(path_, off, n);
        ok = f && seekTo(f, off) && std::fread(region_ + off, 1, n, f) == n;
    }
    if (ok) loaded_ += n;
    {
        std::lock_guard<std::mutex> lk(waitMu_);
        state_[i].store(ok ? kReady : kEmpty, std::memory_order_release);
    }
    waitCv_.notify_all();
    return ok;
}

bool TrackMemory::ensureBlock(size_t i) {
    for (;;) {
        uint8_t s = state_[i].load(std::memory_order_acquire);
        if (s == kReady) return true;
        if (s == kEmpty && state_[i].compare_exchange_strong(s, kBusy)) return readBlock(file_, i);
        std::unique_lock<std::mutex> lk(waitMu_);
        waitCv_.wait(lk, [&] { return state_[i].load(std::memory_order_acquire) != kBusy; });
    }
}

size_t TrackMemory::readAt(uint64_t offset, void* dst, size_t len) {
    if (offset >= size_) return 0;
    len = static_cast<size_t>(std::min<uint64_t>(len, size_ - offset));
    auto* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    std::shared_lock<std::shared_mutex> lk(regionMu_);
    while (done < len) {
        const uint64_t at = offset + done;
        size_t n = len - done;
        if (region_ && at < cap_) {
            const size_t i = static_cast<size_t>(at / kBlock), in = static_cast<size_t>(at % kBlock);
            n = std::min(n, blockLen(i) - in);
            if (ensureBlock(i)) {
                std::memcpy(out + done, region_ + at, n);
                done += n;
                continue;
            }
        }
        const size_t got = readFile(at, out + done, n);   // nincs a memóriában (vagy a blokk nem olvasható végig)
        done += got;
        if (got < n) break;
    }
    readerAt_.store(offset + done, std::memory_order_relaxed);
    return done;
}

void TrackMemory::finishIfComplete() {
    if (loaded_.load() < cap_) return;
    if (loadFile_) std::fclose(loadFile_);
    loadFile_ = nullptr;
    if (cap_ < size_) return;   // csak az eleje van bent: a dekódernek a fájl még kell
    complete_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lk(fileMu_);
    if (file_) std::fclose(file_);
    file_ = nullptr;
}

TrackMemory::Load TrackMemory::load(const std::function<bool()>& aborted, uint64_t upTo) {
    if (!granted()) return Load::Failed;
    const size_t want = static_cast<size_t>((std::min(upTo, cap_) + kBlock - 1) / kBlock);
    uint64_t mine = 0;
    // A terület a betöltő szál saját munkája alatt nem szűnhet meg: a release()-t is ez a szál hívja
    for (;;) {
        // A dekóder helyétől előre, utána az elejétől: így a dekóder a betöltés mögött olvas, nem előtte
        const size_t from = std::min(static_cast<size_t>(readerAt_.load(std::memory_order_relaxed) / kBlock), want);
        size_t pick = want;
        bool busy = false;
        for (size_t k = 0; k < want && pick == want; ++k) {
            const size_t i = (from + k) % want;
            const uint8_t s = state_[i].load(std::memory_order_acquire);
            if (s == kEmpty) pick = i;
            else busy |= s == kBusy;
        }
        if (pick == want) {
            if (!busy) break;
            std::unique_lock<std::mutex> lk(waitMu_);   // az utolsó blokkokat épp a dekóder olvassa
            waitCv_.wait_for(lk, std::chrono::milliseconds(20));
            if (aborted && aborted()) return Load::Aborted;
            continue;
        }
        if (opt_.onChunk) opt_.onChunk(mine, cap_);
        if (aborted && aborted()) return Load::Aborted;
        if (!loadFile_ && !(loadFile_ = openFile())) return Load::Failed;
        uint8_t s = kEmpty;
        if (!state_[pick].compare_exchange_strong(s, kBusy)) continue;
        const auto t0 = std::chrono::steady_clock::now();
        if (!readBlock(loadFile_, pick)) return Load::Failed;
        loadSec_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        loadBytes_ += blockLen(pick);
        mine += blockLen(pick);
        if (loadSec_ > 0.0) speed_.store(static_cast<double>(loadBytes_) / loadSec_, std::memory_order_relaxed);
    }
    finishIfComplete();
    return Load::Done;
}

void TrackMemory::setCover(std::string mime, std::string bytes) {
    std::lock_guard<std::mutex> lk(coverMu_);
    coverMime_ = std::move(mime);
    cover_ = std::move(bytes);
    haveCover_ = true;
}

bool TrackMemory::cover(std::string& mime, std::string& bytes) const {
    std::lock_guard<std::mutex> lk(coverMu_);
    if (!haveCover_) return false;
    mime = coverMime_;
    bytes = cover_;
    return true;
}

} // namespace ee_analyzer::player::preload
