#pragma once
/**
 * @file preload_copy.hpp
 * @brief A korábbi verziók fájlmásolatainak („Következő szám átmásolása előre”) takarítása. Ez a verzió már nem másol
 *        (a szám a memóriába töltődik, track_memory.hpp), de egy régi, összeomlott futás után maradhatott másolat.
 *
 * Hely: XDG_RUNTIME_DIR/aqulify-preload, máshol a rendszer ideiglenes mappájának aqulify-preload almappája.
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

std::filesystem::path directory();

/** A gazda jele és zárolt fájlja, ahogy a korábbi verziók készítették; megszűnéskor a zárfájl törlődik. */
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

/** A fájl mérete (0: nem kérdezhető le). */
uint64_t fileBytes(const std::string& path);

/** A nem futó gazdák másolatainak és zárfájljainak törlése (a motor indulásakor); a törölt másolatok száma. */
size_t removeStale(const std::filesystem::path& dir = directory());

} // namespace ee_analyzer::player::preload
