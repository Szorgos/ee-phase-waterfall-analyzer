#pragma once
/**
 * @file shared_state.hpp
 * @brief Folyamatok közötti közös memória elrendezése:
 *        Aqulify plugin (Equalizer APO alatt az audiodg.exe-ben) <-> Aqulify.exe motor.
 */
#include <atomic>
#include <cstdint>
#include "magic_touch.hpp"
#include "param_block.hpp"
#include "tap_ring.hpp"

namespace ee_analyzer {

constexpr uint32_t kSharedMagic = 0x41455448;   // 'AETH'
constexpr uint32_t kSharedVersion = 23;           // 23: a lánc késése (chainDelayMs)
// Történet (a 16 volt az utolsó kiadott; a 17–19 csak fejlesztési ágakon élt, ezért itt egyesül):
//   17: Mono / Mélyvágás szűrőmód (params v16)
//   18: params v17 (hangminőség: élő korlát, lejátszó-rang, fokozat)
//   19: 4 csatornás true-stereo IR blokk (LL, LR, RL, RR), még params v15-tel
//   20: a 18 és a 19 egyesítése; az elrendezés egyikkel sem egyezik, ezért új szám és új név kell
//   21: params v18 (közös fázissimítás: kFlagPhaseSmooth, psCount, psF0Hz, psQ)
//   22: params v19 (Felharmonikusok: kFlagHarmonics, harm… mezők; Kompresszor: kFlagCompressor, comp… mezők)
//   23: chainDelayMs (a kép és a hang szinkronja a böngészőben)

// A közös memória a ParamData-t tartalmazza: ha az elrendezése változik, a régi plugin és az új motor nem
// használhatja ugyanazt a memóriát. Ezért a paraméterverzió léptetésekor ezt is léptetni kell (a nevével együtt).
static_assert(kParamLayoutVersion == 19,"A ParamData elrendezése változott: léptesd a kSharedVersion-t és a nevet, "
                                         "majd igazítsd ezt az ellenőrzést");

// A plugin (szolgáltatásként futó audiodg) a Global\ névtérben hozza létre;
// ha erre nincs joga (pl. DAW-ban vagy az EQ APO szerkesztőben), a Local\ névtérbe esik vissza.
constexpr const wchar_t* kSharedNameGlobal = L"Global\\AqulifyShared_v23";
constexpr const wchar_t* kSharedNameLocal = L"Local\\AqulifyShared_v23";

using SharedTapRing = StereoTapRing<65536>; // ~1,4 s 48 kHz-en

constexpr uint32_t kMaxIrFrames = 262144;   // ~5,5 s 48 kHz-en
constexpr uint32_t kIrNameLen = 128;

/** Konvolver impulzusválasz (motor -> plugin). Seqlock: páratlan seq = írás folyamatban. */
struct IrBlock {
    std::atomic<uint32_t> seq;
    uint32_t sampleRate;
    uint32_t channels;  // 1, 2 vagy 4 (true stereo: LL, LR, RL, RR)
    uint32_t frames;    // 0 = nincs IR
    char name[kIrNameLen];
    float data[kMaxIrFrames * 4]; // interleaved (2 ch: L, R; 4 ch: LL, LR, RL, RR)
};

struct AetherSharedState {
    uint32_t magic;
    uint32_t version;

    // --- plugin -> motor ---
    std::atomic<uint32_t> sampleRate;
    std::atomic<uint32_t> ownerToken;     // melyik plugin-példány írja a tap-et
    std::atomic<uint64_t> ownerTickMs;    // GetTickCount64 az utolsó íráskor
    std::atomic<uint32_t> activeInstances;
    std::atomic<float> gainReductionDb;
    std::atomic<float> bassHarmonicsDb;   // a Bass Enhancer felharmonikus-szintje (a mérőhöz)
    std::atomic<HarmonicsLive> harmonicsInput;    // a Felharmonikusok végfok-modelljének élő értékei (v22)
    std::array<std::atomic<float>, 12> compressorLive;   // a Kompresszor élő értékei, a CompressorLive mezőinek sorrendjében (v22)
    std::atomic<float> chainDelayMs;      // mennyivel később szól a jel a láncon át (AetherChain::audibleDelayMs; v23)
    magic::DiagBlock magicDiag;           // a Magic Touch mérései (a lehallgatást író példányé)
    SharedTapRing tap;

    // --- motor -> plugin ---
    ParamBlock params;
    IrBlock ir;
};

static_assert(std::atomic<uint64_t>::is_always_lock_free, "lock-free 64 bites atomik kell");
static_assert(std::atomic<float>::is_always_lock_free, "lock-free float atomik kell");

} // namespace ee_analyzer
