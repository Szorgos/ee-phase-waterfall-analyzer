#pragma once
/**
 * @file exclusive_dsp.hpp
 * @brief A beépített lejátszó kizárólagos (bitpontos) kimenetének DSP-je: Windowson a WASAPI exclusive, Linuxon a
 *        közvetlen ALSA-kimenet hívja a saját szálán, mert ilyenkor a rendszer DSP-útja (Equalizer APO, illetve a
 *        PipeWire „Aqulify” eszköze) kimarad.
 */
#include <cstddef>
#include <cstdint>
#include <functional>

namespace ee_analyzer::player {

/** A kizárólagos mód DSP-je (a motor adja): a kimenet szála hívja. */
class ExclusiveDsp {
public:
    /** A forrás (a lejátszó vagy a híd) töltőfüggvénye: frames sztereó (váltakozó L, R) keret. */
    using SourceFn = std::function<void(float* stereo, size_t frames)>;

    virtual ~ExclusiveDsp() = default;
    /**
     * Új kizárólagos hangfolyam, a feldolgozás előtt: mintavétel, blokkméret (keret), és a kimenet bitmélysége a
     * ditherhez (16 vagy 24; 0: lebegőpontos vagy 32 bites kimenet, a beállított érték marad).
     */
    virtual void prepare(uint32_t rate, uint32_t blockFrames, int ditherBits) = 0;
    /** Helyben, sztereó (váltakozó L, R) keretek; a blokk mindig a prepare blockFrames értéke. */
    virtual void process(float* stereo, size_t frames) = 0;
    /** A DSP késleltetése a kimenet mintáiban (a jelút kijelzéséhez; bármely szálról). */
    virtual size_t latencySamples() const { return 0; }

    /**
     * Feldolgozási ráta (proc_rate.hpp): a forrás a kimenet rátájának k-szorosán érkezik (k = 1, 2, 4 vagy 8). A
     * következő prepare()-től érvényes; nem valós idejű, leállított kimenetnél hívandó. false: ez a DSP nem tudja
     * (ilyenkor k = 1 marad).
     */
    virtual bool setInputRatio(uint32_t k) { return k == 1; }
    virtual uint32_t inputRatio() const { return 1; }
    /** A visszaalakító decimátor késleltetése a kimenet mintáiban (k = 1: 0; a latencySamples() ezt is tartalmazza). */
    virtual size_t conversionDelayFrames() const { return 0; }
    /**
     * A kimenet egy blokkjának töltése: a forrásból k·frames keret, a feldolgozás és a visszaalakítás után frames keret
     * a kimenetre. Alap (k = 1): source(out, frames), majd process(out, frames) – a régi viselkedés.
     */
    virtual void pull(const SourceFn& source, float* stereo, size_t frames) {
        source(stereo, frames);
        process(stereo, frames);
    }
};

} // namespace ee_analyzer::player
