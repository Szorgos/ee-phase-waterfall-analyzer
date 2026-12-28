#pragma once
/**
 * @file change_view.hpp
 * @brief A Spektrogram „Mit változtat?” képe: mennyivel erősebb vagy gyengébb a hang a feldolgozás után, mint előtte.
 *
 * Három rész:
 * - `ChangeTap`: a valós idejű szál ide másolja a jelet a feldolgozás előtt és után, és blokkonként egy rövid rekordot ír
 *   (hol tart, mekkora most a késés). Kikapcsolva blokkonként egyetlen atomi olvasás.
 * - `ChangeAligner`: a híd szálán a két jelet összeilleszti. Minden minta a saját rekordjának késésével keresi a párját, így a
 *   menet közben változó késés sem tolja el a képet.
 * - `ChangeAnalyzer`: a két jel színképének különbsége dB-ben, a hangerő-eltolás nélkül, és hogy a változás a becslés szerint
 *   mennyire bújik el a zene mögé.
 *
 * A színképek szintjét vonjuk ki, nem a jeleket: a jelek különbsége már fázisforgatásra is nagy lenne.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "masking.hpp"
#include "spectrum.hpp"
#include "tap_ring.hpp"

namespace ee_analyzer {
namespace change {

/** Egy feldolgozott blokk kísérője. */
struct Record {
    uint64_t start = 0;       // az első minta sorszáma (mindkét gyűrűben)
    uint32_t frames = 0;
    uint32_t latency = 0;     // a „után” jel ennyi mintával késik az „előtte” mögött
    uint32_t sampleRate = 0;
    bool settling = false;    // a lánc épp vált (le- vagy felúsztatás): a kép ilyenkor nem érvényes
};

/** Egyíró-egyolvasós sor. Ha betelik, a rekord kimarad; az olvasó a hézagból látja. */
class RecordQueue {
public:
    static constexpr uint32_t kSize = 1024;
    bool push(const Record& r) noexcept {
        const uint32_t w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) >= kSize) return false;
        items_[w & (kSize - 1)] = r;
        w_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(Record& out) noexcept {
        const uint32_t r = r_.load(std::memory_order_relaxed);
        if (r == w_.load(std::memory_order_acquire)) return false;
        out = items_[r & (kSize - 1)];
        r_.store(r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<Record, kSize> items_{};
    std::atomic<uint32_t> w_{0}, r_{0};
};

/** A mérőpár. Nagy objektum (kb. 1 MB): a kupacon legyen. Egy valós idejű író, egy olvasó. */
class ChangeTap {
public:
    using Ring = StereoTapRing<65536>;

    /** Bármely szálról. */
    void enable(bool on) noexcept { on_.store(on, std::memory_order_relaxed); }
    bool enabled() const noexcept { return on_.load(std::memory_order_relaxed); }

    /** Valós idejű szál, a feldolgozás előtt. Ha igaz, a blokk végén az `endRT` is kell, ugyanazzal az `n`-nel. */
    bool beginRT(const float* L, const float* R, size_t n) noexcept {
        if (!enabled() || n == 0) return false;
        pre_.write(L, R, static_cast<uint32_t>(n));
        return true;
    }
    /** Valós idejű szál, a feldolgozás után. */
    void endRT(const float* L, const float* R, size_t n, size_t latency, uint32_t sampleRate, bool settling) noexcept {
        Record r;
        r.start = post_.writePos.load(std::memory_order_relaxed);
        r.frames = static_cast<uint32_t>(n);
        r.latency = static_cast<uint32_t>(latency);
        r.sampleRate = sampleRate;
        r.settling = settling;
        post_.write(L, R, static_cast<uint32_t>(n));
        records_.push(r);
    }

private:
    friend class ChangeAligner;
    Ring pre_, post_;
    RecordQueue records_;
    std::atomic<bool> on_{false};
};

/**
 * A lánc oldala. Kikapcsolva a hangszál blokkonként egyetlen mutatót olvas (null). A mérőpár az első bekapcsoláskor foglalódik,
 * és a lánccal együtt szűnik meg, így a hangszál soha nem láthat felszabadított memóriát.
 */
class ChangeHost {
public:
    /** Be- és kikapcsolás; egy szálról (a hídéról) hívandó, nem valós idejű. */
    ChangeTap& start() {
        if (!tap_) tap_ = std::make_unique<ChangeTap>();
        tap_->enable(true);
        live_.store(tap_.get(), std::memory_order_release);
        return *tap_;
    }
    void stop() noexcept {
        live_.store(nullptr, std::memory_order_relaxed);
        if (tap_) tap_->enable(false);
    }
    /** Valós idejű szál: a mérőpár, vagy null. */
    ChangeTap* rt() const noexcept { return live_.load(std::memory_order_acquire); }

private:
    std::unique_ptr<ChangeTap> tap_;
    std::atomic<ChangeTap*> live_{nullptr};
};

/** Honnan jön most a kép: a szóló lánc, vagy (host = null) az ok, amiért ott nem mérhető. */
struct ChangeSource {
    ChangeHost* host = nullptr;
    const char* state = "off";
};

/** A két jel összeillesztése (a híd szálán). A memóriát a `start` foglalja, a `stop` elengedi. */
class ChangeAligner {
public:
    /** A leghosszabb kiegyenlíthető késés (a lánc összes FIR-je 384 kHz-en is belefér). */
    static constexpr size_t kHistory = size_t{1} << 19;

    void start(ChangeTap& tap) {
        history_.assign(kHistory * 2, 0.0f);
        a_.resize(kPart * 2);
        b_.resize(kPart * 2);
        Record old;
        while (tap.records_.pop(old)) {}   // egy korábbi bekapcsolás maradéka
        known_ = false;
        latency_ = UINT32_MAX;
    }
    void stop() {
        history_ = {};
        a_ = {};
        b_ = {};
    }
    bool running() const { return !history_.empty(); }

    /**
     * Az új minták feldolgozása. `sink(before, after, frames, sampleRate, valid)`: egymáshoz illesztett, interleaved
     * részletek; `valid` hamis, ha a kép ott nem érvényes (váltás, kimaradt adat, vagy még nincs meg a pár).
     */
    template <class Sink>
    void pump(ChangeTap& tap, Sink&& sink) {
        if (!running()) return;
        Record r;
        while (tap.records_.pop(r)) {
            const bool gap = !known_ || r.start != next_ || r.sampleRate != rate_;
            // Késésváltás után a most indult szűrő késleltető vonala még üres, és az átúsztatás is tart: addig nincs pár
            if (gap || r.latency != latency_) first_ = r.start + (gap ? 0 : static_cast<uint64_t>(kSettleSeconds * r.sampleRate));
            const bool jump = gap || r.latency != latency_;
            known_ = true;
            rate_ = r.sampleRate;
            latency_ = r.latency;
            next_ = r.start + r.frames;
            bool lost = false;
            for (uint32_t done = 0; done < r.frames;) {
                const uint32_t n = std::min<uint32_t>(kPart, r.frames - done);
                const uint64_t at = r.start + done;
                if (!copy(tap.pre_, at, n, a_.data()) || !copy(tap.post_, at, n, b_.data())) {
                    lost = true;
                    break;
                }
                for (uint32_t i = 0; i < n; ++i) {
                    const size_t k = static_cast<size_t>((at + i) & (kHistory - 1)) * 2;
                    history_[k] = a_[2 * i];
                    history_[k + 1] = a_[2 * i + 1];
                }
                // Az eredeti jel a saját késésével visszább; ami a puffer elejénél régebbi, annak nincs párja
                const bool fits = r.latency + kPart <= kHistory && at >= first_ + r.latency;
                for (uint32_t i = 0; i < n; ++i) {
                    const size_t k = static_cast<size_t>((at + i - r.latency) & (kHistory - 1)) * 2;
                    a_[2 * i] = fits ? history_[k] : 0.0f;
                    a_[2 * i + 1] = fits ? history_[k + 1] : 0.0f;
                }
                sink(a_.data(), b_.data(), static_cast<size_t>(n), r.sampleRate, fits && !r.settling && !(jump && done == 0));
                done += n;
            }
            if (lost) known_ = false;
        }
    }

private:
    static constexpr uint32_t kPart = 2048;
    static constexpr double kSettleSeconds = 0.05;
    /** Az író legnagyobb blokkja: ennyit írhat felül, mielőtt a számlálóját léptetné. */
    static constexpr uint64_t kInFlight = 8192;

    static bool copy(const ChangeTap::Ring& ring, uint64_t at, uint32_t n, float* out) {
        const auto safe = [&] { return ring.writePos.load(std::memory_order_acquire) + kInFlight <= at + ChangeTap::Ring::kFrames; };
        if (!safe()) return false;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>((at + i) & ChangeTap::Ring::kMask) * 2;
            out[2 * i] = ring.samples[k];
            out[2 * i + 1] = ring.samples[k + 1];
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        return safe();
    }

    std::vector<float> history_, a_, b_;
    uint64_t first_ = 0, next_ = 0;
    uint32_t rate_ = 0, latency_ = UINT32_MAX;
    bool known_ = false;
};

constexpr size_t kBands = 320;
/** Ennél halkabb helyen nem mérünk (dBFS): ott a különbség már az elemzés alsó határán múlna. */
constexpr float kMinLevelDb = -70.0f;
/** Feltevés a csendküszöbhöz: 0 dBFS ekkora hangnyomás. A valódi hangerőt nem ismerjük. */
constexpr double kAssumedSpl = 95.0;

/** Egy képoszlop. */
struct ChangeFrame {
    bool settled = false;                  // hamis: váltás vagy induló adat, a többi mező nem érvényes
    float gainDb = 0.0f;                   // a levont hangerő-eltolás
    std::array<float, kBands> db{};        // különbség az eltolás levonása után; NaN: túl halk a méréshez
    std::array<float, kBands> weight{};    // 0: a zene a becslés szerint elfedi, 1: biztosan több ennél
};

/**
 * Egész arányú mintacsökkentő (interleaved sztereó). Nagy mintavételnél az elemző ablaka rövidebb lenne, és a mélyekben
 * elmosná a különbséget. A két jel ugyanazon a szűrőn megy át, ezért a szűrő saját menete kiesik a különbségből.
 */
class Decimator {
public:
    void setup(size_t factor) {
        factor_ = std::max<size_t>(1, factor);
        const size_t half = 10 * factor_;
        taps_.assign(factor_ > 1 ? 2 * half + 1 : 0, 0.0f);
        const double pi = 3.14159265358979323846;
        double sum = 0.0;
        for (size_t i = 0; i < taps_.size(); ++i) {
            const double x = (static_cast<double>(i) - static_cast<double>(half)) / static_cast<double>(factor_);
            const double h = (i == half ? 1.0 : std::sin(pi * x) / (pi * x)) *
                             (0.54 + 0.46 * std::cos(pi * (static_cast<double>(i) - static_cast<double>(half)) / static_cast<double>(half)));
            taps_[i] = static_cast<float>(h);
            sum += h;
        }
        for (float& t : taps_) t = static_cast<float>(t / sum);
        ring_.assign(taps_.size() * 4, 0.0f);   // kétszeres hossz: az ablak mindig egyben olvasható
        pos_ = phase_ = 0;
    }
    /** `out` végére fűzi a kimenő mintákat. */
    void run(const float* lr, size_t frames, std::vector<float>& out) {
        if (factor_ == 1) {
            out.insert(out.end(), lr, lr + frames * 2);
            return;
        }
        const size_t len = taps_.size();
        for (size_t i = 0; i < frames; ++i) {
            for (size_t c = 0; c < 2; ++c) ring_[2 * pos_ + c] = ring_[2 * (pos_ + len) + c] = lr[2 * i + c];
            pos_ = pos_ + 1 == len ? 0 : pos_ + 1;
            if (++phase_ < factor_) continue;
            phase_ = 0;
            const float* w = ring_.data() + 2 * pos_;
            float l = 0.0f, rr = 0.0f;
            for (size_t k = 0; k < len; ++k) {
                l += taps_[k] * w[2 * k];
                rr += taps_[k] * w[2 * k + 1];
            }
            out.push_back(l);
            out.push_back(rr);
        }
    }

private:
    std::vector<float> taps_, ring_;
    size_t factor_ = 1, pos_ = 0, phase_ = 0;
};

class ChangeAnalyzer {
public:
    ChangeAnalyzer() : before_(4096, kBands), after_(4096, kBands) {
        for (size_t b = 0; b < kBands; ++b) {
            const double z = mask::barkOf(before_.bandCenterHz(b)) * kPerBark;
            cell_[b] = std::min(kCells - 1, static_cast<size_t>(z));
        }
        for (size_t c = 0; c < kCells; ++c) {
            quiet_[c] = 0.0;
            for (size_t i = 0; i < kCells; ++i)
                spread_[c * kCells + i] = mask::spreadGain((static_cast<double>(c) - static_cast<double>(i)) / kPerBark);
        }
        std::array<double, kCells> hz{}, count{};
        for (size_t b = 0; b < kBands; ++b) hz[cell_[b]] += before_.bandCenterHz(b), count[cell_[b]] += 1.0;
        for (size_t c = 0; c < kCells; ++c)
            if (count[c] > 0.0)
                quiet_[c] = std::pow(10.0, std::min(60.0, mask::quietThresholdDb(hz[c] / count[c], kAssumedSpl)) / 10.0);
        reset();
    }

    void reset() {
        validFrames_ = 0;
        gainWeight_ = 0;
        rows_ = 0;
        sinceCompute_ = 0;
    }

    /** Összeillesztett részlet (`ChangeAligner::pump`). */
    void push(const float* before, const float* after, size_t frames, uint32_t sampleRate, bool valid) {
        if (sampleRate != rate_) {
            rate_ = sampleRate;
            factor_ = std::max<size_t>(1, static_cast<size_t>(sampleRate / 44100u));   // 88,2–96: 2, 176,4–192: 4, 352,8–384: 8
            for (Decimator& d : decim_) d.setup(factor_);
            reset();
        }
        if (!valid && validFrames_ != 0) reset();
        SpectrumAnalyzer* const to[2] = { &before_, &after_ };
        const float* const from[2] = { before, after };
        for (size_t i = 0; i < 2; ++i) {
            buf_.clear();
            decim_[i].run(from[i], frames, buf_);
            to[i]->setSampleRate(analysisRate());
            if (!buf_.empty()) to[i]->push(buf_.data(), buf_.size() / 2);
        }
        if (valid) validFrames_ += frames;
        sinceCompute_ += frames;
    }

    /** A legutóbbi ablak képe. Kb. 30-szor hívandó másodpercenként. */
    void compute(ChangeFrame& out) {
        const double sr = rate_ ? rate_ : 48000.0;
        const double seconds = static_cast<double>(validFrames_) / sr;
        // Amíg az elemzés ablaka nem telt meg érvényes mintával, nincs kép; a mélyek hosszabb ablakot kapnak
        const double window = 4096.0 / analysisRate();
        out.settled = seconds >= window;
        if (!out.settled) return;
        const bool lowReady = seconds >= static_cast<double>(SpectrumAnalyzer::kLowFft) / SpectrumAnalyzer::kLowRateHz * 1.1;
        before_.compute(analysisRate(), true);
        after_.compute(analysisRate(), true);

        std::array<double, kBands> pb, pa;
        std::array<float, kBands> diff;
        std::array<float, kBands> seen;
        size_t n = 0;
        for (size_t b = 0; b < kBands; ++b) {
            pb[b] = power(before_, b);
            pa[b] = power(after_, b);
            const double db = 10.0 * std::log10(pb[b]), da = 10.0 * std::log10(pa[b]);
            const double hz = before_.bandCenterHz(b);
            const bool ok = std::max(db, da) > kMinLevelDb && hz < 0.5 * analysisRate() && (lowReady || hz >= SpectrumAnalyzer::kLowBlendHz);
            diff[b] = ok ? static_cast<float>(da - db) : NAN;
            if (ok && hz >= 30.0 && hz <= 16000.0) seen[n++] = diff[b];
        }

        // Hangerő-eltolás: a sávok mediánja, kb. 3 s-os követéssel (az elején sima átlag, hogy azonnal jó legyen)
        if (n >= kMinSeen) {
            const auto mid = seen.begin() + static_cast<std::ptrdiff_t>(n / 2);
            std::nth_element(seen.begin(), mid, seen.begin() + static_cast<std::ptrdiff_t>(n));
            const double dt = static_cast<double>(sinceCompute_) / sr;
            ++gainWeight_;
            const double k = std::max(std::min(1.0, dt / kGainSeconds), 1.0 / static_cast<double>(gainWeight_));
            gain_ = gainWeight_ == 1 ? *mid : gain_ + (*mid - gain_) * k;
        }
        sinceCompute_ = 0;
        if (gainWeight_ == 0) {   // csend: nincs mihez mérni
            out.gainDb = 0.0f;
            out.db.fill(NAN);
            out.weight.fill(0.0f);
            return;
        }

        const double gain = std::pow(10.0, gain_ / 10.0);
        // A mélyek hosszabb ablaka váltás után később telik meg: addig változatlannak számítanak, különben az elfedésen át a
        // szomszédos, már érvényes sávokat színeznék
        if (!lowReady)
            for (size_t b = 0; b < kBands && before_.bandCenterHz(b) < SpectrumAnalyzer::kLowBlendHz; ++b) pa[b] = pb[b] * gain;
        const std::array<double, kCells> eb = excitation(pb, gain), ea = excitation(pa, 1.0);
        std::array<float, kCells> w;
        for (size_t c = 0; c < kCells; ++c) {
            const double d = std::fabs(10.0 * std::log10(ea[c] / eb[c]));
            w[c] = static_cast<float>(std::clamp((d - kHiddenDb) / (kFullDb - kHiddenDb), 0.0, 1.0));
        }

        // Hirtelen hangok szélei ellen: soronként az utolsó öt kép mediánja (30 kép/mp mellett kb. 150 ms)
        const size_t slot = rows_ % kRows;
        ++rows_;
        const size_t have = std::min(rows_, kRows);
        for (size_t b = 0; b < kBands; ++b) {
            dbRows_[slot][b] = diff[b];
            wRows_[slot][b] = std::isnan(diff[b]) ? 0.0f : w[cell_[b]];
            const float d = median(dbRows_, b, have);
            out.db[b] = std::isnan(d) ? d : d - static_cast<float>(gain_);
            out.weight[b] = std::isnan(d) ? 0.0f : median(wRows_, b, have);
        }
        out.gainDb = static_cast<float>(gain_);
    }

private:
    static constexpr size_t kPerBark = 4, kCells = 25 * kPerBark;
    static constexpr size_t kRows = 5, kMinSeen = 16;
    static constexpr double kGainSeconds = 3.0;
    /** Ekkora változásig (dB, elfedéssel) nem látszik, illetve ekkorától teljesen. */
    static constexpr double kHiddenDb = 0.5, kFullDb = 2.0;
    using Rows = std::array<std::array<float, kBands>, kRows>;

    double analysisRate() const { return static_cast<double>(rate_ ? rate_ : 48000u) / static_cast<double>(factor_); }

    /** A két oldal átlagos teljesítménye: így az oldaljel változása is látszik. */
    static double power(const SpectrumAnalyzer& a, size_t b) {
        const auto p = [](float v) { return std::pow(10.0, 9.0 * (static_cast<double>(v) - 1.0)); };   // 0..1 = -90..0 dBFS
        return 0.5 * (p(a.levelsL()[b]) + p(a.levelsR()[b]));
    }

    std::array<double, kCells> excitation(const std::array<double, kBands>& p, double gain) const {
        std::array<double, kCells> in{}, out{};
        for (size_t b = 0; b < kBands; ++b) in[cell_[b]] += p[b] * gain;
        for (size_t c = 0; c < kCells; ++c) {
            double s = quiet_[c] + 1e-12;
            for (size_t i = 0; i < kCells; ++i) s += in[i] * spread_[c * kCells + i];
            out[c] = s;
        }
        return out;
    }

    static float median(const Rows& rows, size_t b, size_t have) {
        std::array<float, kRows> v{};
        size_t n = 0;
        for (size_t i = 0; i < have; ++i)
            if (!std::isnan(rows[i][b])) v[n++] = rows[i][b];
        if (n * 2 <= have) return NAN;   // többnyire túl halk
        for (size_t i = 1; i < n; ++i)
            for (size_t k = i; k > 0 && v[k] < v[k - 1]; --k) std::swap(v[k], v[k - 1]);
        return n % 2 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
    }

    SpectrumAnalyzer before_, after_;
    std::array<Decimator, 2> decim_;
    std::vector<float> buf_;
    size_t factor_ = 1;
    std::array<size_t, kBands> cell_{};
    std::array<double, kCells> quiet_{};
    std::array<double, kCells * kCells> spread_{};
    Rows dbRows_{}, wRows_{};
    uint32_t rate_ = 0;
    uint64_t validFrames_ = 0;
    size_t sinceCompute_ = 0, rows_ = 0;
    uint64_t gainWeight_ = 0;
    double gain_ = 0.0;
};

/** A `spectrum.diff` értéke (egy tizedes; túl halk sáv: null; a fedettség 0–100). */
inline std::string frameJson(const ChangeFrame& f) {
    if (!f.settled) return "{\"of\":\"chain\",\"st\":\"settling\"}";
    const auto tenths = [](std::string& s, float v) {
        const long t = std::lround(v * 10.0f);
        if (t < 0) s += '-';
        s += std::to_string(std::labs(t) / 10) + '.' + static_cast<char>('0' + std::labs(t) % 10);
    };
    std::string s = "{\"of\":\"chain\",\"st\":\"ok\",\"g\":";
    s.reserve(kBands * 9 + 64);
    tenths(s, f.gainDb);
    s += ",\"d\":[";
    for (size_t b = 0; b < kBands; ++b) {
        if (b) s += ',';
        if (std::isnan(f.db[b])) s += "null";
        else tenths(s, f.db[b]);
    }
    s += "],\"w\":[";
    for (size_t b = 0; b < kBands; ++b) {
        if (b) s += ',';
        s += std::to_string(std::lround(f.weight[b] * 100.0f));
    }
    return s + "]}";
}

}  // namespace change
}  // namespace ee_analyzer
