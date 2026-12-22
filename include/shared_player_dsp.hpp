#pragma once
/**
 * @file shared_player_dsp.hpp
 * @brief A beépített lejátszó saját DSP-lánca a MEGOSZTOTT kimenetben (macOS), rendszerfüggetlenül, hogy a valódi
 *        lánccal Linuxon is tesztelhető legyen (test_shared_player_dsp).
 *
 * Háttér: macOS 14.2 óta a motor a rendszerhangot egy Core Audio tapből olvassa, amelyből a saját folyamat ki van zárva
 * (különben visszacsatolás lenne). A lejátszó megosztott kimenete ugyanebben a folyamatban szól, ezért a motor lánca nem
 * hat rá: a lejátszónak a saját láncát (ChainPlayerDsp) kell futtatnia, mint a kizárólagos módban. BlackHole módban
 * viszont a lejátszó hangja is a motoron megy át, ott a saját lánc kétszer dolgozná fel.
 *
 * Ha a motornak nincs működő forrása (nincs engedély, eszközhiba), a lejátszó hangját szintén senki nem dolgozza fel:
 * a saját lánc akkor is fut.
 *
 * Kapcsolás: a motor és a kimenet szála a PlayerChainGate két atomi jelzőjén át egyeztet. A lánc előbb áll le, és a motor
 * csak utána kezdi feldolgozni a lejátszó hangját, így kétszeres feldolgozás átmenetileg sincs. Zár, foglalás és I/O
 * nincs a hangszálon; várni csak a motor sora vár.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "exclusive_dsp.hpp"

namespace ee_analyzer::player {

/** Honnan olvas most a motor (a lejátszó láncának szempontjából). */
enum class EngineFeed {
    Starting,    // az első indulás eredménye még nem ismert
    None,        // nincs működő forrás (nincs engedély, eszközhiba): a motor biztosan nem dolgoz fel semmit
    Tap,         // rendszerhang-tap (a saját folyamat kizárva vagy nem: ownExcluded)
    BlackHole,   // a rendszer kimenete a BlackHole: a lejátszó hangja is a motoron megy át
};

/**
 * Fusson-e a lejátszó saját lánca a megosztott kimeneten. Csak akkor, ha a motor biztosan nem dolgozza fel a lejátszó
 * hangját: nincs működő forrása, vagy a forrás tap, és a saját folyamat ki van zárva belőle (ownExcluded == 1).
 */
constexpr bool playerChainWanted(EngineFeed feed, int ownExcluded) noexcept {
    return feed == EngineFeed::None || (feed == EngineFeed::Tap && ownExcluded == 1);
}

/**
 * Egyeztetés a motor sora és a lejátszó hangszála között: ki dolgozza fel a lejátszó hangját.
 *  - A motor a publish()-t hívja, mielőtt a lejátszó hangját feldolgozni kezdené, illetve miután biztosan abbahagyta.
 *    Kikapcsoláskor a publish() csak akkor tér vissza, ha a lánc már nem szól (vagy a türelmi idő letelt: ilyenkor a
 *    hangszál nem fut, tehát nem is szól semmi).
 *  - A hangszál a lánc indítása előtt tryEnter()-t, a leállása után leave()-et hív. A tryEnter() előbb jelez, és csak
 *    utána olvassa a kérést (mindkettő seq_cst), így a publish() egyidejű hívása nem csúszhat el mellette.
 */
class PlayerChainGate {
public:
    static constexpr int kWaitMs = 250;   // a halkítás 5 ms, egy blokk legfeljebb kb. 100 ms

    /** A motor sorából (nem hangszálról). Visszatérés: változott-e a kérés. */
    bool publish(EngineFeed feed, int ownExcluded, int waitMs = kWaitMs) {
        const bool want = playerChainWanted(feed, ownExcluded);
        const bool was = wanted_.exchange(want, std::memory_order_seq_cst);
        if (!want) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
            while (busy_.load(std::memory_order_seq_cst) && std::chrono::steady_clock::now() < end)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return was != want;
    }
    bool wanted() const noexcept { return wanted_.load(std::memory_order_seq_cst); }
    /** Szól-e most a lejátszó lánca a megosztott kimeneten. */
    bool busy() const noexcept { return busy_.load(std::memory_order_seq_cst); }

    bool tryEnter() noexcept {
        busy_.store(true, std::memory_order_seq_cst);
        if (wanted()) return true;
        busy_.store(false, std::memory_order_seq_cst);
        return false;
    }
    void leave() noexcept { busy_.store(false, std::memory_order_seq_cst); }

private:
    std::atomic<bool> wanted_{playerChainWanted(EngineFeed::Starting, -1)};
    std::atomic<bool> busy_{false};
};
/**
 * A lejátszó láncának kapcsolója a megosztott kimenetben. A kimenet szála a render() -t hívja a memcpy-szerű átvétel
 * helyett; a többi művelet a kimenet azonos nevű művelete.
 *
 *  - Kikapcsolva (vagy lánc nélkül): a lejátszó mintái változatlanul, ugyanazzal az egyetlen hívással mennek ki.
 *  - Bekapcsolva: a lejátszó mintáin a lánc fut. Az első blokk mérete rögzül, és a lánc mindig ekkora blokkokat kap: a
 *    konvolver a blokkmérethez készül, és ha a Core Audio mintavételt alakít (pl. 48 kHz-es mérőjel 44,1 kHz-es
 *    eszközön), a kért keretszám hívásonként változik. A blokk fel nem használt része a következő hívásra marad; állandó
 *    blokkméretnél nincs maradék, és a feldolgozás helyben fut.
 *  - Átkapcsolás szóló hangnál: a régi út 5 ms alatt elhalkul, és csak utána, csendről úszik fel az új (nem kattan).
 *  - Megosztott módban a hangerőt a hangeszköz állítja: a lánc digitális hangereje (a kizárólagos módé) nem hat.
 *  - Megosztott módban a lánc előtti módosítás (felmintavételezés, ReplayGain) miatt nincs dither: ha a DSP nem módosít,
 *    a lejátszó mintái bitre érintetlenül mennek tovább. Kivétel: új hangfolyam és tekerés után a lánc 5 ms alatt
 *    úszik fel (mint a kizárólagos módban).
 */
class SharedPlayerDsp {
public:
    /** dsp és gate nem birtokolt; a kimenet élettartama alatt élnek. A kimenet megnyitása előtt hívandó. */
    void attach(ExclusiveDsp* dsp, PlayerChainGate* gate) {
        dsp_ = dsp;
        gate_ = gate;
    }

    /** Új hangfolyam, a hangszál indulása előtt. maxFrames: a legnagyobb blokk (itt foglalunk, a hangszálon soha). */
    void open(uint32_t sampleRate, uint32_t maxFrames) {
        block_.assign(static_cast<size_t>(std::max<uint32_t>(1u, maxFrames)) * 2u, 0.0f);
        maxFrames_ = block_.size() / 2u;
        blockFrames_ = 0;
        left_ = 0;
        stale_ = false;
        on_ = false;
        silent_ = true;
        ramp_ = rawIn_ = 0;
        fadeLen_ = std::max<size_t>(1u, sampleRate / 200u);
        if (dsp_) {
            dsp_->setSharedOutput(true);
            dsp_->prepare(sampleRate, static_cast<uint32_t>(maxFrames_), 0);
        }
        open_.store(dsp_ != nullptr, std::memory_order_release);
    }

    /** A hangszál leállása után. A lánc digitális hangereje újra él (a kizárólagos módnak). */
    void close() {
        if (open_.exchange(false, std::memory_order_acq_rel) && dsp_) dsp_->setSharedOutput(false);
        if (gate_) gate_->leave();
        on_ = false;
        left_ = 0;
    }

    /** Fut-e most a lejátszó lánca (nyitott megosztott kimenet, és a motor kéri). Bármely szálról. */
    bool running() const noexcept {
        return open_.load(std::memory_order_acquire) && dsp_ && gate_ && gate_->wanted();
    }

    /**
     * n keret a kimenetre (hangszál, a kimenet render-zárja alatt). src: (float* stereo, size_t frames), a lejátszó
     * render függvénye. Visszatérés: futott-e a lánc ebben a hívásban.
     */
    template <class Source>
    bool render(float* out, size_t n, Source&& src) {
        const size_t call = n;
        const bool ran = on_;
        if (stale_) {                  // ürítés utáni régi maradék: szóló lejátszónál eldobjuk
            left_ = 0;
            stale_ = false;
        }
        if (ramp_ == 0 && running() != on_) {
            if (silent_) switchTo(!on_);   // eddig csend volt: nincs mit elhalkítani
            else ramp_ = fadeLen_;
        }
        silent_ = false;
        if (ramp_ > 0) {               // a régi út elhalkul
            const size_t m = std::min(n, ramp_);
            produce(out, m, call, src);
            for (size_t i = 0; i < m; ++i) scale(out + 2u * i, static_cast<float>(--ramp_) / static_cast<float>(fadeLen_));
            if (ramp_ > 0) return ran;
            out += m * 2u;
            n -= m;
            switchTo(running());
            if (on_ && n > 0) {        // a hívás maradéka csend: a lánc a következő híváson, teljes blokkal indul
                src(out, n);
                std::memset(out, 0, n * 2u * sizeof(float));
                n = 0;
            }
            if (n == 0) return ran || on_;
        }
        produce(out, n, call, src);
        if (!on_ && rawIn_ > 0) {      // a lánc nélküli út felúszik (a lánc a saját ürítése után magától)
            const size_t m = std::min(n, rawIn_);
            for (size_t i = 0; i < m; ++i) scale(out + 2u * i, static_cast<float>(fadeLen_ - rawIn_--) / static_cast<float>(fadeLen_));
        }
        return ran || on_;
    }
    /**
     * Szünetben (a lejátszó nem ad mintát): a már elkért, feldolgozott maradék még kimegy, utána csend. Így a szünet
     * halkítása nem szakad meg a közepén, akkor sem, ha a szünet a hosszú láncot közben ki is ürítette (flush).
     * Visszatérés: a lejátszó helyzetébe számító kiadott keretek (az ürítés utániak már nem számítanak bele).
     */
    size_t renderIdle(float* out, size_t n) {
        ramp_ = 0;
        silent_ = true;
        if (on_ && !running()) {       // szünet közben kapcsolt ki: visszakapcsoláskor a láncban maradt hang ürül
            on_ = false;
            rawIn_ = fadeLen_;
            gate_->leave();
        }
        const size_t kept = takeLeft(out, n);
        if (kept < n) std::memset(out + kept * 2u, 0, (n - kept) * 2u * sizeof(float));
        return stale_ ? 0 : kept;
    }

    /** Tekerés, számváltás: a kimenet render-zárja alatt hívódik. */
    void flush() {
        stale_ = left_ > 0;
        if (dsp_ && open_.load(std::memory_order_acquire)) dsp_->flush();
    }

    uint64_t latencyFrames() const { return running() ? dsp_->latencySamples() : 0; }
    bool startPauseFade(uint32_t sampleRate) {
        if (!chainOn()) return false;
        dsp_->startPauseFade(sampleRate);
        return true;
    }
    /** Ha a lánc a halkítás közben kikapcsol, nincs mire várni. */
    bool pauseFadeDone() const { return !chainOn() || dsp_->pauseFadeDone(); }
    void clearPauseFade() {
        if (dsp_ && open_.load(std::memory_order_acquire)) dsp_->clearPauseFade();
    }

private:
    /** Kéri-e a motor a láncot, és szól-e már (átkapcsolás közben a kettő eltér). */
    bool chainOn() const noexcept { return running() && gate_->busy(); }
    static void scale(float* frame, float g) {
        frame[0] *= g;
        frame[1] *= g;
    }
    /** Az út cseréje csendben (a hangszálon, foglalás nélkül). A régi út maradéka nem szól tovább. */
    void switchTo(bool on) {
        left_ = 0;
        blockFrames_ = 0;
        on_ = on && gate_->tryEnter();
        if (on_) {
            dsp_->flush();             // a láncban maradt régi hang ürül, és a lánc csendről úszik fel
        } else {
            rawIn_ = fadeLen_;
            gate_->leave();
        }
    }
    /** n keret a mostani úton. call: a teljes hívás mérete (a lánc rögzített blokkmérete ebből lesz). */
    template <class Source>
    void produce(float* out, size_t n, size_t call, Source&& src) {
        if (!on_) {
            left_ = 0;
            src(out, n);
            return;
        }
        const size_t kept = takeLeft(out, n);
        out += kept * 2u;
        n -= kept;
        if (blockFrames_ == 0) blockFrames_ = std::min(call, maxFrames_);
        while (n >= blockFrames_) {    // helyben, átmeneti puffer nélkül
            runBlock(out, blockFrames_, src);
            out += blockFrames_ * 2u;
            n -= blockFrames_;
        }
        if (n > 0) {
            runBlock(block_.data(), blockFrames_, src);
            left_ = blockFrames_;
            takeLeft(out, n);
        }
    }
    template <class Source>
    void runBlock(float* stereo, size_t frames, Source&& src) {
        src(stereo, frames);
        dsp_->setInputModified(false);   // a lejátszó minden blokkban jelez; megosztott módban emiatt nincs dither
        dsp_->process(stereo, frames);
    }
    size_t takeLeft(float* out, size_t n) {
        const size_t k = std::min(left_, n);
        if (k == 0) return 0;
        std::memcpy(out, block_.data() + (blockFrames_ - left_) * 2u, k * 2u * sizeof(float));
        left_ -= k;
        return k;
    }

    ExclusiveDsp* dsp_ = nullptr;
    PlayerChainGate* gate_ = nullptr;
    std::atomic<bool> open_{false};
    // A hangszálé (a flush() és a close() a render-zár alatt, illetve leállított hangszálnál írja)
    std::vector<float> block_;       // egy blokk, amelynek a vége (left_ keret) még nem ment ki
    size_t maxFrames_ = 0;
    size_t blockFrames_ = 0;         // a rögzített blokkméret (0: az első hívás dönti el)
    size_t left_ = 0;
    bool stale_ = false;             // a maradék egy flush() előtti hang: csak szünetben megy még ki
    bool on_ = false;                // a lánc útja szól
    bool silent_ = true;             // az előző hívás csend volt (szünet, új hangfolyam)
    size_t fadeLen_ = 1;             // az átkapcsolás halkítása keretben (5 ms)
    size_t ramp_ = 0;                // a régi út elhalkításából hátralévő keretek
    size_t rawIn_ = 0;               // a lánc nélküli út felúsztatásából hátralévő keretek
};

} // namespace ee_analyzer::player
