#pragma once
/**
 * @file crash_stack.hpp
 * @brief Tartalék verem az összeomlás-kezelőnek (Windows): betelt veremnél is legyen helye a crash.txt megírására.
 *
 * Windowson a kezeletlen kivétel kezelője a hibázó szál saját vermén fut. Betelt veremnél (0xC00000FD) garancia
 * nélkül kb. 6-8 KB marad neki (mérve: Windows 11, 26300, x64); ha a kivétel útjában más is használja a vermet
 * (pl. egy betöltött idegen DLL kezelője), a kezelő is elhasal, és nem marad nyom. A garancia ezt 32 KB-tal növeli.
 *
 * Szálanként egyszer, a szál elején hívandó (az aq::wd::Heartbeat konstruktora hívja); nem foglal memóriát.
 * Linuxon és macOS-en nem csinál semmit: ott a jelzéskezelő saját vermet kap (sigaltstack, crash_handler.hpp).
 */
#ifdef _WIN32
// Saját deklaráció, hogy az őrszemet használó fejlécekbe ne kerüljön be a windows.h
extern "C" __declspec(dllimport) int __stdcall SetThreadStackGuarantee(unsigned long* stackSizeInBytes);
#endif

namespace aq::crash {

constexpr unsigned long kHandlerStackBytes = 32 * 1024;

/** A hívó szál vermének végén ennyi hely marad fenn a kezelőnek. Hamis: a rendszer nem fogadta el (ártalmatlan). */
inline bool reserveHandlerStack() noexcept {
#ifdef _WIN32
    unsigned long size = kHandlerStackBytes;
    return SetThreadStackGuarantee(&size) != 0;
#else
    return true;
#endif
}

} // namespace aq::crash