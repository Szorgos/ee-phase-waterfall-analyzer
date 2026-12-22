#pragma once
/**
 * @file eq_double_cascade.hpp
 * @brief Az EQ kétszeres pontosságú biquad-kaszkádja: a két csatorna egy ciklusban, SIMD-regiszterekben.
 *
 * A szűrő minden mintán pontosan ugyanazokat a műveleteket végzi, ugyanabban a sorrendben, mint a szakaszonként soros
 * kaszkád (Path::kSequential):
 *     y = b0·x + d0;   d0 = (b1·x + a1·y) + d1;   d1 = b2·x + a2·y
 * Csak az változik, hogy ezekből egyszerre hány fut párhuzamosan, ezért a kimenet minden úton bitre azonos
 * (test_eq_precision [7], [8]). Ennek feltétele, hogy a fordító a szorzást és az összeadást ne vonja össze (FMA): az
 * eq_double_cascade.cpp -ffp-contract=off kapcsolóval fordul (CMakeLists.txt), az AVX-út pedig FMA nélküli AVX.
 *
 * Utak:
 *  - kSimd2: a két csatorna egy regiszterben (x86-64: SSE2, 64 bites ARM: NEON, máshol két double);
 *  - kSimd4: a két csatorna két egymást követő szakasza egy regiszterben (AVX; futásidőben, ha a processzor tudja);
 *  - kScalar: SIMD-utasítások nélkül, ugyanazzal a csővezetékkel (tartalék);
 *  - kSequential: szakaszonként és csatornánként sorosan (összevetéshez, tesztek).
 *
 * Minden függvény valós idejű szálból hívható: nincs foglalás, zár, naplózás, kivétel.
 */
#include <cstddef>

namespace ee_analyzer::ee::eqdbl {

/** Egy biquad-szakasz az LSP előjelével (a visszacsatolás összeadódik). */
struct Section {
    double b0, b1, b2, a1, a2;
};

/** Egy csatorna: n szakasz, a memóriájuk (d0, d1), a bemenet és a kimenet (out == in megengedett). */
struct Channel {
    const Section* sec;
    double* d0;
    double* d1;
    size_t n;
    const float* in;
    float* out;
};

enum class Path : int { kAuto = 0, kSequential, kScalar, kSimd2, kSimd4 };

constexpr size_t kMaxBlock = 1024;   // egy hívásban legfeljebb ennyi minta

/** Futtatható-e az út ezen a processzoron (és ebben a fordításban). */
bool pathSupported(Path p);
/** A kAuto által választott út. */
Path bestPath();

/**
 * m (legfeljebb kMaxBlock) minta feldolgozása. A két csatorna szakaszszáma eltérhet; r == nullptr: egy csatorna.
 * A végén a szűrők memóriájában az 1e-30 alatti érték nulla lesz (denormalok; az FTZ/DAZ mellett is).
 * @param work legalább 2 · m double munkaterület.
 */
void process(const Channel& l, const Channel* r, double* work, size_t m, Path path = Path::kAuto);

} // namespace ee_analyzer::ee::eqdbl
