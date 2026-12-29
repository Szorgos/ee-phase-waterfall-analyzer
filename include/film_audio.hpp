#pragma once
/**
 * @file film_audio.hpp
 * @brief A film hangja a beépített lejátszó láncába: a libmpv a kész mintákat egy csőbe írja (ao=pcm), innen egy gyűrűn át
 *        jutnak a hangkimenet szálára. macOS-hez készült: ott a libmpv saját kimenete kikerülné a DSP-t (mac_engine.hpp).
 *        Ez a fájl rendszerfüggetlen; a cső és a szálak: film_audio_pipe.hpp.
 *
 * Két szál használja:
 *  - a betöltő (a cső olvasója) a write()-ot és az arm()-ot hívja; foglalhat;
 *  - a hangszál a render()-t: nincs foglalás, zár, I/O.
 * A vezérlő (hold, finish, kérdések) bármely szál. Az arm() alatt a hangszál nem futhat (a kimenet zárja alatt hívandó).
 *
 * Időzítés. A libmpv a mintát akkor írja a csőbe, amikor a képe szerint szólnia kell, indításkor és tekeréskor pedig egyszerre
 * küld 65536 keretet. Itt az első minta kReserveSec múlva szól meg, utána a gyűrű hossza állandó: a kép ennyivel (és a lánc
 * késésével) később jön (audio-delay). A libmpv a rendszer órájához, a hangeszköz a sajátjához igazodik; a különbséget a
 * betöltő szálán egy finom, változó arányú átalakító egyenlíti ki (FineResampler, legfeljebb ±500 ppm).
 *
 * Hangerő: minden megszólalás 10 ms alatt úszik fel, minden elhallgatás ennyi alatt halkul el. A csőből jövő adat idegen: a
 * nem véges minta nullára cserélődik, a túl nagy levágódik, mert egy ilyen a lánc szűrőit is elrontaná.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "live_upsample_bridge.hpp"   // StereoSpscRing

namespace aq_video {

/**
 * Alig változó arányú mintavétel-átalakító: ablakozott szinusz, 48 együttható, 512 fázis, köztük egyenes átmenettel. 48 kHz-en
 * 18 kHz-ig 0,1 dB-en belül egyenletes (test_video_audio). 1:1 aránynál, amíg nem kellett igazítani, a minták változatlanul
 * mennek át. (A 4 pontos köbös interpoláció számítva 15 kHz-en 2,5 dB-t ingadozna, ahogy a fázis lassan körbefordul.)
 */
class FineResampler {
public:
    FineResampler() : table_((kPhases + 1) * kTaps) {
        const auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= x / (2 * k) * (x / (2 * k)); s += t; } return s; };
        const double pi = 3.14159265358979323846;
        for (size_t p = 0; p <= kPhases; ++p) {
            float* c = &table_[p * kTaps];
            double sum = 0;
            std::vector<double> h(kTaps);
            for (size_t i = 0; i < kTaps; ++i) {   // a kért hely az (kHalf - 1). minta után p / kPhases
                const double x = static_cast<double>(i) - static_cast<double>(kHalf - 1) - static_cast<double>(p) / kPhases, w = x / kHalf;
                h[i] = (std::abs(x) < 1e-12 ? 1.0 : std::sin(pi * x) / (pi * x)) * (std::abs(w) < 1 ? bessel(9.0 * std::sqrt(1 - w * w)) / bessel(9.0) : 0.0);
                if (std::abs(h[i]) < 1e-12) h[i] = 0;
                sum += h[i];
            }
            for (size_t i = 0; i < kTaps; ++i) c[i] = static_cast<float>(h[i] / sum);
        }
        reset();
    }
    void reset() {
        hist_.assign(2 * (kHalf - 1), 0.0f);
        frac_ = 0;
    }
    /** step: ennyi bemeneti keret jut egy kimenetire. A kimenet az out végére kerül; az utolsó kHalf bemeneti keret a következő hívásra marad. */
    void process(const float* in, size_t n, double step, std::vector<float>& out) {
        hist_.insert(hist_.end(), in, in + 2 * n);
        const size_t have = hist_.size() / 2;
        size_t at = 0;
        while (at + kTaps <= have) {
            const double x = frac_ * kPhases;
            const size_t p = std::min(static_cast<size_t>(x), kPhases - 1);
            const float mix = static_cast<float>(x - static_cast<double>(p));
            const float *a = &table_[p * kTaps], *b = a + kTaps, *h = &hist_[2 * at];
            float l = 0, r = 0;
            for (size_t i = 0; i < kTaps; ++i) {
                const float c = a[i] + mix * (b[i] - a[i]);
                l += c * h[2 * i];
                r += c * h[2 * i + 1];
            }
            out.push_back(l);
            out.push_back(r);
            frac_ += step;
            const size_t whole = static_cast<size_t>(frac_);
            at += whole;
            frac_ -= static_cast<double>(whole);
        }
        hist_.erase(hist_.begin(), hist_.begin() + static_cast<std::ptrdiff_t>(2 * std::min(at, have)));
    }

private:
    static constexpr size_t kHalf = 24, kTaps = 2 * kHalf, kPhases = 512;
    std::vector<float> table_, hist_;
    double frac_ = 0;
};

/** Az órajel-eltérés szabályozója: a gyűrű másodpercenkénti átlagos hosszából az átalakítás aránya. */
class DriftControl {
public:
    static constexpr double kMax = 0.0005;        // ±500 ppm: ennyi hangmagasság-eltérés nem hallható
    static constexpr double kSettled = 0.005;     // két egymás utáni átlag eltérése, amikor az induló adag már elfogyott
    static constexpr double kLost = 0.08;         // ennél nagyobb hibát nem simít, hanem újra összehangolást kér
    void reset() { *this = {}; }
    /** avg: a gyűrű átlagos hossza egy másodpercen át (s). */
    void update(double avg) {
        if (!locked_) {
            calm_ = last_ >= 0 && std::abs(avg - last_) < kSettled ? calm_ + 1 : 0;
            if (calm_ >= 2) { ref_ = 0.5 * (avg + last_); locked_ = true; }
            last_ = avg;
            return;
        }
        const double e = avg - ref_;
        lost_ = lost_ || std::abs(e) > kLost;
        const double u = kP * e + sum_;
        if (std::abs(u) < kMax || u * e < 0) sum_ += kI * e;   // a határon nem gyűjt tovább
        ratio_ = std::clamp(u, -kMax, kMax);
    }
    double ratio() const { return ratio_; }       // > 0: a gyűrű túl hosszú, gyorsabban kell fogyasztani
    bool locked() const { return locked_; }
    bool lost() const { return lost_; }

private:
    static constexpr double kP = 1.0 / 20, kI = kP * kP / 4;   // kritikus csillapítás, kb. 20 s-os időállandó
    double ref_ = 0, last_ = -1, sum_ = 0, ratio_ = 0;
    int calm_ = 0;
    bool locked_ = false, lost_ = false;
};

class FilmAudio {
public:
    using Clock = int64_t (*)();
    static int64_t steadyNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    static constexpr double kReserveSec = 0.200;
    static constexpr double kFadeSec = 0.010;
    static constexpr float kMaxSample = 8.0f;     // +18 dBFS: lebegőpontos lekeverés idáig sem ér, hibás adat igen

    explicit FilmAudio(Clock clock = steadyNs) : clock_(clock) {}
    FilmAudio(const FilmAudio&) = delete;
    FilmAudio& operator=(const FilmAudio&) = delete;

    /** Új mintavétel; egyik szál sem futhat. */
    void prepare(uint32_t rate) {
        rate_ = std::max<uint32_t>(8000, rate);
        fade_ = std::max<size_t>(1, static_cast<size_t>(rate_ * kFadeSec));
        ring_.init(std::max<size_t>(4 * rate_, 3 * 65536));   // az induló adag és bőven tartalék
        clean_.resize(2 * kChunk);
        phase_ = kSilent;
        restart();
    }
    uint32_t rate() const { return rate_; }

    // ---------------------------------------------------------------- betöltő szál
    /** n sztereó keret a csőből. Ha épp nem kell hang, eldobja: a cső soha nem telhet meg. */
    void write(const float* lr, size_t n) {
        if (phase_.load(std::memory_order_acquire) != kArmed || n == 0) return;
        float peak = 0;
        while (n > 0) {
            const size_t m = std::min(n, kChunk);
            for (size_t i = 0; i < 2 * m; ++i) {
                const float x = std::isfinite(lr[i]) ? std::clamp(lr[i], -kMaxSample, kMaxSample) : 0.0f;
                clean_[i] = x;
                peak = std::max(peak, std::abs(x));
            }
            out_.clear();
            fine_.process(clean_.data(), m, 1.0 + control_.ratio(), out_);
            pushed_ += static_cast<uint32_t>(out_.size() / 2);
            if (ring_.push(out_.data(), out_.size() / 2) < out_.size() / 2) overflow_.store(true, std::memory_order_release);
            lr += 2 * m;
            n -= m;
        }
        measure();
        if (firstNs_.load(std::memory_order_relaxed) == 0) firstNs_.store(clock_(), std::memory_order_release);
        float was = peak_.load(std::memory_order_relaxed);
        while (peak > was && !peak_.compare_exchange_weak(was, peak, std::memory_order_relaxed)) {}
    }
    /** Üres gyűrű; a következő minta egy új indulás eleje. Alatta a hangszál nem futhat, és a régi adat már kiürült a csőből. */
    void arm() {
        restart();
        phase_.store(kArmed, std::memory_order_release);
    }

    // ---------------------------------------------------------------- vezérlő
    /** Elhallgatás 10 ms alatt; a csőből ezután érkező hang elvész. */
    void hold() {
        int was = kArmed;
        phase_.compare_exchange_strong(was, kFading, std::memory_order_acq_rel);
    }
    /** Már csend megy ki. Ha a hangszál nem fut, a hold() után soha nem lesz igaz: a hívó időkorláttal várjon. */
    bool silent() const { return phase_.load(std::memory_order_acquire) == kSilent; }
    /** A film vége: több hang nem jön, a gyűrűben lévő még kimegy. */
    void finish() { finishing_.store(true, std::memory_order_release); }
    /** A film vége után minden hang kiment (vagy nem is volt). */
    bool drained() const {
        return finishing_.load(std::memory_order_acquire) && (dry_.load(std::memory_order_acquire) || firstNs_.load(std::memory_order_acquire) == 0);
    }
    /** Elfogyott vagy elcsúszott a hang: a filmet a mostani helyéről újra össze kell hangolni. */
    bool lost() const {
        return !finishing_.load(std::memory_order_acquire) &&
               (dry_.load(std::memory_order_acquire) || slipped_.load(std::memory_order_acquire) || overflow_.load(std::memory_order_acquire));
    }
    /** A lánc bemenetének csúcsa az előző kérdés óta (1,0 = teljes kivezérlés). */
    float takePeak() { return peak_.exchange(0.0f, std::memory_order_relaxed); }
    double driftPpm() const { return ppm_.load(std::memory_order_relaxed); }

    // ---------------------------------------------------------------- hangszál
    void render(float* out, size_t n) noexcept {
        const int phase = phase_.load(std::memory_order_acquire);
        const int64_t now = clock_();
        size_t at = 0;
        if (!playing_) {
            const int64_t first = firstNs_.load(std::memory_order_acquire);
            if (phase != kArmed || stopped_ || first == 0 || ring_.available() == 0) return quiet(out, n, phase);
            const double wait = (static_cast<double>(first - now) * 1e-9 + kReserveSec) * rate_;
            if (wait >= static_cast<double>(n)) return quiet(out, n, phase);
            at = wait > 0 ? static_cast<size_t>(wait) : 0;
            std::memset(out, 0, at * 2 * sizeof(float));
            playing_ = true;
            gain_ = 0;
            step_ = 1.0f / static_cast<float>(fade_);
        }
        const size_t avail = ring_.available(), want = n - at;
        // honnan és mikor olvas: a betöltő ebből számolja a gyűrű hosszát, blokkhatártól függetlenül
        if (at == 0) heard_.store(static_cast<uint64_t>(static_cast<uint32_t>(now / 1000)) << 32 | popped_, std::memory_order_release);
        if (step_ >= 0 && (phase == kFading || avail < want + fade_))   // fogy: még addig halkul el, amíg van miből
            step_ = -std::max(gain_, 1e-3f) / static_cast<float>(std::max<size_t>(1, std::min(fade_, avail)));
        float* p = out + 2 * at;
        const size_t got = ring_.pop(p, want);
        popped_ += static_cast<uint32_t>(got);
        std::memset(p + 2 * got, 0, (want - got) * 2 * sizeof(float));
        for (size_t i = 0; i < got && (step_ < 0 || gain_ < 1.0f); ++i) {
            gain_ = std::clamp(gain_ + step_, 0.0f, 1.0f);
            p[2 * i] *= gain_;
            p[2 * i + 1] *= gain_;
        }
        if (step_ < 0 && (gain_ <= 0 || got < want)) {
            playing_ = false;
            stopped_ = true;                      // újra csak az arm() után szólhat
            if (phase == kArmed) dry_.store(true, std::memory_order_release);
            release(phase);
        }
    }

private:
    enum Phase { kSilent, kFading, kArmed };
    static constexpr size_t kChunk = 4096;

    void quiet(float* out, size_t n, int phase) noexcept {
        std::memset(out, 0, n * 2 * sizeof(float));
        release(phase);
    }
    void release(int phase) noexcept {
        if (phase == kFading) phase_.compare_exchange_strong(phase, kSilent, std::memory_order_acq_rel);
    }
    /**
     * A gyűrű hossza folyamatosan mozgó olvasóval számolva: a hangszál blokkokban olvas, a libmpv adagokban ír, és a kettő lassú
     * lüktetését a szabályozó különben órajel-eltérésnek venné. Másodpercenként egy átlag.
     */
    void measure() {
        const uint64_t h = heard_.load(std::memory_order_acquire);
        if (h == 0) return;
        const int64_t now = clock_();
        const double ago = static_cast<int32_t>(static_cast<uint32_t>(now / 1000) - static_cast<uint32_t>(h >> 32)) * 1e-6;
        sum_ += static_cast<int32_t>(pushed_ - static_cast<uint32_t>(h)) / static_cast<double>(rate_) - ago;
        ++count_;
        if (windowNs_ == 0) windowNs_ = now;
        if (now - windowNs_ < 1000000000) return;
        control_.update(sum_ / count_);
        if (control_.lost()) slipped_.store(true, std::memory_order_release);
        ppm_.store(control_.ratio() * 1e6, std::memory_order_relaxed);
        windowNs_ = now;
        sum_ = 0;
        count_ = 0;
    }
    /** Mindkét oldal alapállása; egyik szál sem futhat. */
    void restart() {
        ring_.clear();
        fine_.reset();
        control_.reset();
        firstNs_ = 0;
        heard_ = 0;
        pushed_ = popped_ = 0;
        windowNs_ = 0;
        sum_ = 0;
        count_ = 0;
        finishing_ = dry_ = slipped_ = overflow_ = false;
        peak_ = 0.0f;
        ppm_ = 0.0;
        playing_ = stopped_ = false;
        gain_ = step_ = 0;
    }

    Clock clock_;
    uint32_t rate_ = 48000;
    size_t fade_ = 480;
    ee_analyzer::livebridge::StereoSpscRing ring_{ 1024 };
    std::atomic<int> phase_{ kSilent };
    std::atomic<int64_t> firstNs_{ 0 };           // az első minta érkezése az arm() óta (0: még nem jött)
    std::atomic<uint64_t> heard_{ 0 };            // a legutóbbi blokk kezdete (µs) és az addig kiolvasott keretek, 32–32 biten
    std::atomic<bool> finishing_{ false }, dry_{ false }, slipped_{ false }, overflow_{ false };
    std::atomic<float> peak_{ 0.0f };
    std::atomic<double> ppm_{ 0.0 };
    // a betöltőé
    FineResampler fine_;
    DriftControl control_;
    std::vector<float> clean_, out_;
    uint32_t pushed_ = 0;
    double sum_ = 0;
    int count_ = 0;
    int64_t windowNs_ = 0;
    // a hangszálé
    bool playing_ = false, stopped_ = false;
    float gain_ = 0, step_ = 0;                   // step_ < 0: halkul
    uint32_t popped_ = 0;
};

} // namespace aq_video
