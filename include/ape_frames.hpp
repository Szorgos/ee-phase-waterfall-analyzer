#pragma once
/**
 * @file ape_frames.hpp
 * @brief Monkey's Audio (.ape) keretenkénti dekódolása a MACLib magjával (third_party/decoders/mac), a fejlécei nélkül.
 *
 * A könyvtár fájlkezelője, szálai és címkeolvasója nincs benne: a fejlécet itt olvassuk, korlátokkal. Minden keretet a saját
 * ellenőrző összege igazol, addig a hangja nem adható ki. Egy keret hosszú lehet (a legerősebb fokozaton 1 179 648 minta), ezért
 * részletekben dekódolható. Kivétel nem lép ki innen.
 */
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ee_analyzer::ape {

struct Info {
    uint32_t sampleRate = 0, channels = 0, bitsPerSample = 0, blockAlign = 0;   // blockAlign: egy keretnyi (blokk) minta bájtban
    bool isFloat = false;
    uint32_t frames = 0, blocksPerFrame = 0, finalFrameBlocks = 0;
    uint64_t totalBlocks = 0;
    uint32_t version = 0, level = 0;   // a fájl verziója (3990 = 3.99) és a tömörítés fokozata (1000–5000)
    bool truncated = false;            // a fájl vége hiányzik; a hiányzó keretek a frames értékében már nincsenek benne
};

/** Olvasás a megadott helyről; a fájl végén kevesebbet ad. */
using ReadAt = std::function<size_t(uint64_t offset, void* dst, size_t len)>;

class FrameReader {
public:
    enum class Step { More, Done, Bad };   // folytatni kell / kész és ép / sérült

    virtual ~FrameReader() = default;
    /** nullptr: nem Monkey's Audio, vagy a fejléce hibás. Hangot nem dekódol. */
    static std::unique_ptr<FrameReader> open(ReadAt read, uint64_t fileSize) noexcept;

    const Info& info() const { return info_; }
    uint32_t frameBlocks(uint32_t index) const { return index + 1 < info_.frames ? info_.blocksPerFrame : info_.finalFrameBlocks; }

    virtual void begin(uint32_t index) noexcept = 0;
    /**
     * Az elkezdett keret következő, legfeljebb maxBlocks hosszú része a raw végére (csatornánként váltakozva, a WAV-ban szokásos
     * számformában: 8 bit előjel nélkül, a többi előjeles vagy lebegőpontos). Hibánál újrapróbálja a másik lehetséges módon:
     * ilyenkor a raw elölről kezdődik. A hang csak Done után használható.
     */
    virtual Step step(uint32_t maxBlocks, std::vector<uint8_t>& raw) noexcept = 0;

protected:
    Info info_;
};

} // namespace ee_analyzer::ape
