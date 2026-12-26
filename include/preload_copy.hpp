#pragma once
/**
 * @file preload_copy.hpp
 * @brief A lejátszó előre készített fájlmásolatai („Következő szám átmásolása előre”): másolás megszakíthatóan,
 *        a kimaradás okával, és egy korábbi, összeomlott futás ott maradt másolatainak törlése.
 *
 * Hely: XDG_RUNTIME_DIR/aqulify-preload (Linuxon ez a RAM-ban lévő, lapozható futásidejű mappa), máshol a rendszer
 * ideiglenes mappájának aqulify-preload almappája, vagyis Windowson és macOS-en a másolat LEMEZRE kerül.
 *
 * Gazda: egy gépen több motor is futhat, ezért minden lejátszó egy véletlen jelet kap, és amíg él (vagy él tőle
 * másolat), zárolva tartja az „aq-<jel>.lock” fájlt; a másolatai „aq-<jel>-<n>.<kit>” nevűek. A takarítás csak akkor
 * töröl, ha a zárfájl zárját megkapta, vagyis a gazda folyamata biztosan nem fut (a zárat a rendszer a folyamat végén,
 * összeomláskor is elengedi). Zárfájl nélküli vagy más nevű fájlhoz (pl. a régi verziók „p0.flac” másolataihoz) nem nyúl.
 */
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace ee_analyzer::player::preload {

/** Miért szól a szám az eredeti helyéről (a status.preload mező „reason” értékei, lásd skipName). */
enum class Skip : uint8_t {
    None,         // nincs kimaradás
    Direct,       // a felhasználó indította, vagy a kapcsoló a szám alatt kapcsolt be: a következő számtól hat
    Late,         // a másolás a szám kezdetéig nem készült el
    TooBig,       // a méretkorlát fölött
    NoSpace,      // nincs elég hely a másolatnak
    ReadError,    // az eredeti fájl nem (vagy nem végig) olvasható
    WriteError,   // a másolat nem írható vagy nem nyitható meg
    Sacd,         // SACD ISO sávja
    Cue,          // egy fájlba mentett lemez száma (CUE)
    Live          // élő vagy hálózati folyam
};
const char* skipName(Skip s) noexcept;

struct Options {
    uint64_t maxBytes = 400ull << 20;
    uint64_t reserveBytes = 64ull << 20;   // ennyi szabad hely a másolat után is maradjon (a futásidejű mappa közös)
    /** Tesztekhez: minden adag előtt hívódik (kész és összes bájt), zár nélkül, a másoló szálon. */
    std::function<void(uint64_t done, uint64_t total)> onChunk;
};
/** Egyszerre ennyit másol; a megszakítást az adagok között nézi. */
constexpr size_t kChunkBytes = 256u << 10;

std::filesystem::path directory();

/** A gazda jele és zárolt fájlja; megszűnéskor a zárfájl törlődik. */
class Owner {
public:
    /** nullptr: a mappa vagy a zárfájl nem hozható létre (vagy a mappa nem a sajátunk). */
    static std::shared_ptr<Owner> create(const std::filesystem::path& dir);
    ~Owner();
    Owner(const Owner&) = delete;
    Owner& operator=(const Owner&) = delete;
    /** A következő másolat útvonala; ext: az eredeti fájl kiterjesztése (a ponttal). */
    std::filesystem::path nextPath(const std::filesystem::path& ext);
    const std::filesystem::path& dir() const { return dir_; }

private:
    Owner() = default;
    std::filesystem::path dir_, lockPath_;
    std::string tag_;
    uint64_t counter_ = 0;
    intptr_t handle_ = -1;
};

/** Egy kész másolat; megszűnéskor törlődik. A gazda zárja legalább addig él, amíg a másolat. */
class TempCopy {
public:
    TempCopy(std::filesystem::path path, uint64_t bytes, std::shared_ptr<Owner> owner)
        : owner_(std::move(owner)), path_(std::move(path)), bytes_(bytes) {}
    ~TempCopy();
    TempCopy(const TempCopy&) = delete;
    TempCopy& operator=(const TempCopy&) = delete;
    std::string path() const;   // UTF-8
    uint64_t bytes() const { return bytes_; }

private:
    std::shared_ptr<Owner> owner_;
    std::filesystem::path path_;
    uint64_t bytes_;
};

/** A fájl mérete (0: nem kérdezhető le). */
uint64_t fileBytes(const std::string& path);

/**
 * A fájl másolása adagonként. aborted: igaznál a másolás abbamarad. nullptr: nincs másolat; why az ok, illetve None, ha
 * megszakították. A félkész fájl mindkét esetben törlődik. owner: a hívó gazdája, az első másolásnál jön létre.
 */
std::shared_ptr<TempCopy> copyFile(const std::string& src, std::shared_ptr<Owner>& owner, const Options& opt,
                                   const std::function<bool()>& aborted, Skip& why);

/** A nem futó gazdák másolatainak és zárfájljainak törlése (a motor indulásakor); a törölt másolatok száma. */
size_t removeStale(const std::filesystem::path& dir = directory());

} // namespace ee_analyzer::player::preload
