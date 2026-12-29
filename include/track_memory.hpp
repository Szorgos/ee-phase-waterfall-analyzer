#pragma once
/**
 * @file track_memory.hpp
 * @brief A lejátszott szám fájlja a memóriában („Szám betöltése a memóriába”): a fájl bájtjai egy saját területre
 *        töltődnek, lejátszás közben. A dekóder ugyanebből olvas; amelyik rész még nincs bent, azt soron kívül kéri.
 *
 * A tárolt fájl kerül a memóriába, nem a kibontott hang, ezért a dekóder ugyanazokat a bájtokat kapja, mint a fájlból.
 * Amint a fájl teljesen bent van, a leírói bezárulnak: a lemez vagy a hálózati tároló a szám végéig nem kell.
 *
 * Szálak: a betöltő szál a load()-ot, a dekóder (akár több is) a readAt()-ot hívja. Valós idejű szálról egyik sem hívható.
 * A terület csak a fájl bájtjait tartalmazza, és a rendszer memóriaképéből (összeomláskor) ki van zárva, ahol ez lehetséges.
 */
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>

namespace ee_analyzer::player {

/** Bájtforrás a dekódereknek a fájl helyett. */
class ByteSource {
public:
    virtual ~ByteSource() = default;
    /** Olvasás a megadott helyről; a fájl végén vagy olvasási hibánál kevesebbet ad vissza. Várhat a lemezre. */
    virtual size_t readAt(uint64_t offset, void* dst, size_t len) = 0;
    virtual uint64_t size() const = 0;
    /** Az egész fájl egyben, ha már a memóriában van; különben nullptr. Az objektum megszűnéséig érvényes marad. */
    virtual const uint8_t* contiguous() { return nullptr; }
};

/** Olvasóhely egy bájtforrásban, a fájlműveletek szokásos jelentésével. */
class ByteCursor {
public:
    ByteCursor() = default;
    explicit ByteCursor(std::shared_ptr<ByteSource> s) : src_(std::move(s)) {}
    explicit operator bool() const { return src_ != nullptr; }
    size_t read(void* dst, size_t n) {
        const size_t got = src_->readAt(pos_, dst, n);
        pos_ += got;
        return got;
    }
    /** whence: SEEK_SET, SEEK_CUR, SEEK_END. A fájl végén túlra is állhat (onnan 0 bájt olvasható), az eleje elé nem. */
    bool seek(int64_t off, int whence) {
        const int64_t from = whence == SEEK_SET ? 0 : static_cast<int64_t>(whence == SEEK_CUR ? pos_ : src_->size());
        if (off < -from) return false;
        pos_ = static_cast<uint64_t>(from + off);
        return true;
    }
    uint64_t tell() const { return pos_; }
    uint64_t size() const { return src_->size(); }

private:
    std::shared_ptr<ByteSource> src_;
    uint64_t pos_ = 0;
};

namespace preload {

/** Miért szól a szám az eredeti helyéről (a status.preload mező „reason” értékei, lásd skipName). */
enum class Skip : uint8_t {
    None,         // nincs kimaradás
    Direct,       // a kapcsoló a szám alatt kapcsolt be, vagy a formátum csak teljesen betöltve olvasható a memóriából
    TooBig,       // a méretkorlát fölött
    NoSpace,      // nincs elég szabad memória
    ReadError,    // az eredeti fájl nem (vagy nem végig) olvasható
    Sacd,         // SACD ISO sávja
    Cue,          // egy fájlba mentett lemez száma (CUE)
    Live          // élő vagy hálózati folyam
};
const char* skipName(Skip s) noexcept;

/** A gép memóriája bájtban; Linuxon a motor vezérlőcsoportjának korlátját is nézi. 0: nem kérdezhető le. */
struct MemoryInfo {
    uint64_t total = 0, available = 0;
};
MemoryInfo systemMemory();
#if defined(__linux__)
/** A vezérlőcsoport és a szülői legszűkebb korlátja és a még felhasználható memóriája (UINT64_MAX: nincs korlát). Teszthez megadható helyről. */
MemoryInfo cgroupMemory(const std::string& selfFile = "/proc/self/cgroup", const std::string& root = "/sys/fs/cgroup");
#endif

struct Options {
    uint64_t maxBytes = 0;       // a mostani és a következő szám együtt; 0: a RAM nyolcada, 64 MB és 2 GB között
    uint64_t reserveBytes = 0;   // ennyi szabad memória a betöltés után is maradjon; 0: a RAM mérete szerint
    std::function<MemoryInfo()> memory;   // tesztekhez; üres: systemMemory()
    /** Tesztekhez: a betöltő szálon minden adag előtt (az e hívásban eddig betöltött és az összes bájt), zár nélkül. */
    std::function<void(uint64_t done, uint64_t total)> onChunk;
    /** Tesztekhez: minden tényleges fájlolvasás előtt, a betöltő és a dekóder szálán is. */
    std::function<void(const std::string& path, uint64_t offset, size_t len)> onFileRead;
};
/** A tényleges korlátok a gép memóriájából (a megadott, nem nulla értékek maradnak). */
Options resolveLimits(Options opt, const MemoryInfo& mem);

/** Amennyit a következő szám elejéből akkor is betöltünk, ha az egész nem fér be: felpörgő lemeznél ez ad időt. */
constexpr uint64_t kHeadBytes = 16ull << 20;

/** Az egy lejátszóhoz tartozó számok által lefoglalt memória összesen (csak a betöltő szál változtatja). */
struct Budget {
    std::atomic<uint64_t> held{0};
};

/** Egy szám fájlja a memóriában; a hely csak a grant() után van lefoglalva, addig minden olvasás a fájlból megy. */
class TrackMemory final : public ByteSource {
public:
    static constexpr size_t kBlock = 128u << 10;

    /** size: a fájl mérete; cap: legfeljebb az első cap bájt kerül a memóriába (a többi mindig a fájlból jön). */
    TrackMemory(std::string path, uint64_t size, std::shared_ptr<Budget> budget, Options opt, uint64_t cap = UINT64_MAX);
    ~TrackMemory() override;
    TrackMemory(const TrackMemory&) = delete;
    TrackMemory& operator=(const TrackMemory&) = delete;

    size_t readAt(uint64_t offset, void* dst, size_t len) override;
    uint64_t size() const override { return size_; }
    const uint8_t* contiguous() override;
    const std::string& path() const { return path_; }

    // ---- a betöltő szál hívja
    /** A hely lefoglalása, ha a korlátba és a szabad memóriába belefér. Ismételten hívható. */
    bool grant();
    /** Csak a fájl elejét tartó terület bővítése a teljes fájlra, ha már belefér; a betöltött rész megmarad. */
    bool grow();
    enum class Load : uint8_t { Done, Aborted, Failed };
    /**
     * Betöltés adagonként, a dekóder helyétől előre, utána az elejétől. aborted: igaznál abbamarad (később folytatható).
     * upTo: csak a fájl első ennyi bájtja. A grant() után hívandó.
     */
    Load load(const std::function<bool()>& aborted, uint64_t upTo = UINT64_MAX);
    /** A hely felszabadítása kevés memóriánál; a szám a fájlból folytatódik. false: nem lehet (a fájl nem nyitható meg). */
    bool release();

    /** A teljesen betöltött terület rögzítése a memóriában (page_lock.hpp); sikertelenség után az unlockPages()-ig nem próbálja újra. */
    void lockPages();
    void unlockPages();
    /** A rögzített bájtok száma. Bármely szálról. */
    uint64_t lockedBytes() const { return locked_.load(std::memory_order_relaxed) ? size_ : 0; }

    /** Az egész fájl a memóriában van, a fájl már nem kell. */
    bool complete() const { return complete_.load(std::memory_order_acquire); }
    bool granted() const { return granted_.load(std::memory_order_acquire); }
    uint64_t loadedBytes() const { return loaded_.load(std::memory_order_relaxed); }
    /** A betöltő szál mért olvasási sebessége, bájt/s (0: még nincs mérés). */
    double bytesPerSecond() const { return speed_.load(std::memory_order_relaxed); }
    /** Miért nem kerül (teljesen) a memóriába; None: betöltve vagy töltődik. */
    Skip skip() const { return skip_.load(std::memory_order_relaxed); }
    void setSkip(Skip s) { skip_.store(s, std::memory_order_relaxed); }

    /** A mappa borítóképe, a betöltéssel együtt beolvasva, hogy a számváltás a képhez se várjon a lemezre. */
    void setCover(std::string mime, std::string bytes);
    /** false: még nincs beolvasva. Üres kép: a mappában nincs borító. */
    bool cover(std::string& mime, std::string& bytes) const;

private:
    enum : uint8_t { kEmpty, kBusy, kReady };
    size_t blockLen(size_t i) const;
    /** A blokk legyen bent: beolvassa, vagy megvárja, ha más olvassa. false: nem olvasható. regionMu_ alatt. */
    bool ensureBlock(size_t i);
    bool readBlock(std::FILE*& f, size_t i);   // a kBusy-ra állított blokk beolvasása és közzététele
    /** Közvetlen olvasás a fájlból a dekóder leírójával. */
    size_t readFile(uint64_t offset, void* dst, size_t len);
    std::FILE* openFile() const;
    bool fits(uint64_t bytes) const;   // a korlátba és a szabad memóriába belefér-e
    void freeRegion();   // a regionMu_ kizárólagos zárja alatt
    void finishIfComplete();

    const std::string path_;
    const uint64_t size_;
    uint64_t cap_;                         // <= size_; csak a betöltő szál írja, a regionMu_ kizárólagos zárja alatt
    const std::shared_ptr<Budget> budget_;
    const Options opt_;
    mutable std::shared_mutex regionMu_;   // olvasás: osztott; foglalás és felszabadítás: kizárólagos
    uint8_t* region_ = nullptr;
    bool pinned_ = false;                  // a contiguous() mutatóját egy dekóder tartja: nem szabadítható fel
    size_t blocks_ = 0;
    std::unique_ptr<std::atomic<uint8_t>[]> state_;
    std::mutex waitMu_;                    // a blokkok állapotváltásának jelzéséhez
    std::condition_variable waitCv_;
    std::mutex fileMu_;                    // a dekóder leírója
    std::FILE* file_ = nullptr;
    uint64_t filePos_ = 0;
    std::FILE* loadFile_ = nullptr;        // csak a betöltő szál
    std::atomic<uint64_t> loaded_{0}, readerAt_{0};
    std::atomic<bool> complete_{false}, granted_{false};
    std::atomic<double> speed_{0.0};
    double loadSec_ = 0.0;                 // csak a betöltő szál
    uint64_t loadBytes_ = 0;
    std::atomic<Skip> skip_{Skip::None};
    std::atomic<bool> locked_{false};
    bool lockTried_ = false;               // csak a betöltő szál
    mutable std::mutex coverMu_;
    bool haveCover_ = false;
    std::string coverMime_, cover_;
};

} // namespace preload
} // namespace ee_analyzer::player
