#pragma once
/**
 * @file exclusive_dsp.hpp
 * @brief A beépített lejátszó kizárólagos (bitpontos) kimenetének DSP-je: Windowson a WASAPI exclusive, Linuxon a
 *        közvetlen ALSA-kimenet hívja a saját szálán, mert ilyenkor a rendszer DSP-útja (Equalizer APO, illetve a
 *        PipeWire „Aqulify” eszköze) kimarad.
 */
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ee_analyzer::player {

/**
 * Zár- és foglalásmentes 10 ms-os kimeneti szünet-halkítás a lejátszó saját kizárólagos DSP-láncának végére
 * (ChainPlayerDsp, Windows PlayerDsp). Amíg nincs aktív halkítás, egyetlen atomi olvasás után érintetlenül hagyja a
 * mintákat (bitpontos). Csak a lejátszó saját lánca használja; a megosztott rendszerlánc (AetherChain) nem.
 */
class PauseFade {
public:
    static constexpr uint32_t framesForRate(uint32_t sampleRate) noexcept {
        return std::clamp<uint32_t>(sampleRate / 100u, 64u, 8192u);
    }

    /** Halkítás élesítése a vezérlőszálról (a hossz előre kiszámolva, 10 ms). */
    void start(uint32_t sampleRate) noexcept {
        len_.store(framesForRate(sampleRate), std::memory_order_relaxed);
        done_.store(false, std::memory_order_relaxed);
        reqGen_.fetch_add(1u, std::memory_order_release);
        active_.store(true, std::memory_order_release);
    }

    /** Halkítás törlése (szünet beállta, ürítés vagy új hangfolyam előkészítésekor). */
    void clear() noexcept {
        active_.store(false, std::memory_order_release);
        done_.store(true, std::memory_order_release);
    }

    /** Elérte-e a kimenet a teljes csendet (bármely szálról kérdezhető). */
    bool isDone() const noexcept {
        return !active_.load(std::memory_order_acquire) || done_.load(std::memory_order_acquire);
    }

    /** Nincs élesített halkítás (kész, de még nem törölt sincs): a minták érintetlenek. */
    bool idle() const noexcept { return !active_.load(std::memory_order_acquire); }

    /** Valós idejű alkalmazás külön L/R csatornapufferekre, közvetlenül a DSP-lánc kimenetén. */
    void applyPlanar(float* L, float* R, size_t frames) noexcept {
        if (!active_.load(std::memory_order_acquire)) {
            rtRunning_ = false;
            return;
        }
        const uint32_t gen = reqGen_.load(std::memory_order_acquire);
        if (!rtRunning_ || rtGen_ != gen) {
            rtGen_ = gen;
            rtLen_ = std::max<uint32_t>(1u, len_.load(std::memory_order_relaxed));
            rtRem_ = rtLen_;
            rtRunning_ = true;
        }
        if (rtRem_ == 0) {
            std::memset(L, 0, frames * sizeof(float));
            std::memset(R, 0, frames * sizeof(float));
            done_.store(true, std::memory_order_release);
            return;
        }
        const float inv = 1.0f / static_cast<float>(rtLen_);
        size_t i = 0;
        for (; i < frames && rtRem_ > 0; ++i) {
            --rtRem_;
            const float g = static_cast<float>(rtRem_) * inv;
            L[i] *= g;
            R[i] *= g;
        }
        if (rtRem_ == 0) {
            if (i < frames) {
                std::memset(L + i, 0, (frames - i) * sizeof(float));
                std::memset(R + i, 0, (frames - i) * sizeof(float));
            }
            done_.store(true, std::memory_order_release);
        }
    }

private:
    std::atomic<bool> active_{false};
    std::atomic<bool> done_{true};
    std::atomic<uint32_t> len_{480};
    std::atomic<uint32_t> reqGen_{0};
    // Csak a valós idejű kimeneti szál olvassa és írja:
    bool rtRunning_ = false;
    uint32_t rtGen_ = 0;
    uint32_t rtLen_ = 480;
    uint32_t rtRem_ = 0;
};

/**
 * Bitre a bemenet-e a lánc kimenete egy blokkon: in váltakozva (L, R), L / R külön. limit: a lánc vége a nagyobb mintát ide vágja (végtelen:
 * nem vág); a vágás itt nem számít, mert azt mintánként a pontos minta egyeztetése (pcm::pickExact) úgyis látja. Nem foglal, nem ágazik el.
 */
inline bool sameSignal(const float* in, const float* L, const float* R, size_t n, float limit) noexcept {
    uint32_t diff = 0;
    const auto bits = [](float x) { uint32_t u; std::memcpy(&u, &x, sizeof u); return u; };
    const auto cut = [limit](float x) { const float y = x > limit ? limit : x; return y < -limit ? -limit : y; };   // a NaN változatlan
    for (size_t i = 0; i < n; ++i) diff |= (bits(cut(in[2 * i])) ^ bits(L[i])) | (bits(cut(in[2 * i + 1])) ^ bits(R[i]));
    return diff == 0;
}

/** A kizárólagos mód DSP-je (a motor adja): a kimenet szála hívja. */
class ExclusiveDsp {
public:
    virtual ~ExclusiveDsp() = default;
    /**
     * Új kizárólagos hangfolyam, a feldolgozás előtt: mintavétel, blokkméret (keret), és a kimenet bitmélysége a
     * ditherhez (16 vagy 24; 0: lebegőpontos vagy 32 bites kimenet, a beállított érték marad).
     */
    virtual void prepare(uint32_t rate, uint32_t blockFrames, int ditherBits) = 0;
    /** Helyben, sztereó (váltakozó L, R) keretek; a blokk mindig a prepare blockFrames értéke. */
    virtual void process(float* stereo, size_t frames) = 0;
    /**
     * A DSP késleltetése mintában (bármely szálról). A kimenet a lejátszónak is jelenti
     * (PlayerOutput::dspLatencyFrames), hogy a hallott pozíció és a szám vége ezzel számoljon.
     */
    virtual size_t latencySamples() const { return 0; }
    /**
     * A DSP belső állapotának (késleltető vonalak, utózengés) ürítése a következő process() előtt; bármely szálról.
     * A kimenet a saját ürítésekor hívja (tekerés, szünet, kézi számváltás; ALSA: a kimenet szálán, a következő blokk
     * előtt; macOS: a render zárja alatt), hogy a régi hang ne szóljon.
     */
    virtual void flush() {}
    /**
     * A legutóbbi process() érintetlenül hagyta-e a mintákat (a kimenet szálán, közvetlenül utána). Csak ilyenkor kerülhet a helyükre a
     * forrás pontosabb mintája (pcm::exactToInt32). Alapból nem: aki nem tudja, annál a lánc kimenete szól.
     */
    virtual bool untouched() const noexcept { return false; }
    /** Késleltetett lánc kimeneti szünet-halkításának indítása / lekérdezése / törlése (bármely szálról). */
    virtual void startPauseFade(uint32_t sampleRate) { (void)sampleRate; }
    virtual bool pauseFadeDone() const { return true; }
    virtual void clearPauseFade() {}
    /**
     * Jelzi a láncnak, hogy a bemeneti jel a DSP-lánc előtt már módosult (felmintavételezés, ReplayGain,
     * csatorna-keverés, DSD->PCM). Valós idejű szálról is hívható (csak atomi írás).
     */
    virtual void setInputModified(bool modified) noexcept { (void)modified; }
    /**
     * Új szám első mintái jönnek a következő process() hívással (kézi váltás és folyamatos továbblépés is; tekerés nem). A
     * felvétel átlagához igazodó modul (Kompresszor) elölről mér. Valós idejű szálról is hívható (csak atomi írás).
     */
    virtual void newTrack() noexcept {}
    /**
     * A lánc a megosztott kimenetben fut-e (shared_player_dsp.hpp, macOS; alapból nem; nem valós idejű szálról, álló
     * kimenetnél). Ilyenkor a lánc saját digitális hangereje nem hat, mert a hangeszközé szabályoz (a beállított érték
     * megmarad), és ha a lánc nem módosít, a lejátszó mintái bitre érintetlenül mennek tovább (a ±1,0-s vágás sem fut:
     * az a rendszer keverőjének és hangerejének dolga, mint lánc nélkül).
     */
    virtual void setSharedOutput(bool on) { (void)on; }
};

} // namespace ee_analyzer::player
