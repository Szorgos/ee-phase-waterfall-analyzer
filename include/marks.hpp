#pragma once
/**
 * @file marks.hpp
 * @brief Jelölések: egy szám vagy film megjegyzett helyei, névvel (marks.json).
 *
 * - Az azonosító a zenetáré, illetve filmnél a VideoStore-é: útvonal és cím nincs a fájlban.
 * - A hálózatról nyitott film jelölései csak a program futásáig élnek (keep = false): azokhoz semmit nem mentünk.
 * - A sorszám (n) egy azonosítón belül állandó, és törlés után sem kap más jelölés ugyanolyat, amíg a program fut.
 */
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace ee_analyzer::player {

class MarkStore {
public:
    using Save = std::function<void(const std::string& doc)>;
    static constexpr size_t kMaxIds = 2000;       // a legrégebben módosított esik ki
    static constexpr size_t kMaxPerId = 200;
    static constexpr size_t kMaxTitleBytes = 200;

    explicit MarkStore(Save save = nullptr) : save_(std::move(save)) {}

    /** {"type":"marks","id","items":[{n, t, title}]}, hely szerint; ismeretlen azonosítónál üres lista. */
    std::string json(const std::string& id) const;
    /** Hiba: "bad" (azonosító, hely vagy cím), "full". Üres: rendben. keep: a fájlba is kerüljön-e. */
    std::string add(const std::string& id, double t, const std::string& title, bool keep = true);
    /** Hiba: "bad", "unknown". */
    std::string rename(const std::string& id, uint32_t n, const std::string& title);
    std::string remove(const std::string& id, uint32_t n);

    bool load(const std::string& doc);
    std::string doc() const;

private:
    struct Mark {
        uint32_t n = 0;
        double t = 0.0;
        std::string title;
    };
    struct Entry {
        std::string id;
        std::vector<Mark> marks;   // hely szerint
        uint32_t next = 1;
        bool keep = true;
    };
    Entry* findLocked(const std::string& id);
    void changedLocked(const std::string& id);   // az azonosító az elejére, mentés
    std::string docLocked() const;

    mutable std::mutex m_;
    Save save_;
    std::vector<Entry> items_;   // elöl a legutóbb módosított
};

} // namespace ee_analyzer::player
