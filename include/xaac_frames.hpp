#pragma once
/**
 * @file xaac_frames.hpp
 * @brief AAC-ELD és xHE-AAC (USAC) csomagok dekódolása a libxaac könyvtárral (third_party/decoders/xaac). A könyvtár fejléceit csak
 *        a src/xaac_frames.cpp látja; kivétel nem lép ki innen.
 *
 * A könyvtár maga nem foglal memóriát: a megnyitáskor kért, rögzített méretű területeken dolgozik. A dekóder szálán fut, nem a
 * valós idejűn.
 */
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace ee_analyzer::player {

class XaacFrames {
public:
    /** Ezt a könyvtárat kéri-e az AudioSpecificConfig: 39 (AAC-ELD) vagy 42 (xHE-AAC). Minden más típus a FAAD2-é. */
    static bool handles(const uint8_t* asc, size_t n) noexcept;

    /** nullptr: hibás vagy nem támogatott beállítás (kettőnél több csatorna, 960-as xHE-keret). */
    static std::unique_ptr<XaacFrames> open(const uint8_t* asc, size_t n) noexcept;

    XaacFrames(const XaacFrames&) = delete;
    XaacFrames& operator=(const XaacFrames&) = delete;
    ~XaacFrames();

    /** Előzmény nélküli állapot (tekerés, sérült csomag után). */
    bool reset() noexcept;

    /**
     * Egy csomag hangja, váltakozva, -1..1 között. false: sérült csomag. Az xHE-AAC sérült csomag után csak a következő független
     * csomagtól (startsHere) ad újra hangot, mert a közbülsők a hiányzóra épülnek, és zaj volna belőlük.
     */
    bool decode(const uint8_t* au, size_t n, std::vector<float>& pcm, size_t& frames) noexcept;

    /** Az utolsó sikertelen decode() csak kihagyott egy ép, de előzmény nélkül nem dekódolható csomagot. */
    bool skipped() const { return skipped_; }

    /**
     * A könyvtár késése a szabványos dekóderéhez képest, kimeneti mintában: ennyivel később szól, mint amihez a fájl vágási adatai
     * igazodnak. Az ELD SBR- és sztereó-szintézisének szűrőiből jön (mérve); a sima ELD-nél és az xHE-AAC-nál nulla.
     */
    uint32_t delay() const { return delay_; }

    /** Dekódolható-e a csomag az előzőek nélkül (xHE-AAC: usacIndependencyFlag; ELD: bármelyik). */
    bool startsHere(const uint8_t* au, size_t n) const noexcept;

    bool isUsac() const { return usac_; }
    uint32_t sampleRate() const { return rate_; }   // az első sikeres csomag után érvényes
    uint32_t channels() const { return ch_; }

private:
    struct Impl;
    XaacFrames();
    bool call(int cmd, int idx, void* value) noexcept;
    bool feed(const uint8_t* data, size_t n) noexcept;
    bool execute(std::vector<float>& pcm, size_t& frames);
    bool lengthFits(size_t n) noexcept;

    std::unique_ptr<Impl> d_;
    std::vector<uint8_t> asc_;
    bool usac_ = false, monoCore_ = false, ready_ = false, needStart_ = false, skipped_ = false;
    uint32_t rate_ = 0, ch_ = 0, delay_ = 0;
    static constexpr int kTrustExact = 4;
    int exactRun_ = 0;   // ennyi csomag hossza volt eddig pontos (legfeljebb kTrustExact); -1: volt közte pontatlan
};

} // namespace ee_analyzer::player
