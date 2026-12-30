/**
 * @file xaac_frames.cpp
 * @brief A libxaac burka: a könyvtár fejlécei és típusai csak itt látszanak. A menet: típus szerinti memória lekérése és átadása,
 *        a beállítás (AudioSpecificConfig) elküldése, majd csomagonként egy hívás.
 */
#include "xaac_frames.hpp"

#include <algorithm>
#include <cstring>
#include <new>

extern "C" {
#include "ixheaac_type_def.h"
#include "ixheaacd_apicmd_standards.h"
#include "ixheaacd_memory_standards.h"
#include "ixheaacd_aac_config.h"
IA_ERRORCODE ixheaacd_dec_api(pVOID obj, WORD32 cmd, WORD32 idx, pVOID value);
}

namespace ee_analyzer::player {

namespace {

constexpr int kAotEld = 39, kAotUsac = 42;
constexpr uint32_t kDelaySbr = 32, kDelayDualSbr = 63, kDelayStereo = 193;   // delay(): mért értékek
constexpr size_t kMaxAscBytes = 1024;
constexpr size_t kMaxBlockBytes = 32u << 20;    // a könyvtár egy területe sem kérhet ennél többet
constexpr size_t kInputPad = 64;                // nullázott ráhagyás a csomag után (a bitolvasó előre is néz)

struct AscHead {
    int aot = 0;
    uint32_t channelConfig = 0;
    bool ldSbr = false, ldSbrDual = false;   // csak ELD-nél
};

/** Az AudioSpecificConfig eleje: típus, mintavétel, csatornakiosztás. */
bool readHead(const uint8_t* p, size_t n, AscHead& h) noexcept {
    size_t bit = 0;
    bool ok = true;
    auto get = [&](int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i, ++bit) {
            if (bit >= n * 8) { ok = false; return 0u; }
            v = (v << 1) | ((p[bit >> 3] >> (7 - (bit & 7))) & 1u);
        }
        return v;
    };
    h.aot = static_cast<int>(get(5));
    if (h.aot == 31) h.aot = 32 + static_cast<int>(get(6));
    if (get(4) == 15) get(24);
    h.channelConfig = get(4);
    if (!ok) return false;
    if (h.aot == kAotEld) {   // ELDSpecificConfig: kerethossz, három hibatűrési jelző, SBR, SBR-arány
        get(4);
        h.ldSbr = get(1) != 0;
        h.ldSbrDual = h.ldSbr && get(1) != 0;
    }
    return ok;
}

/** Igazított, nullázott memóriaterület; a felszabadítást maga végzi. */
struct Block {
    void* p = nullptr;
    size_t size = 0;
    ~Block() { release(); }
    void release() noexcept {
        if (p) ::operator delete(p, std::align_val_t(64));
        p = nullptr;
        size = 0;
    }
    bool allocate(size_t n) noexcept {
        release();
        if (n == 0 || n > kMaxBlockBytes) return false;
        p = ::operator new(n, std::align_val_t(64), std::nothrow);
        if (!p) return false;
        size = n;
        std::memset(p, 0, n);
        return true;
    }
};

} // namespace

struct XaacFrames::Impl {
    Block api, tables;
    Block mem[4];   // állapot, munkaterület, bemenet, kimenet
    uint8_t* in = nullptr;
    size_t inSize = 0;
    const uint8_t* out = nullptr;
    size_t outSize = 0;
};

XaacFrames::XaacFrames() = default;
XaacFrames::~XaacFrames() = default;

bool XaacFrames::handles(const uint8_t* asc, size_t n) noexcept {
    AscHead h;
    return asc && readHead(asc, n, h) && (h.aot == kAotEld || h.aot == kAotUsac);
}

std::unique_ptr<XaacFrames> XaacFrames::open(const uint8_t* asc, size_t n) noexcept {
    try {
        AscHead h;
        if (!asc || n > kMaxAscBytes || !readHead(asc, n, h)) return nullptr;
        if ((h.aot != kAotEld && h.aot != kAotUsac) || h.channelConfig < 1 || h.channelConfig > 2) return nullptr;
        std::unique_ptr<XaacFrames> x(new XaacFrames());
        x->usac_ = h.aot == kAotUsac;
        x->monoCore_ = h.channelConfig == 1;
        x->delay_ = h.ldSbr ? (h.ldSbrDual ? kDelayDualSbr : kDelaySbr) : 0;
        x->asc_.assign(asc, asc + n);
        x->d_ = std::make_unique<Impl>();
        if (!x->reset()) return nullptr;
        return x;
    } catch (...) {
        return nullptr;
    }
}

bool XaacFrames::call(int cmd, int idx, void* value) noexcept {
    return ixheaacd_dec_api(d_->api.p, cmd, idx, value) == 0;
}

/** Bemenet: a csomag a könyvtár saját pufferébe, nullázott ráhagyással. */
bool XaacFrames::feed(const uint8_t* data, size_t n) noexcept {
    if (!data || n == 0 || n + kInputPad > d_->inSize) return false;
    std::memcpy(d_->in, data, n);
    std::memset(d_->in + n, 0, kInputPad);
    WORD32 bytes = static_cast<WORD32>(n);
    return call(IA_API_CMD_SET_INPUT_BYTES, 0, &bytes);
}

bool XaacFrames::reset() noexcept {
    ready_ = false;
    needStart_ = true;
    Impl& d = *d_;
    UWORD32 size = 0;
    if (ixheaacd_dec_api(nullptr, IA_API_CMD_GET_API_SIZE, 0, &size) != 0) return false;
    if (d.api.p && d.api.size == size) std::memset(d.api.p, 0, size);
    else if (!d.api.allocate(size)) return false;
    if (!call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_API_PRE_CONFIG_PARAMS, nullptr)) return false;

    // Hangerő: a könyvtár ne szabályozzon semmit. A csúcskorlátozó kikapcsolva; a hangerő-kiegyenlítés és a DRC külön rész volna,
    // azt át sem vettük.
    UWORD32 mp4 = 1, off = 1, maxCh = 2, bits = usac_ ? 24 : 16;
    if (!call(IA_API_CMD_SET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_MP4FLAG, &mp4)) return false;
    if (!call(IA_API_CMD_SET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_MAX_CHANNEL, &maxCh)) return false;
    if (!call(IA_API_CMD_SET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_PCM_WDSZ, &bits)) return false;
    if (!call(IA_API_CMD_SET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_PEAK_LIMITER, &off)) return false;

    if (!call(IA_API_CMD_GET_MEMTABS_SIZE, 0, &size)) return false;
    if (d.tables.size != size && !d.tables.allocate(size)) return false;
    if (!call(IA_API_CMD_SET_MEMTABS_PTR, 0, d.tables.p)) return false;
    if (!call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_API_POST_CONFIG_PARAMS, nullptr)) return false;
    for (int i = 0; i < 4; ++i) {
        UWORD32 bytes = 0, type = 0;
        if (!call(IA_API_CMD_GET_MEM_INFO_SIZE, i, &bytes) || !call(IA_API_CMD_GET_MEM_INFO_TYPE, i, &type)) return false;
        const size_t want = size_t(bytes) + (type == IA_MEMTYPE_INPUT ? kInputPad : 0);
        if (d.mem[i].size != want && !d.mem[i].allocate(want)) return false;
        if (!call(IA_API_CMD_SET_MEM_PTR, i, d.mem[i].p)) return false;   // a könyvtár itt nullázza is
        if (type == IA_MEMTYPE_INPUT) { d.in = static_cast<uint8_t*>(d.mem[i].p); d.inSize = want; }
        if (type == IA_MEMTYPE_OUTPUT) { d.out = static_cast<const uint8_t*>(d.mem[i].p); d.outSize = bytes; }
    }
    if (!d.in || !d.out) return false;

    if (!feed(asc_.data(), asc_.size())) return false;
    if (!call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_PROCESS, nullptr)) return false;
    UWORD32 done = 0;
    if (!call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_DONE_QUERY, &done)) return false;
    ready_ = done == 1;   // xHE-AAC: a beállítás után kész; ELD: az első csomag is kell hozzá
    return ready_ || !usac_;
}

bool XaacFrames::startsHere(const uint8_t* au, size_t n) const noexcept {
    return n > 0 && (!usac_ || (au[0] & 0x80u) != 0);
}

bool XaacFrames::decode(const uint8_t* au, size_t n, std::vector<float>& pcm, size_t& frames) noexcept {
    frames = 0;
    skipped_ = needStart_ && !startsHere(au, n);
    if (skipped_) return false;
    bool ok = false;
    try {
        ok = feed(au, n);
        if (ok && !ready_) {
            UWORD32 done = 0;
            ok = call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_PROCESS, nullptr) &&
                 call(IA_API_CMD_INIT, IA_CMD_TYPE_INIT_DONE_QUERY, &done) && done == 1 && feed(au, n);
            ready_ = ok;
        }
        ok = ok && execute(pcm, frames) && lengthFits(n);
    } catch (...) {
        ok = false;
    }
    if (ok) {
        needStart_ = false;
        return true;
    }
    frames = 0;
    reset();   // a félbemaradt állapotból zaj jöhetne
    return false;
}

/**
 * Az ép csomagot a dekóder pontosan végigolvassa. Az AAC-ban nincs ellenőrző összeg, a sérült csomag viszont szinte mindig máshol ér
 * véget, ezért ez a legjobb jelzés: nélküle hangos zaj szólhatna. Csak akkor bízunk benne, ha a fájl első csomagjai mind pontosak.
 */
bool XaacFrames::lengthFits(size_t n) noexcept {
    WORD32 used = 0;
    if (!call(IA_API_CMD_GET_CURIDX_INPUT_BUF, 0, &used)) return false;
    const bool exact = used >= 0 && static_cast<size_t>(used) == n;
    if (exactRun_ >= kTrustExact) return exact;
    exactRun_ = exact && exactRun_ >= 0 ? exactRun_ + 1 : -1;   // -1: ez a fájl ráhagyással ír, a hossz nem árul el semmit
    return true;
}

bool XaacFrames::execute(std::vector<float>& pcm, size_t& frames) {
    if (ixheaacd_dec_api(d_->api.p, IA_API_CMD_EXECUTE, IA_CMD_TYPE_DO_EXECUTE, nullptr) != 0) return false;

    size_t offset = 0, bytes = 0;
    if (usac_) {
        // Az újraindítási csomagban előbb a felvezető keretek hangja áll: azok csak a szűrőket töltik fel, a miénk az utolsó
        WORD32 units = 0;
        if (!call(IA_API_CMD_GET_CONFIG_PARAM, IA_ENHAACPLUS_DEC_CONFIG_GET_NUM_PRE_ROLL_FRAMES, &units)) return false;
        for (WORD32 i = 0; i < units; ++i) {
            WORD32 b = 0;
            if (!call(IA_API_CMD_GET_OUTPUT_BYTES, 0, &b) || b <= 0) return false;
            offset += bytes;
            bytes = static_cast<size_t>(b);
        }
    } else {
        WORD32 b = 0;
        if (!call(IA_API_CMD_GET_OUTPUT_BYTES, 0, &b) || b <= 0) return false;
        bytes = static_cast<size_t>(b);
    }
    UWORD32 ch = 0, rate = 0;
    if (!call(IA_API_CMD_GET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_NUM_CHANNELS, &ch)) return false;
    if (!call(IA_API_CMD_GET_CONFIG_PARAM, IA_XHEAAC_DEC_CONFIG_PARAM_SAMP_FREQ, &rate)) return false;
    if (bytes == 0 || ch < 1 || ch > 2 || rate < 1000 || rate > 192000) return false;
    if (offset > d_->outSize || bytes > d_->outSize - offset) return false;

    const size_t width = usac_ ? 3 : 2;
    const size_t samples = bytes / width;
    if (samples % ch != 0) return false;
    pcm.resize(samples);
    const uint8_t* p = d_->out + offset;
    for (size_t i = 0; i < samples; ++i, p += width) {
        if (width == 3) {
            const int32_t v = static_cast<int32_t>((uint32_t(p[2]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[0]) << 8)) >> 8;
            pcm[i] = static_cast<float>(v) / 8388608.0f;
        } else {
            pcm[i] = static_cast<float>(static_cast<int16_t>(p[0] | (p[1] << 8))) / 32768.0f;
        }
    }
    frames = samples / ch;
    // Egycsatornás ELD-mag két csatornás hanggal: ELDv2, a sztereó képet a könyvtár egy második szűrőkörben állítja elő
    if (!usac_ && monoCore_ && ch == 2 && ch_ == 0) delay_ += kDelayStereo;
    rate_ = rate;
    ch_ = ch;
    return true;
}

} // namespace ee_analyzer::player
