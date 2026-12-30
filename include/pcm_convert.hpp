#pragma once
/**
 * @file pcm_convert.hpp
 * @brief Lebegőpontos minták átalakítása egész PCM-re (kis-endián) a hangkártya formátumára: 16 bit, 24 bit (3 bájt),
 *        24 bit 32 bites keretben (a felső 24 biten), 32 bit. A Windows-lejátszó kizárólagos módja használja
 *        (player_output_wasapi.hpp); rendszerfüggetlen, hogy a tesztek Linuxon is ellenőrizzék.
 *
 * Kerekítés a legközelebbi egészre; a tartományon kívüli érték (a végtelen is) a legnagyobb / legkisebb kódra kerül (1.0 → max), a
 * NaN helyén csend van.
 * A visszatérési érték jelzi, hogy minden minta pontosan a rácsra esett-e (bitpontos átalakítás).
 */
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ee_analyzer::pcm {

/**
 * bits: a minta mérete a pufferben (16, 24 vagy 32); valid: ebből érvényes (16, 24 vagy 32; valid <= bits).
 * false, ha valamelyik minta nem esett pontosan a rácsra (kerekítés vagy vágás történt).
 */
inline bool floatToInt(const float* in, uint8_t* out, size_t samples, int bits, int valid) {
    const double scale = std::ldexp(1.0, valid - 1);
    const long long hi = (1LL << (valid - 1)) - 1, lo = -(1LL << (valid - 1));
    const double top = static_cast<double>(hi), bottom = static_cast<double>(lo);
    bool exact = true;
    for (size_t i = 0; i < samples; ++i) {
        const double v = static_cast<double>(in[i]) * scale;
        // A korlát a kerekítés előtt: a long long-ba nem férő érték és a NaN eredménye gépfüggő (x86-on teljes negatív kivezérlés volt)
        const long long r = v >= top ? hi : v <= bottom ? lo : v == v ? std::llround(v) : 0;
        if (static_cast<double>(r) != v) exact = false;
        if (bits == 32) {
            const int32_t s = static_cast<int32_t>(r * (1LL << (32 - valid)));   // 24 érvényes bit: a felső bitekre
            std::memcpy(out + i * 4, &s, 4);
        } else if (bits == 24) {
            const int32_t s = static_cast<int32_t>(r);
            out[i * 3] = static_cast<uint8_t>(s & 0xFF);
            out[i * 3 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
            out[i * 3 + 2] = static_cast<uint8_t>((s >> 16) & 0xFF);
        } else {
            const int16_t s = static_cast<int16_t>(r);
            std::memcpy(out + i * 2, &s, 2);
        }
    }
    return exact;
}

/** 1.0 = teljes kivezérlés; 32 bites kód kerekítve, a tartományon kívül a szélső kód (nem fordul át), NaN helyén csend. */
inline int32_t toInt32Code(double x) {
    const double v = x * 2147483648.0;
    if (v >= 2147483647.0) return INT32_MAX;
    if (v <= -2147483648.0) return INT32_MIN;
    return v == v ? static_cast<int32_t>(std::llround(v)) : 0;
}

/**
 * Széles forrás (32 bites egész, 64 bites lebegőpontos) mintája a kimenetre: out a lánc kimenete, exact a hozzá tartozó pontos
 * minta (NaN: nincs). A pontos érték csak akkor megy ki, ha a float-ra kerekítve bitre a lánc kimenete, vagyis ha a jelhez semmi nem
 * nyúlt; különben a lánc kimenete szól, mint a széles út nélkül. Ezért a szint a lánc kimenetétől legfeljebb fél float-lépéssel
 * térhet el: ez a hangerő-védelem.
 */
inline double pickExact(float out, double exact) { return static_cast<float>(exact) == out ? exact : static_cast<double>(out); }

/** A pickExact() 32 bites egész kimenetre. false, ha valamelyik minta nem esett pontosan a rácsra, vagy nem a pontos minta ment ki. */
inline bool exactToInt32(const float* out, const double* exact, uint8_t* dst, size_t samples) {
    bool grid = true;
    for (size_t i = 0; i < samples; ++i) {
        const double v = pickExact(out[i], exact[i]);
        const int32_t s = toInt32Code(v);
        if (s != v * 2147483648.0 || (exact[i] == exact[i] && v != exact[i])) grid = false;
        std::memcpy(dst + i * 4, &s, 4);
    }
    return grid;
}

} // namespace ee_analyzer::pcm
