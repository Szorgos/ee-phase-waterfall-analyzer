#pragma once
/**
 * @file ir_data.hpp
 * @brief Konvolver impulzusválasz tároló + segédfüggvények (előnézet, bináris üzenet formátum).
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ee_analyzer {

struct IrData {
    uint32_t sampleRate = 0;
    std::string name;
    std::vector<float> left;   // mono IR esetén csak ez (LL sztereónál)
    std::vector<float> right;  // üres = mono (RR sztereónál)
    std::vector<float> lr;     // true stereo: bal bemenet -> jobb kimenet áthallás
    std::vector<float> rl;     // true stereo: jobb bemenet -> bal kimenet áthallás

    bool empty() const { return left.empty(); }
    bool isTrueStereo() const { return !lr.empty() && !rl.empty() && lr.size() == left.size() && rl.size() == left.size(); }
    uint32_t channels() const { return left.empty() ? 0u : (isTrueStereo() ? 4u : (right.empty() ? 1u : 2u)); }
    size_t frames() const { return left.size(); }
    /** A fő csúcs ideje másodpercben (a bal és a jobb csatorna közül a nagyobb csúcsé); üres IR-nél 0. */
    double mainDelaySeconds() const {
        float peak = 0.0f;
        size_t at = 0;
        for (const auto* ch : { &left, &right }) {
            for (size_t i = 0; i < ch->size(); ++i) {
                if (const float a = std::fabs((*ch)[i]); a > peak) { peak = a; at = i; }
            }
        }
        return sampleRate > 0 ? static_cast<double>(at) / sampleRate : 0.0;
    }

    /**
     * Interleaved lebegőpontos mintákból IrData felépítése.
     * Elfogadott csatornaszám: 1 (mono), 2 (sztereó) vagy 4 (true stereo). A 3 és az 5+ csatornás bemenet üres IR-t
     * ad (elutasítás), mert ezeknél nem tudható, melyik csatorna melyik szűrő.
     * A 4 csatornás true-stereo IR-formátum csatornasorrendje: 1=LL (bal→bal), 2=LR (bal→jobb), 3=RL (jobb→bal),
     * 4=RR (jobb→jobb). Ez a 4 csatornás true-stereo IR-fájlok szokásos sorrendje.
     */
    static IrData fromInterleaved(const float* data, uint32_t frames, uint32_t channels, uint32_t sr, std::string nm) {
        IrData ir;
        ir.sampleRate = sr;
        ir.name = std::move(nm);
        if (!data || frames == 0 || (channels != 1 && channels != 2 && channels != 4)) return ir;
        ir.left.resize(frames);
        if (channels == 4) {
            ir.right.resize(frames);
            ir.lr.resize(frames);
            ir.rl.resize(frames);
            for (uint32_t i = 0; i < frames; ++i) {
                ir.left[i]  = data[static_cast<size_t>(i) * 4u];
                ir.lr[i]    = data[static_cast<size_t>(i) * 4u + 1u];
                ir.rl[i]    = data[static_cast<size_t>(i) * 4u + 2u];
                ir.right[i] = data[static_cast<size_t>(i) * 4u + 3u];
            }
        } else if (channels == 2) {
            ir.right.resize(frames);
            for (uint32_t i = 0; i < frames; ++i) {
                ir.left[i]  = data[static_cast<size_t>(i) * 2u];
                ir.right[i] = data[static_cast<size_t>(i) * 2u + 1u];
            }
        } else {
            for (uint32_t i = 0; i < frames; ++i) ir.left[i] = data[i];
        }
        return ir;
    }

    static IrData fromMonoPair(const IrData& monoL, const IrData& monoR, std::string nm) {
        IrData ir;
        ir.sampleRate = monoL.sampleRate ? monoL.sampleRate : monoR.sampleRate;
        ir.name = std::move(nm);
        const size_t n = std::max(monoL.frames(), monoR.frames());
        if (n == 0) return ir;
        ir.left.assign(n, 0.0f);
        ir.right.assign(n, 0.0f);
        if (!monoL.left.empty()) std::copy(monoL.left.begin(), monoL.left.end(), ir.left.begin());
        if (!monoR.left.empty()) std::copy(monoR.left.begin(), monoR.left.end(), ir.right.begin());
        return ir;
    }

    /** Burkológörbe-előnézet (abszolút csúcs dB-ben, -60..0 -> 0..1) a GUI-nak. */
    std::vector<float> preview(size_t points = 400) const {
        std::vector<float> out;
        if (empty()) return out;
        const size_t n = frames();
        points = std::min(points, n);
        out.resize(points, 0.0f);
        const bool ts = isTrueStereo();
        float peak = 1e-9f;
        for (size_t i = 0; i < n; ++i) {
            peak = std::max(peak, std::abs(left[i]));
            if (!right.empty()) peak = std::max(peak, std::abs(right[i]));
            if (ts) {
                peak = std::max(peak, std::abs(lr[i]));
                peak = std::max(peak, std::abs(rl[i]));
            }
        }
        for (size_t p = 0; p < points; ++p) {
            const size_t a = p * n / points, b = std::max(a + 1, (p + 1) * n / points);
            float m = 0.0f;
            for (size_t i = a; i < b && i < n; ++i) {
                m = std::max(m, std::abs(left[i]));
                if (!right.empty()) m = std::max(m, std::abs(right[i]));
                if (ts) {
                    m = std::max(m, std::abs(lr[i]));
                    m = std::max(m, std::abs(rl[i]));
                }
            }
            const float db = 20.0f * std::log10(std::max(m / peak, 1e-6f));
            out[p] = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        }
        return out;
    }
};

/**
 * Bináris WebSocket üzenet a GUI-tól (kis-endián):
 *   "AEIR" | u32 verzió(1) | u32 sr | u32 csatornák (1, 2 vagy 4: LL, LR, RL, RR) | u32 frame-ek | u32 névhossz | név (UTF-8) | float32 interleaved minták
 */
inline bool parseIrMessage(const std::string& msg, IrData& out, uint32_t maxFrames) {
    auto rd = [&](size_t off) {
        uint32_t v;
        std::memcpy(&v, msg.data() + off, 4);
        return v;
    };
    if (msg.size() < 24 || std::memcmp(msg.data(), "AEIR", 4) != 0 || rd(4) != 1) return false;
    const uint32_t sr = rd(8), ch = rd(12), frames = rd(16), nameLen = rd(20);
    // Csak 1 (mono), 2 (sztereó) vagy 4 (true stereo: LL, LR, RL, RR) csatorna fogadható el; 3 és 5+ elutasítva
    if (sr < 8000 || sr > 768000 || (ch != 1u && ch != 2u && ch != 4u) || frames == 0 || nameLen > 1024) return false;
    const size_t dataOff = 24 + nameLen;
    if (msg.size() < dataOff + static_cast<size_t>(frames) * ch * 4) return false;
    const uint32_t useFrames = std::min(frames, maxFrames);
    std::vector<float> inter(static_cast<size_t>(useFrames) * ch);
    std::memcpy(inter.data(), msg.data() + dataOff, inter.size() * 4);
    out = IrData::fromInterleaved(inter.data(), useFrames, ch, sr, msg.substr(24, nameLen));
    // Hibás (NaN/Inf) minták kiszűrése minden csatornán
    for (auto* v : { &out.left, &out.right, &out.lr, &out.rl })
        for (float& x : *v) if (!std::isfinite(x)) x = 0.0f;
    return true;
}

// ---------------------------------------------------------------- IR-tár (IR-profilok)

/** IR-tár azonosító: 1–32 karakter, csak 0-9 és a-z (fájlnévként is biztonságos). */
inline bool isValidIrId(const std::string& id) {
    return !id.empty() && id.size() <= 32 &&
           std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); });
}

constexpr uint32_t kIrFileMagicAirf = 0x46524941; // 'AIRF' – az ir.bin formátuma (Linux, macOS, Windows)

/** Az ir.bin formátuma bájtokként: 'AIRF' | 1 | sr | csatornák (1/2/4) | frame-ek | névhossz | név | bal [| jobb [| lr | rl]]. */
inline std::string encodeIrFile(const IrData& ir) {
    if (ir.empty()) return {};
    const uint32_t ch = ir.channels();
    const uint32_t hdr[6] = { kIrFileMagicAirf, 1u, ir.sampleRate, ch, static_cast<uint32_t>(ir.frames()),
                              static_cast<uint32_t>(ir.name.size()) };
    std::string b(sizeof(hdr) + ir.name.size() + ir.frames() * 4u * ch, '\0');
    char* p = b.data();
    std::memcpy(p, hdr, sizeof(hdr)); p += sizeof(hdr);
    std::memcpy(p, ir.name.data(), ir.name.size()); p += ir.name.size();
    std::memcpy(p, ir.left.data(), ir.frames() * 4u); p += ir.frames() * 4u;
    if (ch >= 2u && !ir.right.empty()) {
        std::memcpy(p, ir.right.data(), ir.frames() * 4u); p += ir.frames() * 4u;
    }
    if (ch == 4u && ir.isTrueStereo()) {
        std::memcpy(p, ir.lr.data(), ir.frames() * 4u); p += ir.frames() * 4u;
        std::memcpy(p, ir.rl.data(), ir.frames() * 4u);
    }
    return b;
}

inline bool decodeIrFile(const std::string& b, IrData& out, uint32_t maxFrames) {
    uint32_t hdr[6] = {};
    if (b.size() < sizeof(hdr)) return false;
    std::memcpy(hdr, b.data(), sizeof(hdr));
    if (hdr[0] != kIrFileMagicAirf || hdr[1] != 1u || (hdr[3] != 1u && hdr[3] != 2u && hdr[3] != 4u) || hdr[4] == 0 ||
        hdr[4] > maxFrames || hdr[5] >= 4096 || hdr[2] < 8000 || hdr[2] > 768000)
        return false;
    const size_t frames = hdr[4], need = sizeof(hdr) + hdr[5] + frames * 4u * hdr[3];
    if (b.size() < need) return false;
    IrData ir;
    ir.sampleRate = hdr[2];
    const char* p = b.data() + sizeof(hdr);
    ir.name.assign(p, hdr[5]); p += hdr[5];
    ir.left.resize(frames);
    std::memcpy(ir.left.data(), p, frames * 4u); p += frames * 4u;
    if (hdr[3] >= 2u) {
        ir.right.resize(frames);
        std::memcpy(ir.right.data(), p, frames * 4u); p += frames * 4u;
    }
    if (hdr[3] == 4u) {
        ir.lr.resize(frames);
        ir.rl.resize(frames);
        std::memcpy(ir.lr.data(), p, frames * 4u); p += frames * 4u;
        std::memcpy(ir.rl.data(), p, frames * 4u);
    }
    for (auto* v : { &ir.left, &ir.right, &ir.lr, &ir.rl })
        for (float& x : *v) if (!std::isfinite(x)) x = 0.0f;
    out = std::move(ir);
    return true;
}

/**
 * "AEIR" üzenet összeállítása (a parseIrMessage tükre; a motor → felület irányban a mért IR letöltéséhez).
 * Mono és sztereó IR-t ír (a true stereo áthallás-csatornákat nem).
 */
inline std::string encodeIrMessage(const IrData& ir) {
    if (ir.empty()) return {};
    const uint32_t ch = ir.right.empty() ? 1u : 2u;
    const uint32_t frames = static_cast<uint32_t>(ir.frames());
    const uint32_t hdr[6] = { 0, 1u, ir.sampleRate, ch, frames, static_cast<uint32_t>(ir.name.size()) };
    std::string b(sizeof(hdr) + ir.name.size() + static_cast<size_t>(frames) * ch * 4u, '\0');
    char* p = b.data();
    std::memcpy(p, hdr, sizeof(hdr));
    std::memcpy(p, "AEIR", 4);
    p += sizeof(hdr);
    std::memcpy(p, ir.name.data(), ir.name.size());
    p += ir.name.size();
    for (uint32_t i = 0; i < frames; ++i) {
        std::memcpy(p, &ir.left[i], 4); p += 4;
        if (ch == 2) { std::memcpy(p, &ir.right[i], 4); p += 4; }
    }
    return b;
}

/**
 * Tartalom-azonosító (16 hex): ugyanaz a két 32 bites keverő hash, mint a felületé (gui5/src/dsp/irBinary.ts,
 * computeIrContentId), így ugyanaz az IR mindkét oldalon ugyanazt az azonosítót kapja.
 */
inline std::string irContentId(const IrData& ir) {
    uint32_t h1 = 0x811c9dc5u, h2 = 0x9e3779b9u;
    auto mix = [&](uint32_t v) {
        h1 ^= v;
        h1 *= 0x01000193u;
        h2 ^= v;
        h2 *= 0x85ebca6bu;
        h2 = (h2 << 13) | (h2 >> 19);
    };
    const std::vector<const std::vector<float>*> chans =
        ir.right.empty() ? std::vector<const std::vector<float>*>{ &ir.left }
                         : std::vector<const std::vector<float>*>{ &ir.left, &ir.right };
    mix(ir.sampleRate);
    mix(static_cast<uint32_t>(chans.size()));
    for (const auto* c : chans) {
        mix(static_cast<uint32_t>(c->size()));
        for (float f : *c) {
            uint32_t u;
            std::memcpy(&u, &f, 4);
            mix(u);
        }
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%08x%08x", h1, h2);
    return buf;
}

/**
 * IR mentése a tárba felülírás nélkül. Az azonosító a tartalom-hash; ha a tárban ilyen azonosítón már MÁS tartalom
 * van, a következő szabad sorszámos azonosító (<id>2, <id>3 …) lesz. Ha bitre ugyanez a fájl már ott van, nem ír
 * (wrote = false). @return a használt azonosító, vagy üres, ha a mentés nem sikerült.
 */
template <class LoadFn, class SaveFn>
inline std::string storeIrUnique(const IrData& ir, LoadFn&& load, SaveFn&& save, bool& wrote) {
    wrote = false;
    const std::string bytes = encodeIrFile(ir);
    if (bytes.empty()) return {};
    const std::string base = irContentId(ir);
    for (int n = 1; n <= 99; ++n) {
        const std::string id = n == 1 ? base : base + std::to_string(n);
        if (!isValidIrId(id)) return {};
        const std::string existing = load(id);
        if (existing.empty()) {
            if (!save(id, bytes)) return {};
            wrote = true;
            return id;
        }
        if (existing == bytes) return id;   // ugyanez már ott van: nem írjuk újra
    }
    return {};
}

/**
 * IR mentése a tárba (bináris WebSocket üzenet a GUI-tól, kis-endián):
 *   "AEIS" | u32 verzió(1) | u32 azonosítóhossz | azonosító | teljes "AEIR" üzenet
 */
inline bool parseIrStoreMessage(const std::string& msg, std::string& id, IrData& out, uint32_t maxFrames) {
    if (msg.size() < 12 || std::memcmp(msg.data(), "AEIS", 4) != 0) return false;
    uint32_t ver, idLen;
    std::memcpy(&ver, msg.data() + 4, 4);
    std::memcpy(&idLen, msg.data() + 8, 4);
    if (ver != 1 || idLen == 0 || idLen > 32 || msg.size() < 12 + static_cast<size_t>(idLen)) return false;
    id = msg.substr(12, idLen);
    return isValidIrId(id) && parseIrMessage(msg.substr(12 + idLen), out, maxFrames);
}

} // namespace ee_analyzer
