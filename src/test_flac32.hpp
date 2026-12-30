#pragma once
// Próbafájl a tesztekhez: 32 bites, tömörítetlen („verbatim”) sztereó FLAC bájtjai, legfeljebb 127 blokkal (kb. 11 s 48 kHz-en).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aq_test {

inline std::string flac32(uint32_t rate, const std::vector<int32_t>& x) {
    std::string o = "fLaC";
    constexpr size_t kBlock = 4096;
    const size_t frames = x.size() / 2;
    auto be = [&](uint64_t v, int bytes) { for (int i = bytes - 1; i >= 0; --i) o += static_cast<char>((v >> (8 * i)) & 0xFF); };
    auto crc = [&](size_t from, int bits, uint32_t poly) {
        uint32_t c = 0;
        const uint32_t top = 1u << (bits - 1), mask = (1u << bits) - 1;
        for (size_t i = from; i < o.size(); ++i) {
            c ^= static_cast<uint32_t>(static_cast<uint8_t>(o[i])) << (bits - 8);
            for (int k = 0; k < 8; ++k) c = ((c << 1) ^ (c & top ? poly : 0)) & mask;
        }
        return c;
    };
    be(0x80, 1); be(34, 3); be(kBlock, 2); be(kBlock, 2); be(0, 3); be(0, 3);   // STREAMINFO, az utolsó blokk
    be((static_cast<uint64_t>(rate) << 44) | (1ull << 41) | (31ull << 36) | frames, 8);
    o.append(16, '\0');                                                          // MD5: nincs megadva
    for (size_t at = 0, no = 0; at < frames; at += kBlock, ++no) {
        const size_t n = std::min(kBlock, frames - at), begin = o.size();
        be(0xFFF8, 2); be(0x70, 1); be(0x10, 1);   // blokkméret 16 biten; a mintavétel és a bitmélység a STREAMINFO-ból, 2 csatorna
        be(no, 1); be(n - 1, 2);
        be(crc(begin, 8, 0x07), 1);
        for (size_t ch = 0; ch < 2; ++ch) {
            be(0x02, 1);                           // verbatim alkeret
            for (size_t i = 0; i < n; ++i) be(static_cast<uint32_t>(x[(at + i) * 2 + ch]), 4);
        }
        be(crc(begin, 16, 0x8005), 2);
    }
    return o;
}

} // namespace aq_test