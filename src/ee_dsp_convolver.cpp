/**
 * @file ee_dsp_convolver.cpp
 * @brief Convolver: zita-convolver (FFTW3) az EasyEffects kernel-előkészítésével és blokkillesztésével.
 *
 * EasyEffects megfelelők:
 *   - ConvolverKernelManager::resampleKernel  -> SpeexDSP, SPEEX_RESAMPLER_QUALITY_DESKTOP, csatornánként;
 *     eltérés az EasyEffects-től: a végén a bemeneti késleltetésnyi nulla kiürítése (a lecsengés vége megmarad)
 *   - ConvolverZita::set_kernel_stereo_width / apply_kernel_autogain / normalizeKernel
 *   - ConvolverZita::init: Convproc::configure(2, 2, méret, blokk, blokk, MAXPART, 0.5), impdata_create(0,0) és (1,1),
 *     start_process(0, SCHED_FIFO), feldolgozás process() hívással (szinkron mód); eltérés: Windowson a segédszálak
 *     prioritása a legnagyobb (convolverBasePriority)
 *   - Convolver::setup / process: blokkméret = a hoszt blokkja, ha kettő hatványa; különben az alatta lévő
 *     kettőhatvány (legalább 64), FIFO-val
 * A zita-convolver forrása az Ardour projekt hordozható (Windows-on is futó) változata (third_party/zita-convolver).
 */
#include "ee_dsp.hpp"
#include "thread_cpu_clock.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

#include <pthread.h>
#include <sched.h>

#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
#define AQ_CONV_WORKER_FTZ 1
#include <xmmintrin.h>
#endif

#include <fftw3.h>
#include <speex/speex_resampler.h>
#include "zita-convolver/zita-convolver.h"

namespace ee_analyzer::ee {

namespace {

/** Az FFTW tervező nem szálbiztos: tervek létrehozása / törlése csak e zár alatt (EasyEffects: util::fftw_lock). */
std::mutex& fftwLock() {
    static std::mutex m;
    return m;
}

/**
 * Zita Convlevel munkaszál-visszahívások (K1): a zita nem olvas órát, az Aqulify itt méri a segédszál
 * CPU-idejét és könyveli a szinthez tartozó atomi számlálóba (0 foglalás, 0 zár, 0 kivétel).
 * Windowson itt áll be a segédszál FTZ | DAZ módja is (a hangszálon már van): enélkül egy nagyon halk, elhaló jelnél a
 * denormális számok egy fél magnyi munkát adnának, most már emelt prioritással (convolverBasePriority). ctx == nullptr:
 * nincs CPU-mérés.
 */
uint64_t zitaWorkerBegin([[maybe_unused]] void* ctx, uint32_t /*level*/) noexcept {
#if defined(AQ_CONV_WORKER_FTZ)
    _mm_setcsr(_mm_getcsr() | 0x8040u);
    if (!ctx) return 0u;
#endif
    if constexpr (load::PlatformThreadCpuClock::kSupported) {
        return load::PlatformThreadCpuClock{}();
    }
    return 0u;
}

void zitaWorkerEnd(void* ctx, uint32_t level, uint64_t startCpuNs) noexcept {
    if constexpr (load::PlatformThreadCpuClock::kSupported) {
        auto* counters = static_cast<load::HelperCpuCounters*>(ctx);
        if (!counters) return;
        const uint64_t now = load::PlatformThreadCpuClock{}();
        counters->addLevelCpuNs(level, load::counterDelta(startCpuNs, now));
    } else {
        (void)ctx;
        (void)level;
        (void)startCpuNs;
    }
}

/** A munkaszál-visszahívások bekötése a start_process() előtt. Windowson CPU-mérés nélkül is kellenek (FTZ | DAZ). */
void setWorkerCallbacks(ArdourZita::Convproc& conv, load::HelperCpuCounters* counters) {
    if (!(load::PlatformThreadCpuClock::kSupported && load::PlatformThreadCpuClock::active())) counters = nullptr;
#if !defined(AQ_CONV_WORKER_FTZ)
    if (!counters) return;
#endif
    conv.set_worker_callbacks(&zitaWorkerBegin, &zitaWorkerEnd, counters);
}

std::vector<float> resampleChannel(const std::vector<float>& in, uint32_t inRate, uint32_t outRate) {
    // EasyEffects Resampler: SPEEX_RESAMPLER_QUALITY_DESKTOP (skip_zeros nélkül, így a 0. mintán lévő
    // impulzus bal oldali pre-ringingje és DC-erősítése megmarad). Eltérés: a fő hívás után a bemeneti
    // késleltetésnyi nulla betáplálásával kiürítjük a végét, és a kimenet ennek kimeneti hosszával nő.
    int err = 0;
    SpeexResamplerState* st = speex_resampler_init(1, inRate, outRate, SPEEX_RESAMPLER_QUALITY_DESKTOP, &err);
    if (!st || err != RESAMPLER_ERR_SUCCESS) {
        if (st) speex_resampler_destroy(st);
        return in;
    }
    const double ratio = static_cast<double>(outRate) / static_cast<double>(inRate);
    const int inLat = std::max(0, speex_resampler_get_input_latency(st));
    const size_t baseExpected = static_cast<size_t>(std::ceil(in.size() * ratio));
    const size_t tailExpected = static_cast<size_t>(std::ceil(static_cast<double>(inLat) * ratio));
    const size_t expected = baseExpected + tailExpected;
    std::vector<float> out(expected, 0.0f);
    size_t inDone = 0;
    size_t totalOut = 0;
    if (inDone < in.size() && totalOut < expected) {
        spx_uint32_t inLen = static_cast<spx_uint32_t>(in.size() - inDone);
        spx_uint32_t outLen = static_cast<spx_uint32_t>(expected - totalOut);
        speex_resampler_process_float(st, 0, in.data() + inDone, &inLen, out.data() + totalOut, &outLen);
        inDone += inLen;
        totalOut += outLen;
    }
    if (inLat > 0 && totalOut < expected) {
        std::vector<float> zeros(static_cast<size_t>(inLat), 0.0f);
        spx_uint32_t padIn = static_cast<spx_uint32_t>(zeros.size());
        spx_uint32_t remOut = static_cast<spx_uint32_t>(expected - totalOut);
        speex_resampler_process_float(st, 0, zeros.data(), &padIn, out.data() + totalOut, &remOut);
        totalOut += remOut;
    }
    out.resize(totalOut);
    speex_resampler_destroy(st);
    return out;
}

/** Ellenőrzi, hogy SCHED_FIFO szál indítható-e (különben a zita szálai nem indulnának el, és a start_process várna). */
int convolverSchedPolicy() {
#if defined(_WIN32)
    return SCHED_OTHER;
#else
    static const int policy = []() {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        sched_param parm{};
        parm.sched_priority = sched_get_priority_min(SCHED_FIFO);
        pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
        pthread_attr_setschedparam(&attr, &parm);
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_t t;
        const int rc = pthread_create(&t, &attr, [](void*) -> void* { return nullptr; }, nullptr);
        pthread_attr_destroy(&attr);
        if (rc == 0) {
            pthread_join(t, nullptr);
            return SCHED_FIFO;
        }
        return SCHED_OTHER;
    }();
    return policy;
#endif
}

/**
 * A zita-szálak alap-prioritása (a start_process első paramétere; a zita szintenként csökkenti, majd a rendszer
 * határai közé vágja). Windowson 0-ból indulva a segédszálak a normálnál is alacsonyabb prioritást kapnának
 * (−1, −2 …), a hangszál viszont korlátlanul bevárja őket: foglalt magoknál akár másodpercekig állna. Az itteni érték
 * után minden szint THREAD_PRIORITY_TIME_CRITICAL. Ha a rendszer ezt nem engedi, a szál akkor is elindul (a
 * winpthreads a beállítás eredményét nem vizsgálja). Más rendszeren 0, mint eddig.
 */
int convolverBasePriority() {
#if defined(_WIN32)
    // Szintenként legfeljebb 2 a csökkenés
    return sched_get_priority_max(SCHED_OTHER) + 2 * ArdourZita::Convproc::MAXLEV;
#else
    return 0;
#endif
}

/** Rögzített kapacitású FIFO (valós idejű szálban nem foglal). */
struct Fifo {
    std::vector<float> buf;
    size_t head = 0, size = 0;
    void init(size_t cap) { buf.assign(cap, 0.0f); head = size = 0; }
    void clear() { head = size = 0; }
    void push(const float* p, size_t n) {
        for (size_t i = 0; i < n && size < buf.size(); ++i) { buf[(head + size) % buf.size()] = p[i]; ++size; }
    }
    void pop(float* p, size_t n) {
        for (size_t i = 0; i < n && size > 0; ++i) { p[i] = buf[head]; head = (head + 1) % buf.size(); --size; }
    }
};

/**
 * A kernel legnagyobb erősítése a frekvenciatartományban (lineáris), kimenetenként a legrosszabb esettel:
 * bal kimenet |LL(f)| + |RL(f)|, jobb kimenet |RR(f)| + |LR(f)| (true stereo nélkül csak |LL| ill. |RR|).
 * Kétszeres nullakitöltés (legalább 16384 pont): sima EQ-görbéknél a mintavételezett spektrum csúcsa pontos.
 */
float maxSpectralGain(const ConvKernel& k) {
    const size_t n = k.left.size();
    if (n == 0) return 0.0f;
    size_t N = 16384;
    while (N < 2 * n) N <<= 1;
    const size_t bins = N / 2 + 1;
    float* in = fftwf_alloc_real(N);
    fftwf_complex* out = fftwf_alloc_complex(bins);
    if (!in || !out) {
        if (in) fftwf_free(in);
        if (out) fftwf_free(out);
        return 0.0f;
    }
    fftwf_plan plan;
    {
        std::lock_guard<std::mutex> lk(fftwLock());
        plan = fftwf_plan_dft_r2c_1d(static_cast<int>(N), in, out, FFTW_ESTIMATE);
    }
    std::vector<float> magL(bins, 0.0f), magR(bins, 0.0f);
    auto accumulate = [&](const std::vector<float>& h, std::vector<float>& mag) {
        std::fill(in, in + N, 0.0f);
        std::copy(h.begin(), h.begin() + static_cast<std::ptrdiff_t>(std::min(h.size(), N)), in);
        fftwf_execute(plan);
        for (size_t b = 0; b < bins; ++b) mag[b] += std::hypot(out[b][0], out[b][1]);
    };
    if (plan) {
        accumulate(k.left, magL);
        accumulate(k.right, magR);
        if (k.isTrueStereo()) {
            accumulate(k.rl, magL);   // jobb bemenet -> bal kimenet
            accumulate(k.lr, magR);   // bal bemenet -> jobb kimenet
        }
    }
    {
        std::lock_guard<std::mutex> lk(fftwLock());
        if (plan) fftwf_destroy_plan(plan);
    }
    fftwf_free(in);
    fftwf_free(out);
    float g = 0.0f;
    for (size_t b = 0; b < bins; ++b) g = std::max({ g, magL[b], magR[b] });
    return g;
}

} // namespace

ConvKernel prepareConvKernel(const std::vector<float>& left, const std::vector<float>& right, uint32_t irRate,
                             uint32_t targetRate, int irWidth, bool autogain,
                             const std::vector<float>& lr, const std::vector<float>& rl) {
    ConvKernel k;
    if (left.empty() || irRate == 0) return k;
    k.rate = irRate;
    k.left = left;
    k.right = right.empty() ? left : right;
    if (k.right.size() != k.left.size()) k.right.resize(k.left.size(), 0.0f);
    if (!lr.empty() && !rl.empty()) {
        k.lr = lr;
        k.rl = rl;
        if (k.lr.size() != k.left.size()) k.lr.resize(k.left.size(), 0.0f);
        if (k.rl.size() != k.left.size()) k.rl.resize(k.left.size(), 0.0f);
    }

    // resampleKernel
    if (targetRate != 0 && k.rate != targetRate) {
        k.left = resampleChannel(k.left, k.rate, targetRate);
        k.right = resampleChannel(k.right, k.rate, targetRate);
        if (k.isTrueStereo()) {
            k.lr = resampleChannel(k.lr, k.rate, targetRate);
            k.rl = resampleChannel(k.rl, k.rate, targetRate);
        }
        k.rate = targetRate;
        size_t n = std::min(k.left.size(), k.right.size());
        if (k.isTrueStereo()) {
            n = std::min(n, std::min(k.lr.size(), k.rl.size()));
            k.lr.resize(n);
            k.rl.resize(n);
        }
        k.left.resize(n);
        k.right.resize(n);
        // A jel-újramintavételező a minták amplitúdóját tartja meg, nem a szűrő erősítését: N-szeres rátán egy
        // impulzusból N minta hosszú csúcs lesz, a DC-erősítés (a minták összege) N-szeresére nő (48 -> 192 kHz:
        // +12 dB). Az IR frekvenciamenete akkor marad azonos, ha a mintákat az arány reciprokával skálázzuk.
        const float scale = static_cast<float>(static_cast<double>(irRate) / static_cast<double>(targetRate));
        for (float& v : k.left) v *= scale;
        for (float& v : k.right) v *= scale;
        if (k.isTrueStereo()) {
            for (float& v : k.lr) v *= scale;
            for (float& v : k.rl) v *= scale;
        }
    }
    if (!k.valid()) return k;

    // set_kernel_stereo_width: normál sztereó esetén
    if (!k.isTrueStereo()) {
        const float w = static_cast<float>(irWidth) / 100.0F;
        const float x = (1.0F - w) / (1.0F + w);
        for (size_t i = 0; i < k.left.size(); i++) {
            const float LL = k.left[i];
            const float RR = k.right[i];
            k.left[i] = LL + (x * RR);
            k.right[i] = RR + (x * LL);
        }
    }

    if (autogain) {
        float peak = 0.0f;
        for (float v : k.left) peak = std::max(peak, std::fabs(v));
        for (float v : k.right) peak = std::max(peak, std::fabs(v));
        if (k.isTrueStereo()) {
            for (float v : k.lr) peak = std::max(peak, std::fabs(v));
            for (float v : k.rl) peak = std::max(peak, std::fabs(v));
        }
        if (peak > 1e-6) {
            for (float& v : k.left) v /= peak;
            for (float& v : k.right) v /= peak;
            if (k.isTrueStereo()) {
                for (float& v : k.lr) v /= peak;
                for (float& v : k.rl) v /= peak;
            }
        }
        float power_LL = 0.0F, power_RR = 0.0F;
        for (size_t i = 0; i < k.left.size(); i++) {
            power_LL += k.left[i] * k.left[i];
            power_RR += k.right[i] * k.right[i];
            if (k.isTrueStereo()) {
                power_LL += k.rl[i] * k.rl[i];
                power_RR += k.lr[i] * k.lr[i];
            }
        }
        const float power = std::max(power_LL, power_RR);
        const float gain = std::min(1.0F, 1.0F / std::sqrt(std::max(1e-12f, power)));
        for (size_t i = 0; i < k.left.size(); i++) {
            k.left[i] *= gain;
            k.right[i] *= gain;
            if (k.isTrueStereo()) {
                k.lr[i] *= gain;
                k.rl[i] *= gain;
            }
        }
        // A fenti csúcs- és energia-normalizálás (EasyEffects) nem zárja ki a 0 dB feletti kiemelést: egy minimum
        // fázisú fejhallgató-korrekció basszusemelése (+5…+10 dB) megmarad, és teljes kivezérlésnél a kimenet vág.
        // Ha a frekvenciamenet bárhol 0 dB fölé emel, az egész kernelt annyival csillapítjuk (hangosabb sosem lesz).
        const float spec = maxSpectralGain(k);
        if (spec > 1.0f) {
            const float g = 1.0f / spec;
            for (float& v : k.left) v *= g;
            for (float& v : k.right) v *= g;
            if (k.isTrueStereo()) {
                for (float& v : k.lr) v *= g;
                for (float& v : k.rl) v *= g;
            }
        }
    }
    return k;
}

struct ZitaInstance::Impl {
    ArdourZita::Convproc* conv = nullptr;
    uint32_t blocksize = 0;
    uint32_t channels = 2;       // initFir: 1 vagy 2
    bool direct = true;          // n_samples_is_power_of_2 (és a blokk egyezik)
    Fifo inL, inR, outL, outR;
    std::vector<float> dataL, dataR;

    ~Impl() { destroy(); }

    void destroy() {
        std::lock_guard<std::mutex> lk(fftwLock());
        if (conv) {
            conv->stop_process();
            while (!conv->check_stop()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            conv->cleanup();
            delete conv;
            conv = nullptr;
        }
    }

    bool zitaProcess(float* L, float* R) {
        if (!conv || conv->state() != ArdourZita::Convproc::ST_PROC) return false;
        std::memcpy(conv->inpdata(0), L, blocksize * sizeof(float));
        if (channels > 1) std::memcpy(conv->inpdata(1), R, blocksize * sizeof(float));
        if (conv->process() != 0 && conv->state() != ArdourZita::Convproc::ST_PROC) return false;
        std::memcpy(L, conv->outdata(0), blocksize * sizeof(float));
        if (channels > 1) std::memcpy(R, conv->outdata(1), blocksize * sizeof(float));
        return true;
    }
};

ZitaInstance::ZitaInstance() : p_(std::make_unique<Impl>()) {}
ZitaInstance::~ZitaInstance() = default;

bool ZitaInstance::init(const ConvKernel& k, uint32_t quantum) {
    if (!k.valid() || quantum == 0) return false;
    quantum_ = quantum;

    // Convolver::setup
    uint32_t blocksize = quantum;
    const bool pow2 = (quantum & (quantum - 1U)) == 0U;
    if (!pow2) {
        while ((blocksize & (blocksize - 1)) != 0 && blocksize > 2) blocksize--;
    }
    blocksize = std::max<uint32_t>(blocksize, 64); // zita does not work with less than 64
    p_->blocksize = blocksize;
    p_->direct = pow2 && blocksize == quantum;
    const size_t cap = 2 * (static_cast<size_t>(quantum) + blocksize) + 16;
    p_->inL.init(cap); p_->inR.init(cap); p_->outL.init(cap); p_->outR.init(cap);
    p_->dataL.assign(blocksize, 0.0f);
    p_->dataR.assign(blocksize, 0.0f);

    // ConvolverZita::init
    std::lock_guard<std::mutex> lk(fftwLock());
    auto* conv = new ArdourZita::Convproc();
    conv->set_options(0);
    setWorkerCallbacks(*conv, helperCpuCounters_);
    const float density = 0.5F;
    const uint32_t size = static_cast<uint32_t>(k.left.size());
    if (conv->configure(2, 2, size, blocksize, blocksize, ArdourZita::Convproc::MAXPART, density) != 0 ||
        conv->impdata_create(0, 0, 1, const_cast<float*>(k.left.data()), 0, static_cast<int>(size)) != 0 ||
        conv->impdata_create(1, 1, 1, const_cast<float*>(k.right.data()), 0, static_cast<int>(size)) != 0) {
        conv->cleanup();
        delete conv;
        return false;
    }
    if (k.isTrueStereo()) {
        if (conv->impdata_create(0, 1, 1, const_cast<float*>(k.lr.data()), 0, static_cast<int>(size)) != 0 ||
            conv->impdata_create(1, 0, 1, const_cast<float*>(k.rl.data()), 0, static_cast<int>(size)) != 0) {
            conv->cleanup();
            delete conv;
            return false;
        }
    }
    if (conv->start_process(convolverBasePriority(), convolverSchedPolicy()) != 0) {
        conv->cleanup();
        delete conv;
        return false;
    }
    p_->conv = conv;
    return true;
}

bool ZitaInstance::initFir(const std::vector<float>& h, uint32_t quantum, uint32_t channels) {
    const bool pow2 = quantum != 0 && (quantum & (quantum - 1U)) == 0U;
    if (h.empty() || !pow2 || quantum < 64 || quantum > 8192 || channels < 1 || channels > 2 || p_->conv) return false;
    quantum_ = quantum;
    p_->blocksize = quantum;
    p_->channels = channels;
    p_->direct = true;
    std::lock_guard<std::mutex> lk(fftwLock());
    auto* conv = new ArdourZita::Convproc();
    conv->set_options(0);
    setWorkerCallbacks(*conv, helperCpuCounters_);
    const uint32_t size = static_cast<uint32_t>(h.size());
    bool ok = conv->configure(channels, channels, size, quantum, quantum, ArdourZita::Convproc::MAXPART, 0.5F) == 0;
    for (uint32_t c = 0; ok && c < channels; ++c)
        ok = conv->impdata_create(c, c, 1, const_cast<float*>(h.data()), 0, static_cast<int>(size)) == 0;
    if (!ok || conv->start_process(convolverBasePriority(), convolverSchedPolicy()) != 0) {
        conv->cleanup();
        delete conv;
        return false;
    }
    p_->conv = conv;
    return true;
}

size_t ZitaInstance::latencyFor(uint32_t quantum) {
    // A init() blokkméret-illesztésével egyezik: a FIFO a kettőhatvány blokkokat dolgozza fel, a maradék késlelteti
    if (quantum == 0 || (quantum & (quantum - 1U)) == 0U) return 0;
    uint32_t blocksize = quantum;
    while ((blocksize & (blocksize - 1)) != 0 && blocksize > 2) blocksize--;
    blocksize = std::max<uint32_t>(blocksize, 64);
    return quantum % blocksize;
}

bool ZitaInstance::process(float* L, float* R, size_t n) {
    if (failed_.load(std::memory_order_relaxed) || n != quantum_) return false;
    auto markFailed = [&]() noexcept {
        // T4: csak az ép -> leállt átmenetenként egyszer nő (valós idejű szál: 0 zár, 0 foglalás)
        if (!failed_.exchange(true, std::memory_order_relaxed) && stopCounter_) {
            stopCounter_->add(1);
        }
    };
    Impl& p = *p_;
    if (p.direct) {
        if (!p.zitaProcess(L, R)) { markFailed(); return false; }
        return true;
    }
    // Nem kettőhatvány blokkméret: FIFO (Convolver::process)
    p.inL.push(L, n);
    p.inR.push(R, n);
    while (p.inL.size >= p.blocksize) {
        p.inL.pop(p.dataL.data(), p.blocksize);
        p.inR.pop(p.dataR.data(), p.blocksize);
        if (!p.zitaProcess(p.dataL.data(), p.dataR.data())) { markFailed(); return false; }
        p.outL.push(p.dataL.data(), p.blocksize);
        p.outR.push(p.dataR.data(), p.blocksize);
    }
    if (p.outL.size >= n) {
        p.outL.pop(L, n);
        p.outR.pop(R, n);
    } else {
        const size_t offset = n - p.outL.size;
        std::fill_n(L, offset, 0.0F);
        std::fill_n(R, offset, 0.0F);
        const size_t have = p.outL.size;
        p.outL.pop(L + offset, have);
        p.outR.pop(R + offset, have);
    }
    return true;
}

void ZitaInstance::reset() {
    p_->inL.clear(); p_->inR.clear(); p_->outL.clear(); p_->outR.clear();
}

} // namespace ee_analyzer::ee
