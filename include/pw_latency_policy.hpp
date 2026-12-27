#pragma once
/**
 * @file pw_latency_policy.hpp
 * @brief A lánc késésének jelzése a rendszer felé (Linux, PipeWire): mennyi, és mikor kell újraküldeni.
 *
 * A videólejátszó és a böngésző a kimenet jelentett késéséhez igazítja a képet. Az „Aqulify” eszköz és a hangkártyára
 * menő stream két külön csomópont, ezért a rendszer a köztük lévő késést magától nem ismeri: az Aqulify eszköz
 * bemenetén a mögötte lévő út (hangkártya, Bluetooth) késését és a sajátunkat együtt kell jelezni (SPA_PARAM_Latency).
 *
 * PipeWire-független, determinisztikus szabályok; a fő hurok hívja (a valós idejű szál nem).
 */
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace ee_analyzer::pw_latency {

/** Az SPA_PARAM_Latency mezői: a késés ütemben (quantum), mintában és ns-ban megadott részének összege. */
struct Latency {
    float minQuantum = 0.0f, maxQuantum = 0.0f;
    int32_t minRate = 0, maxRate = 0;
    int64_t minNs = 0, maxNs = 0;
    bool operator==(const Latency&) const = default;
};

/** A saját késésünk: egész ütemek (a quantummal együtt változik) és idő. */
struct Own {
    float quantum = 0.0f;
    int64_t ns = 0;
};

struct Inputs {
    size_t dspSamples = 0;        // AetherChain::dspLatencySamples (csendben a várható érték)
    uint32_t dspRate = 0;         // a lánc mintavétele
    double irMs = 0.0;            // a konvolver impulzusválaszának saját késése (AetherChain::irDelaySeconds)
    bool crossover = false;       // élő keresztváltó: a fő kimenet is egy ütemmel később szól (output_bus.hpp)
    double outputDelayMs = 0.0;   // beállított késleltetés: a két csatorna közös része és a fő kimeneté (több kimenet)
    double bridgeMs = 0.0;        // a rendszerhang-felmintavételező híd késése (BridgeAverage; 0: nem fut)
};

inline Own ownLatency(const Inputs& in) {
    Own o;
    o.quantum = in.crossover ? 1.0f : 0.0f;
    const double dspMs = in.dspRate > 0 ? 1000.0 * static_cast<double>(in.dspSamples) / in.dspRate : 0.0;
    o.ns = std::llround((dspMs + in.irMs + in.outputDelayMs + in.bridgeMs) * 1e6);
    return o;
}

/**
 * Az Aqulify eszközön jelzendő késés. down: a lejátszó stream mögötti út késése. Szétválasztott módban (saját
 * felmintavételezés) az eszköz ütemezője más quantummal és mintavétellel fut, mint a hangkártyáé, ezért az ütemben és
 * mintában megadott rész csak ns-ra átszámolva érvényes (outQuantum, outRate: a lejátszó stream üteme).
 */
inline Latency combine(const Latency& down, const Own& own, bool decoupled, uint32_t outQuantum, uint32_t outRate) {
    Latency l = down;
    l.minQuantum += own.quantum;
    l.maxQuantum += own.quantum;
    l.minNs += own.ns;
    l.maxNs += own.ns;
    if (decoupled) {
        const double nsPerSample = outRate > 0 ? 1e9 / outRate : 0.0;
        l.minNs += std::llround((static_cast<double>(l.minQuantum) * outQuantum + l.minRate) * nsPerSample);
        l.maxNs += std::llround((static_cast<double>(l.maxQuantum) * outQuantum + l.maxRate) * nsPerSample);
        l.minQuantum = l.maxQuantum = 0.0f;
        l.minRate = l.maxRate = 0;
    }
    return l;
}

inline constexpr int64_t kToleranceNs = 500'000;            // ennél kisebb változást nem jelzünk újra
inline constexpr int64_t kBridgeToleranceNs = 10'000'000;   // a híd mért késése a pufferek miatt kissé ingadozik

/**
 * Változásfigyelő: új értéket csak akkor ad át, ha a jelzettől a tűrésnél jobban eltér, és két egymás utáni ütemben
 * ugyanannyi. Így egy beállítás húzása vagy egy mintavétel-váltás átmenete nem küld köztes értékeket a klienseknek.
 */
class ChangeFilter {
public:
    /** true: a published() most változott. */
    bool update(const Own& now, int64_t toleranceNs) {
        const bool stable = pending_ && same(now, candidate_, toleranceNs);
        candidate_ = now;
        pending_ = !same(now, published_, toleranceNs);
        if (!pending_ || !stable) return false;
        published_ = now;
        pending_ = false;
        return true;
    }
    const Own& published() const { return published_; }

private:
    static bool same(const Own& a, const Own& b, int64_t tol) {
        return a.quantum == b.quantum && std::llabs(a.ns - b.ns) <= tol;
    }
    Own published_{}, candidate_{};
    bool pending_ = false;
};

/**
 * A híd késése: a pillanatnyi töltöttség a blokkos feldolgozás miatt akár több száz ms-os fűrészfog, a középértékét
 * viszont a híd órajel-szabályzója állandóan tartja. Ezért az indulás óta mért átlag számít (legfeljebb kLen
 * leolvasásnyi emlékezettel): gyorsan ad közelítő értéket, utána beáll, és nem vándorol. Ki- vagy túlcsorduláskor a
 * késés valóban megváltozik (epoch), ekkor új átlag indul; amíg nincs elég leolvasás, az előző érték marad.
 */
class BridgeAverage {
public:
    static constexpr int kLen = 1200, kMin = 8;   // 50 ms-os ütemmel 60 s és 0,4 s
    void reset() { *this = BridgeAverage{}; }
    void add(double ms, uint64_t epoch) {
        if (epoch != epoch_) { epoch_ = epoch; n_ = 0; }
        if (n_ < kLen) ++n_;
        mean_ = n_ == 1 ? ms : mean_ + (ms - mean_) / n_;
        if (n_ >= kMin) out_ = mean_;
    }
    double ms() const { return out_; }

private:
    double mean_ = 0.0, out_ = 0.0;
    uint64_t epoch_ = 0;
    int n_ = 0;
};
} // namespace ee_analyzer::pw_latency
