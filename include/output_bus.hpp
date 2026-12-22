#pragma once
/**
 * @file output_bus.hpp
 * @brief Több kimenet: a fő hangszál és a további kimenetek streamjei közti közös puffer, ütemazonosítóhoz kötött olvasással.
 *
 * A fő hangszál ütemenként feljegyzi a gráf-ütem azonosítóját, az írási hely kezdetét (W) és az ütem hosszát (n), majd
 * minden kimenet jelét ugyanarra a helyre írja. Az olvasó nem a puffer töltöttségéből, hanem az ütem azonosítójából
 * számol: mindig a [W − D, W − D + n) szakaszt adja, D = n. Ezt a korábbi ütemek már megírták, ezért mindegy, hogy az
 * adott ütemben az író vagy az olvasó fut előbb. Új streamnél, kimaradásnál, quantum- és rátaváltásnál nincs mit
 * újratölteni: az olvasási hely magától ugyanoda áll vissza. Keresztváltónál a fő kimenet is innen, ugyanezzel a
 * számítással olvas, ezért az utak közt 0 minta az eltolódás.
 *
 * Tartalék, ha az író és az olvasó tartósan nem közös ütemezőn fut (az azonosítók nem találkoznak): két ütemnyi
 * előtöltés, folyamatos olvasás, és csak nagy eltérésnél korrekció, átúsztatva. Eltérő rátánál az olvasó néma.
 *
 * Egy író, kimenetenként egy olvasó; nincs foglalás és zár. Az olvasó a másolás után ellenőrzi, hogy közben nem írták-e
 * felül a szakaszt (mint a SeqBox).
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace ee_analyzer {
namespace multiout {

/** A váltások átúsztatásának hossza (5 ms) mintában. */
inline uint32_t busFadeLen(uint32_t rate) { return std::max<uint32_t>(16u, (rate ? rate : 48000u) / 200u); }

template <uint32_t kFramesPow2, int kOutputs>
class OutputBus {
    static_assert((kFramesPow2 & (kFramesPow2 - 1)) == 0, "kettőhatvány méret kell");

public:
    static constexpr uint32_t kFrames = kFramesPow2;
    static constexpr uint32_t kMaxQuantum = kFrames / 2;   // egy ütem írása mellett az előző ütem még olvasható

    OutputBus() {
        for (auto& f : floor_) f.store(kOrigin, std::memory_order_relaxed);
    }

    // ------------------------------------------------------------ író (fő hangszál)

    /**
     * Egy ütem jele. aligned (keresztváltó): az 1. kimenet is innen szól vissza, ugyanazzal az egy quantumnyi
     * késleltetéssel, mint a többi; különben (független zónák) közvetlen marad.
     */
    void publish(bool aligned, int numOutputs, float* const* oL, float* const* oR, uint32_t n, int64_t cycle, uint32_t rate) {
        const uint32_t fade = std::min({ busFadeLen(rate), n, mainDelay_ });
        begin(cycle, n, rate);
        if (aligned) {
            write(0, oL[0], oR[0]);
        } else {
            mix(0, start_ - mainDelay_, fade, floor_[0].load(std::memory_order_relaxed), busFadeLen(rate), oL[0], oR[0]);
            skip(0);
        }
        for (int k = 1; k < kOutputs; ++k) {
            if (k < numOutputs) write(k, oL[k], oR[k]);
            else skip(k);
        }
        done_.store(start_ + n, std::memory_order_release);
        if (aligned) fetch(0, start_ - n, start_ - mainDelay_, mainDelay_ != n ? fade : 0u, n, rate, oL[0], oR[0]);
        mainDelay_ = aligned ? n : 0u;
    }
    /** A több kimenet ki: a késleltetett fő kimenetről a közvetlen jelre úsztat; a következő publish() tiszta lappal indul. */
    void bypass(float* l, float* r, uint32_t n, uint32_t rate) {
        mix(0, done_.load(std::memory_order_relaxed) - mainDelay_, std::min({ busFadeLen(rate), n, mainDelay_ }),
            floor_[0].load(std::memory_order_relaxed), busFadeLen(rate), l, r);
        mainDelay_ = 0;
        running_ = false;
    }

private:
    /** Az ütem kezdete, az írások előtt. Szünet vagy rátaváltás után a korábbi tartalom némának számít. */
    void begin(int64_t cycle, uint32_t n, uint32_t rate) {
        start_ = done_.load(std::memory_order_relaxed);
        n_ = n;
        if (!running_ || rate != rate_) for (auto& f : floor_) f.store(start_, std::memory_order_relaxed);
        running_ = true;
        rate_ = rate;
        busy_.store(start_ + n, std::memory_order_relaxed);
        const uint64_t h = head_.load(std::memory_order_relaxed);
        Rec& r = recs_[h % kRecs];
        r.cycle.store(cycle, std::memory_order_relaxed);
        r.start.store(start_, std::memory_order_relaxed);
        r.n.store(n, std::memory_order_relaxed);
        r.rate.store(rate, std::memory_order_relaxed);
        head_.store(h + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);   // a busy_ előbb látszik, mint a felülírt minták
    }
    void write(int k, const float* l, const float* r) {
        const uint32_t at = static_cast<uint32_t>(start_ & (kFrames - 1)), first = std::min(n_, kFrames - at);
        std::memcpy(&L_[k][at], l, first * sizeof(float));
        std::memcpy(&R_[k][at], r, first * sizeof(float));
        std::memcpy(&L_[k][0], l + first, (n_ - first) * sizeof(float));
        std::memcpy(&R_[k][0], r + first, (n_ - first) * sizeof(float));
    }
    /** A k-adik kimenet ebben az ütemben nem szól: az eddigi helye régi tartalmat takar, ezért néma. */
    void skip(int k) { floor_[k].store(start_ + n_, std::memory_order_relaxed); }

public:
    // ------------------------------------------------------------ olvasó

    /** Az adott gráf-ütem írási helye. matched: az azonosító szerint az író és az olvasó közös ütemezőn fut. */
    struct Place {
        bool matched = false;
        int64_t w = 0;
        uint32_t prevN = 0, rate = 0;
    };
    /** @param prevCycle az olvasó előző üteme: ha az író az idén még nem futott, ez igazolja a közös ütemezőt. */
    Place locate(int64_t cycle, int64_t prevCycle) const {
        Place p;
        const uint64_t h = head_.load(std::memory_order_acquire);
        bool found = false, wantPrev = false;
        for (uint64_t i = h; i > 0 && h - i < kLook; --i) {
            const Rec& r = recs_[(i - 1) % kRecs];
            const int64_t c = r.cycle.load(std::memory_order_relaxed);
            if (c > cycle) continue;   // az olvasó késik: az író már továbblépett
            const int64_t s = r.start.load(std::memory_order_relaxed);
            const uint32_t n = r.n.load(std::memory_order_relaxed);
            if (c == cycle) {
                p = Place{ true, s, n, r.rate.load(std::memory_order_relaxed) };
                found = wantPrev = true;
                continue;
            }
            if (!found) {
                p = Place{ false, s + n, n, r.rate.load(std::memory_order_relaxed) };
                found = true;
            } else if (wantPrev) {
                p.prevN = n;
            }
            wantPrev = false;
            if (p.matched || c < prevCycle) break;
            if (c == prevCycle) { p.matched = true; break; }
        }
        return p;
    }

    /** Eddig a helyig kész minden kimenet jele. */
    int64_t written() const { return done_.load(std::memory_order_acquire); }

    /**
     * n minta a pos helyről; fade > 0: az első fade mintán az old helyről úsztat át (quantumváltás, korrekció).
     * false: a szakasz még nincs kész, vagy közben felülíródott; a kimenet ilyenkor néma.
     */
    bool fetch(int k, int64_t pos, int64_t old, uint32_t fade, uint32_t n, uint32_t rate, float* L, float* R) const {
        fade = std::min(fade, n);
        const int64_t w = written();
        const bool ready = n <= kMaxQuantum && pos + n <= w && (fade == 0 || old + fade <= w);
        if (ready) {
            const int64_t f = floor_[k].load(std::memory_order_relaxed);
            const uint32_t ramp = busFadeLen(rate);
            copy(L_[k], pos, n, f, ramp, L);
            copy(R_[k], pos, n, f, ramp, R);
            mix(k, old, fade, f, ramp, L, R);
            std::atomic_thread_fence(std::memory_order_acquire);
            const int64_t low = fade ? std::min(pos, old) : pos;
            if (busy_.load(std::memory_order_relaxed) - low <= static_cast<int64_t>(kFrames)) return true;
        }
        std::memset(L, 0, n * sizeof(float));
        std::memset(R, 0, n * sizeof(float));
        return false;
    }

private:
    static constexpr int64_t kOrigin = kFrames;   // az olvasási hely így sosem negatív
    static constexpr uint64_t kRecs = 64, kLook = 16;
    using Ring = std::array<float, kFrames>;

    struct Rec {
        std::atomic<int64_t> cycle{ 0 }, start{ 0 };
        std::atomic<uint32_t> n{ 0 }, rate{ 0 };
    };

    /** A kezdőhely (floor) előtt csend, utána ramp mintás felúsztatás: helyhez kötött, ezért minden olvasónál azonos. */
    static float sample(const Ring& b, int64_t p, int64_t floor, uint32_t ramp) {
        if (p < floor) return 0.0f;
        const float x = b[static_cast<size_t>(p & (kFrames - 1))];
        return p - floor < ramp ? x * (static_cast<float>(p - floor + 1) / static_cast<float>(ramp + 1)) : x;
    }
    static void copy(const Ring& b, int64_t pos, uint32_t n, int64_t floor, uint32_t ramp, float* out) {
        uint32_t i = 0;
        for (; i < n && pos + i < floor + ramp; ++i) out[i] = sample(b, pos + i, floor, ramp);
        while (i < n) {
            const uint32_t at = static_cast<uint32_t>((pos + i) & (kFrames - 1)), m = std::min(n - i, kFrames - at);
            std::memcpy(out + i, &b[at], m * sizeof(float));
            i += m;
        }
    }
    void mix(int k, int64_t old, uint32_t fade, int64_t floor, uint32_t ramp, float* L, float* R) const {
        for (uint32_t i = 0; i < fade; ++i) {
            const float a = static_cast<float>(i + 1) / static_cast<float>(fade + 1);
            const float l = sample(L_[k], old + i, floor, ramp), r = sample(R_[k], old + i, floor, ramp);
            L[i] = l + a * (L[i] - l);
            R[i] = r + a * (R[i] - r);
        }
    }

    std::array<Ring, kOutputs> L_{}, R_{};
    std::array<std::atomic<int64_t>, kOutputs> floor_{};
    std::array<Rec, kRecs> recs_{};
    std::atomic<uint64_t> head_{ 0 };
    std::atomic<int64_t> done_{ kOrigin }, busy_{ kOrigin };
    int64_t start_ = kOrigin;   // innentől csak az író
    uint32_t n_ = 0, rate_ = 0;
    uint32_t mainDelay_ = 0;    // az 1. kimenet késleltetése az előző ütemben
    bool running_ = false;
};

/** Egy további kimenet olvasója (a stream saját valós idejű szála). */
template <class Bus>
class BusReader {
public:
    struct Result {
        bool audible = false;    // jött jel az íróból (a tartalma lehet csend)
        bool underrun = false;   // szólás közben kimaradás volt
        uint32_t fill = 0;       // olvasható minták az olvasási helytől
    };

    void reset() { *this = BusReader{}; }
    /** Közös ütemezőn fut-e az íróval (az eltolódás állandó). */
    bool synced() const { return synced_; }

    /** @param rate a stream rátája (0: ismeretlen) */
    Result read(const Bus& bus, int k, int64_t cycle, uint32_t n, uint32_t rate, float* L, float* R) {
        const typename Bus::Place p = bus.locate(cycle, prev_);
        prev_ = cycle;
        if (p.matched) unmatched_ = 0;
        else if (unmatched_ <= kGrace) ++unmatched_;
        const bool rateOk = rate == 0 || p.rate == 0 || rate == p.rate;
        const uint32_t fade = busFadeLen(p.rate);
        Result res;
        if (rateOk && p.matched) {
            if (!synced_) fadeIn_ = 0;
            synced_ = true;
            rd_ = -1;
            // D = n; quantumváltás ütemében a régi helyről úsztat át (a fő kimenet ugyanígy)
            const uint32_t x = p.prevN != n ? std::min(fade, p.prevN) : 0u;
            res.audible = bus.fetch(k, p.w - n, p.w - p.prevN, x, n, p.rate, L, R);
            res.fill = static_cast<uint32_t>(std::max<int64_t>(0, bus.written() - (p.w - n)));
        } else if (rateOk && unmatched_ > kGrace && n <= Bus::kFrames / 8) {
            synced_ = false;
            res.audible = readLoose(bus, k, n, p.rate, fade, L, R, res.fill);
        } else {
            rd_ = -1;
            if (!rateOk) heard_ = 0;   // rátaváltás: az egy ütem csend nem alulcsordulás
            std::memset(L, 0, n * sizeof(float));
            std::memset(R, 0, n * sizeof(float));
        }
        if (!res.audible) {
            fadeIn_ = 0;
            if (gap_ <= kGrace) ++gap_;
            return res;
        }
        // Rövid kihagyás szólás közben: alulcsordulás (a szünet vagy a leállás nem az)
        const double cycleNs = 1e9 * n / (p.rate ? p.rate : 48000u);
        res.underrun = gap_ > 0 && gap_ <= kGrace && heard_ > 0 && static_cast<double>(cycle - heard_) < (gap_ + 3) * cycleNs;
        gap_ = 0;
        heard_ = cycle;
        for (uint32_t i = 0; i < n && fadeIn_ < fade; ++i, ++fadeIn_) {
            const float a = static_cast<float>(fadeIn_ + 1) / static_cast<float>(fade + 1);
            L[i] *= a;
            R[i] *= a;
        }
        return res;
    }

private:
    static constexpr uint32_t kGrace = 8;   // ennyi egymás utáni ismeretlen ütem után nincs közös ütemező

    /** Tartalék közös ütemező nélkül: folyamatos olvasás két ütemnyi előtöltéssel. */
    bool readLoose(const Bus& bus, int k, uint32_t n, uint32_t rate, uint32_t fade, float* L, float* R, uint32_t& fill) {
        const int64_t w = bus.written(), target = 2 * static_cast<int64_t>(n);
        int64_t old = 0;
        uint32_t x = 0;
        if (rd_ < 0) {
            if (mark_ < 0) mark_ = w;
            if (w - mark_ >= target) rd_ = w - target;   // csak az azóta érkezett jel számít
        } else if (w - rd_ > 3 * target) {
            old = rd_;
            x = fade;
            rd_ = w - target;
        }
        if (rd_ >= 0 && w - rd_ < n) {
            rd_ = -1;
            mark_ = w;
        }
        if (rd_ < 0) {
            std::memset(L, 0, n * sizeof(float));
            std::memset(R, 0, n * sizeof(float));
            return false;
        }
        mark_ = -1;
        fill = static_cast<uint32_t>(w - rd_);
        const bool ok = bus.fetch(k, rd_, old, x, n, rate, L, R);
        rd_ += n;
        return ok;
    }

    int64_t prev_ = 0, heard_ = 0;      // az előző, illetve az utolsó hallható ütem azonosítója
    int64_t rd_ = -1, mark_ = -1;       // csak a tartalék úton
    uint32_t unmatched_ = 0, gap_ = 0, fadeIn_ = 0;
    bool synced_ = false;
};

} // namespace multiout
} // namespace ee_analyzer
