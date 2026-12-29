#pragma once
/**
 * @file linux_store.hpp
 * @brief A DSP beállítások és a konvolver IR mentése Linuxon ($XDG_CONFIG_HOME/aqulify vagy ~/.config/aqulify)
 *        és macOS-en (~/Library/Application Support/Aqulify).
 *
 * Fájlformátum azonos a Windowsos változatéval (params.bin: 'AAEP' v3, ir.bin: 'AIRF' v1), így a beállítások
 * a két rendszer között átmásolhatók.
 */
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "ir_data.hpp"
#include "multi_output_config.hpp"
#include "param_block.hpp"
#include "shared_state.hpp"

namespace ee_analyzer::linux_store {

constexpr uint32_t kParamMagic = 0x50454141; // 'AAEP'
constexpr uint32_t kParamVersion = kParamLayoutVersion;
constexpr uint32_t kIrMagic = 0x46524941;    // 'AIRF'

inline std::string configDir(bool create) {
#ifdef __APPLE__
    std::string mac;
    if (const char* h = std::getenv("HOME"); h && *h) mac = std::string(h) + "/Library/Application Support";
    else mac = ".";
    if (create) mkdir(mac.c_str(), 0755);
    mac += "/Aqulify";
    if (create) mkdir(mac.c_str(), 0755);
    return mac;
#else
    std::string dir;
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) dir = x;
    else if (const char* h = std::getenv("HOME"); h && *h) dir = std::string(h) + "/.config";
    else dir = ".";
    if (create) mkdir(dir.c_str(), 0755);
    // Régi név (AetherAudio, 1.4.x-ig): a beállítások, profilok és az IR egyszeri átköltöztetése
    static bool migrated = false;
    if (!migrated) {
        migrated = true;
        const std::string legacy = dir + "/" + "aether" "audio";
        struct stat st{};
        if (stat((dir + "/aqulify").c_str(), &st) != 0 && stat(legacy.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
            std::rename(legacy.c_str(), (dir + "/aqulify").c_str());
    }
    dir += "/aqulify";
    if (create) mkdir(dir.c_str(), 0755);
    return dir;
#endif
}

inline bool writeAtomic(const std::string& path, const std::vector<char>& bytes) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

inline bool saveParams(const ParamData& d) {
    std::vector<char> b(12 + sizeof(ParamData));
    const uint32_t hdr[3] = { kParamMagic, kParamVersion, static_cast<uint32_t>(sizeof(ParamData)) };
    std::memcpy(b.data(), hdr, 12);
    std::memcpy(b.data() + 12, &d, sizeof(ParamData));
    return writeAtomic(configDir(true) + "/params.bin", b);
}

inline bool loadParams(ParamData& out) {
    std::ifstream f(configDir(false) + "/params.bin", std::ios::binary);
    if (!f) return false;
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 12) return false;
    uint32_t hdr[3];
    std::memcpy(hdr, b.data(), 12);
    if (hdr[0] != kParamMagic) return false;
    return loadParamBytes(b.data() + 12, b.size() - 12, hdr[1], hdr[2], out);
}

inline bool saveIrFile(const std::string& file, const IrData& ir) {
    const std::string path = configDir(true) + "/" + file;
    if (ir.empty()) { std::remove(path.c_str()); return true; }
    const uint32_t frames = static_cast<uint32_t>(std::min<size_t>(ir.frames(), kMaxIrFrames));
    const uint32_t ch = ir.channels();
    const uint32_t hdr[6] = { kIrMagic, 1u, ir.sampleRate, ch, frames, static_cast<uint32_t>(ir.name.size()) };
    std::vector<char> b(sizeof(hdr) + ir.name.size() + static_cast<size_t>(frames) * 4u * ch);
    char* p = b.data();
    std::memcpy(p, hdr, sizeof(hdr)); p += sizeof(hdr);
    std::memcpy(p, ir.name.data(), ir.name.size()); p += ir.name.size();
    std::memcpy(p, ir.left.data(), static_cast<size_t>(frames) * 4u); p += static_cast<size_t>(frames) * 4u;
    if (ch >= 2u && !ir.right.empty()) {
        std::memcpy(p, ir.right.data(), static_cast<size_t>(frames) * 4u); p += static_cast<size_t>(frames) * 4u;
    }
    if (ch == 4u && ir.isTrueStereo()) {
        std::memcpy(p, ir.lr.data(), static_cast<size_t>(frames) * 4u); p += static_cast<size_t>(frames) * 4u;
        std::memcpy(p, ir.rl.data(), static_cast<size_t>(frames) * 4u);
    }
    return writeAtomic(path, b);
}

inline bool loadIrFile(const std::string& file, IrData& out) {
    std::ifstream f(configDir(false) + "/" + file, std::ios::binary);
    if (!f) return false;
    uint32_t hdr[6] = {};
    if (!f.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
    if (hdr[0] != kIrMagic || hdr[1] != 1u || (hdr[3] != 1u && hdr[3] != 2u && hdr[3] != 4u) || hdr[4] == 0 ||
        hdr[4] > kMaxIrFrames || hdr[5] >= 4096)
        return false;
    IrData ir;
    ir.sampleRate = hdr[2];
    ir.name.resize(hdr[5]);
    ir.left.resize(hdr[4]);
    if (!f.read(ir.name.data(), hdr[5])) return false;
    if (!f.read(reinterpret_cast<char*>(ir.left.data()), static_cast<std::streamsize>(hdr[4]) * 4)) return false;
    if (hdr[3] >= 2u) {
        ir.right.resize(hdr[4]);
        if (!f.read(reinterpret_cast<char*>(ir.right.data()), static_cast<std::streamsize>(hdr[4]) * 4)) return false;
    }
    if (hdr[3] == 4u) {
        ir.lr.resize(hdr[4]);
        ir.rl.resize(hdr[4]);
        if (!f.read(reinterpret_cast<char*>(ir.lr.data()), static_cast<std::streamsize>(hdr[4]) * 4)) return false;
        if (!f.read(reinterpret_cast<char*>(ir.rl.data()), static_cast<std::streamsize>(hdr[4]) * 4)) return false;
    }
    for (auto* v : { &ir.left, &ir.right, &ir.lr, &ir.rl })
        for (float& x : *v) if (!std::isfinite(x)) x = 0.0f;
    out = std::move(ir);
    return true;
}

inline bool saveIr(const IrData& ir) { return saveIrFile("ir.bin", ir); }
inline bool loadIr(IrData& out) { return loadIrFile("ir.bin", out); }

/**
 * Több kimenet: a beállítás és a 2–4. kimenet lánca (multiout.bin). A fejléc a változatot és a méretet is tartalmazza;
 * a felsorolt régi elrendezések (params v11, v15, v16, v17, v18) átvétellel töltődnek be, más régi fájl nem. A céleszközök nevei a végén.
 */
constexpr uint32_t kMultiMagic = 0x4F4D5141;   // "AQMO"
namespace legacy {
/** A multiout.bin a params v11-gyel (2.0.7): a ParamData a kimeneti fokozat mezői nélkül (azonos igazítás). */
struct OutputConfigV11 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV11];
};
struct MultiConfigV11 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV11, multiout::kMaxOutputs> outputs;
};
/** A 2.5.0-s (v1) multiout.bin: útonkénti EQ nélkül, a ParamData a v15-ös elrendezésben (a v16 mezői nélkül). */
struct OutputConfigV1 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV15];
};
struct MultiConfigV1 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV1, multiout::kMaxOutputs> outputs;
};
/** A v2 multiout.bin a params v15-tel: azonos a mostanival, csak a zónák lánca a v16 mezői (szűrőmódok) nélkül. */
struct OutputConfigV15 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV15];
    multiout::WayEq way;
};
struct MultiConfigV15 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV15, multiout::kMaxOutputs> outputs;
};
/** A v2 multiout.bin a kiadatlan (rövidebb) params v17-tel: a zónák lánca a v16 + a megszűnt „Legjobb minőség” jelző. */
struct OutputConfigV17Pre {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV17Pre];
    multiout::WayEq way;
};
struct MultiConfigV17Pre {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV17Pre, multiout::kMaxOutputs> outputs;
};
/** A v2 multiout.bin a params v16-tal: azonos a mostanival, csak a zónák lánca a v17 hangminőség-mezői nélkül. */
struct OutputConfigV16 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV16];
    multiout::WayEq way;
};
struct MultiConfigV16 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV16, multiout::kMaxOutputs> outputs;
};
/** A v2 multiout.bin a params v17-tel: azonos a mostanival, csak a zónák lánca a v18 fázissimító mezői nélkül. */
struct OutputConfigV17 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV17];
    multiout::WayEq way;
};
struct MultiConfigV17 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV17, multiout::kMaxOutputs> outputs;
};
/** A v2 multiout.bin a params v18-cal: azonos a mostanival, csak a zónák lánca a v19 Felharmonikusok-mezői nélkül. */
struct OutputConfigV18 {
    bool enabled; int32_t band; float gainDb; float delayMs; bool invert;
    alignas(alignof(ParamData)) unsigned char chain[kParamSizeV18];
    multiout::WayEq way;
};
struct MultiConfigV18 {
    bool enabled; multiout::Mode mode; int32_t numOutputs; int32_t numCrossovers;
    std::array<float, multiout::kMaxCrossovers> crossoverHz; int32_t slopeDbPerOct;
    std::array<OutputConfigV18, multiout::kMaxOutputs> outputs;
};
} // namespace legacy
static_assert(sizeof(legacy::MultiConfigV18) ==
                  sizeof(multiout::MultiConfig) - multiout::kMaxOutputs * (sizeof(ParamData) - kParamSizeV18),
              "a params v18-as (v2) multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV17) ==
                  sizeof(multiout::MultiConfig) - multiout::kMaxOutputs * (sizeof(ParamData) - kParamSizeV17),
              "a params v17-es (v2) multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV17) != sizeof(legacy::MultiConfigV17Pre),
              "a v17-es és a kiadatlan v17-es multiout.bin a méretéből különböztethető meg");
static_assert(sizeof(legacy::MultiConfigV11) ==
                  sizeof(legacy::MultiConfigV1) - multiout::kMaxOutputs * (kParamSizeV15 - kParamSizeV11),
              "a v11-es multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV1) ==
                  sizeof(multiout::MultiConfig) -
                      multiout::kMaxOutputs * (sizeof(multiout::WayEq) + sizeof(ParamData) - kParamSizeV15),
              "a 2.5.0-s (v1) multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV15) ==
                  sizeof(multiout::MultiConfig) - multiout::kMaxOutputs * (sizeof(ParamData) - kParamSizeV15),
              "a params v15-ös (v2) multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV16) ==
                  sizeof(multiout::MultiConfig) - multiout::kMaxOutputs * (sizeof(ParamData) - kParamSizeV16),
              "a params v16-os (v2) multiout.bin elrendezése nem egyezik");
static_assert(sizeof(legacy::MultiConfigV17Pre) ==
                  sizeof(multiout::MultiConfig) - multiout::kMaxOutputs * (sizeof(ParamData) - kParamSizeV17Pre),
              "a kiadatlan params v17-es (v2) multiout.bin elrendezése nem egyezik");
inline bool saveMultiOut(const multiout::MultiConfig& c, const std::array<std::string, 3>& targets) {
    const uint32_t hdr[4] = { kMultiMagic, 2u, kParamLayoutVersion, static_cast<uint32_t>(sizeof(multiout::MultiConfig)) };
    std::vector<char> b(sizeof(hdr) + sizeof(multiout::MultiConfig));
    std::memcpy(b.data(), hdr, sizeof(hdr));
    std::memcpy(b.data() + sizeof(hdr), &c, sizeof(multiout::MultiConfig));
    for (const auto& t : targets) {
        const uint32_t n = static_cast<uint32_t>(std::min<size_t>(t.size(), 200));
        const char* np = reinterpret_cast<const char*>(&n);
        b.insert(b.end(), np, np + 4);
        b.insert(b.end(), t.data(), t.data() + n);
    }
    return writeAtomic(configDir(true) + "/multiout.bin", b);
}
inline bool loadMultiOut(multiout::MultiConfig& c, std::array<std::string, 3>& targets) {
    std::ifstream f(configDir(false) + "/multiout.bin", std::ios::binary);
    if (!f) return false;
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t hdr[4] = {};
    if (b.size() < sizeof(hdr)) return false;
    std::memcpy(hdr, b.data(), sizeof(hdr));
    if (hdr[0] != kMultiMagic) return false;
    multiout::MultiConfig tmp;
    size_t pos = sizeof(hdr);
    if (hdr[1] == 2u && hdr[2] == kParamLayoutVersion && hdr[3] == sizeof(multiout::MultiConfig)) {
        if (b.size() < pos + sizeof(multiout::MultiConfig)) return false;
        std::memcpy(static_cast<void*>(&tmp), b.data() + pos, sizeof(multiout::MultiConfig));
        pos += sizeof(multiout::MultiConfig);
    } else if (hdr[1] == 2u && hdr[2] == 18 && hdr[3] == sizeof(legacy::MultiConfigV18)) {
        // a params v18-as v2 fájl: a zónák lánca a Felharmonikusok mezői nélkül (átvétel a loadParamBytes-szal)
        if (b.size() < pos + sizeof(legacy::MultiConfigV18)) return false;
        legacy::MultiConfigV18 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 18, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
            n.way = v.way;
        }
    } else if (hdr[1] == 2u && hdr[2] == 17 && hdr[3] == sizeof(legacy::MultiConfigV17)) {
        // a params v17-es v2 fájl: a zónák lánca a közös fázissimítás mezői nélkül (átvétel a loadParamBytes-szal)
        if (b.size() < pos + sizeof(legacy::MultiConfigV17)) return false;
        legacy::MultiConfigV17 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 17, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
            n.way = v.way;
        }
    } else if (hdr[1] == 2u && hdr[2] == 17 && hdr[3] == sizeof(legacy::MultiConfigV17Pre)) {
        // a kiadatlan (rövidebb) params v17-es v2 fájl: a zónák lánca v16-ként (a loadParamBytes a jelzőt elhagyja)
        if (b.size() < pos + sizeof(legacy::MultiConfigV17Pre)) return false;
        legacy::MultiConfigV17Pre o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 17,
                                static_cast<uint32_t>(sizeof(v.chain)), n.chain))
                n.chain = transparentParams();
            n.way = v.way;
        }
    } else if (hdr[1] == 2u && hdr[2] == 16 && hdr[3] == sizeof(legacy::MultiConfigV16)) {
        // a params v16-os v2 fájl: a zónák lánca a hangminőség-mezők nélkül (átvétel a loadParamBytes-szal)
        if (b.size() < pos + sizeof(legacy::MultiConfigV16)) return false;
        legacy::MultiConfigV16 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 16, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
            n.way = v.way;
        }
    } else if (hdr[1] == 2u && hdr[2] == 15 && hdr[3] == sizeof(legacy::MultiConfigV15)) {
        // a params v15-ös v2 fájl: a zónák lánca a Mono / Mélyvágás szűrőmódja nélkül (átvétel a loadParamBytes-szal)
        if (b.size() < pos + sizeof(legacy::MultiConfigV15)) return false;
        legacy::MultiConfigV15 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 15, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
            n.way = v.way;
        }
    } else if (hdr[1] == 1u && hdr[2] == 15 && hdr[3] == sizeof(legacy::MultiConfigV1)) {
        // a 2.5.0 fájlja (v1, params v15): útonkénti EQ nélküli MultiConfig
        if (b.size() < pos + sizeof(legacy::MultiConfigV1)) return false;
        legacy::MultiConfigV1 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 15, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
            n.way = {};
        }
    } else if (hdr[1] == 1u && hdr[2] == 11 && hdr[3] == sizeof(legacy::MultiConfigV11)) {
        // a 2.0.7 fájlja (params v11): a zónák lánca a kimeneti fokozat nélkül
        if (b.size() < pos + sizeof(legacy::MultiConfigV11)) return false;
        legacy::MultiConfigV11 o;
        std::memcpy(static_cast<void*>(&o), b.data() + pos, sizeof(o));
        pos += sizeof(o);
        tmp.enabled = o.enabled; tmp.mode = o.mode; tmp.numOutputs = o.numOutputs; tmp.numCrossovers = o.numCrossovers;
        tmp.crossoverHz = o.crossoverHz; tmp.slopeDbPerOct = o.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& n = tmp.outputs[k];
            const auto& v = o.outputs[k];
            n.enabled = v.enabled; n.band = v.band; n.gainDb = v.gainDb; n.delayMs = v.delayMs; n.invert = v.invert;
            if (!loadParamBytes(reinterpret_cast<const char*>(v.chain), sizeof(v.chain), 11, sizeof(v.chain), n.chain))
                n.chain = transparentParams();
        }
    } else {
        return false;
    }
    std::array<std::string, 3> t{};
    for (auto& s : t) {
        uint32_t n = 0;
        if (pos + 4 > b.size()) break;
        std::memcpy(&n, b.data() + pos, 4);
        pos += 4;
        if (n > 200 || pos + n > b.size()) return false;
        s.assign(b.data() + pos, n);
        pos += n;
    }
    multiout::sanitize(tmp);
    c = tmp;
    targets = t;
    return true;
}

/** Haladó hangkimenet (audio.json): pufferméret, ébren tartás, mintavétel, újramintavételezés. */
inline bool saveAudioOptions(const std::string& doc) {
    return writeAtomic(configDir(true) + "/audio.json", std::vector<char>(doc.begin(), doc.end()));
}
inline std::string loadAudioOptions() {
    std::ifstream f(configDir(false) + "/audio.json", std::ios::binary);
    if (!f) return {};
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

/** Indításkori visszaállítás beállítása (restore.json, startup_restore.hpp). */
inline bool saveRestorePref(const std::string& doc) {
    return writeAtomic(configDir(true) + "/restore.json", std::vector<char>(doc.begin(), doc.end()));
}
inline std::string loadRestorePref() {
    std::ifstream f(configDir(false) + "/restore.json", std::ios::binary);
    if (!f) return {};
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

/** IR-tár: az IR-profilok impulzusválaszai (~/.config/aqulify/irs/<azonosító>.bin, az ir.bin formátumában). */
inline std::string libraryIrPath(const std::string& id, bool create) {
    std::string dir = configDir(create) + "/irs";
    if (create) mkdir(dir.c_str(), 0755);
    return dir + "/" + id + ".bin";
}

inline bool saveLibraryIr(const std::string& id, const std::string& bytes) {
    if (!isValidIrId(id) || bytes.empty()) return false;
    return writeAtomic(libraryIrPath(id, true), std::vector<char>(bytes.begin(), bytes.end()));
}

inline std::string loadLibraryIr(const std::string& id) {
    if (!isValidIrId(id)) return "";
    std::ifstream f(libraryIrPath(id, false), std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

inline bool removeLibraryIr(const std::string& id) {
    return isValidIrId(id) && std::remove(libraryIrPath(id, false).c_str()) == 0;
}

/** EQ profilok: a felület JSON dokumentuma (~/.config/aqulify/presets.json). */
inline bool savePresets(const std::string& doc) {
    return writeAtomic(configDir(true) + "/presets.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadPresets() {
    std::ifstream f(configDir(false) + "/presets.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A zenetár mappái (2.x): {"roots":[…]} a library.json-ban. */
inline bool saveLibrary(const std::string& doc) {
    return writeAtomic(configDir(true) + "/library.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadLibrary() {
    std::ifstream f(configDir(false) + "/library.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A zenetár gyorsítótára (2.x): a lemezbejárás eredménye a library-cache.json-ban. */
inline std::string loadLibraryCache() {
    std::ifstream f(configDir(false) + "/library-cache.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

inline bool saveLibraryCache(const std::string& doc) {
    return writeAtomic(configDir(true) + "/library-cache.json", std::vector<char>(doc.begin(), doc.end()));
}

/** A lejátszási sor (2.x): a tételek és a sorszám a queue.json-ban. */
inline bool saveQueue(const std::string& doc) {
    return writeAtomic(configDir(true) + "/queue.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadQueue() {
    std::ifstream f(configDir(false) + "/queue.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A megnyitott videók és a folytatásuk helye: a videos.json-ban (útvonalakat tartalmaz, a hibajelentésbe nem kerül). */
inline bool saveVideos(const std::string& doc) {
    return writeAtomic(configDir(true) + "/videos.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadVideos() {
    std::ifstream f(configDir(false) + "/videos.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A lejátszási listák (2.x): a playlists.json-ban. */
inline bool savePlaylists(const std::string& doc) {
    return writeAtomic(configDir(true) + "/playlists.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadPlaylists() {
    std::ifstream f(configDir(false) + "/playlists.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A számok és filmek jelölései: a marks.json-ban. */
inline bool saveMarks(const std::string& doc) {
    return writeAtomic(configDir(true) + "/marks.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadMarks() {
    const std::string path = configDir(false) + "/marks.json";
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > (16u << 20)) return "";   // sérült, óriási fájl ne vigye el a memóriát; Windowson ugyanez a korlát
    std::ifstream f(path, std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** Az internetrádió állomáslistája: a radio.json-ban. */
inline bool saveRadio(const std::string& doc) {
    return writeAtomic(configDir(true) + "/radio.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadRadio() {
    std::ifstream f(configDir(false) + "/radio.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A lejátszási napló (2.x, okos listák): a stats.json-ban. */
inline bool saveStats(const std::string& doc) {
    return writeAtomic(configDir(true) + "/stats.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadStats() {
    std::ifstream f(configDir(false) + "/stats.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A hálózati elérés beállításai és a párosított eszközök (remote.json, csak a felhasználó olvashatja). */
inline bool saveRemote(const std::string& doc) {
    const std::string path = configDir(true) + "/remote.json";
    if (!writeAtomic(path, std::vector<char>(doc.begin(), doc.end()))) return false;
    chmod(path.c_str(), 0600);
    return true;
}

inline std::string loadRemote() {
    std::ifstream f(configDir(false) + "/remote.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** A mentett távoli célgépek (remote-targets.json, 0600 jogosultság). */
inline bool saveRemoteTargets(const std::string& doc) {
    const std::string path = configDir(true) + "/remote-targets.json";
    if (!writeAtomic(path, std::vector<char>(doc.begin(), doc.end()))) return false;
    chmod(path.c_str(), 0600);
    return true;
}

inline std::string loadRemoteTargets() {
    std::ifstream f(configDir(false) + "/remote-targets.json", std::ios::binary);
    if (!f) return "";
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/** Az automatikus profilváltás beállítása (auto-profile.json: be/ki, kategóriák, eszközönkénti profil). */
inline bool saveAutoProfile(const std::string& doc) {
    return writeAtomic(configDir(true) + "/auto-profile.json", std::vector<char>(doc.begin(), doc.end()));
}

inline std::string loadAutoProfile() {
    std::ifstream f(configDir(false) + "/auto-profile.json", std::ios::binary);
    if (!f) return "";
    std::string s(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>{});
    return s.size() > (256u << 10) ? std::string() : s;
}

inline bool saveOutputSink(const std::string& sinkName) {
    const std::string path = configDir(true) + "/output_sink.txt";
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << sinkName << "\n";
    return true;
}

inline std::string loadOutputSink() {
    const std::string path = configDir(false) + "/output_sink.txt";
    std::ifstream f(path);
    if (!f) return "";
    std::string s;
    std::getline(f, s);
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

} // namespace ee_analyzer::linux_store
