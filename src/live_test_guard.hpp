#pragma once
/**
 * @file live_test_guard.hpp
 * @brief A hangot adó élő tesztek védelme: csak az elszigetelt hangrendszerben (tests/live/*_live.sh) indulnak el.
 *
 * A keret saját PipeWire-t indít null-kimenetekkel, és ezt az AQ_LIVE_ISOLATED=1 jelzi. Nélküle a teszt a gép valódi
 * hangrendszerére csatlakozna, és a mérőjele a felhasználó hangszóróján szólalhatna meg.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>

/** Igaz, ha a keret elindította a saját hangrendszerét; különben kiírja, mivel kell futtatni a tesztet. */
inline bool liveTestIsolated(const char* script) {
    const char* v = std::getenv("AQ_LIVE_ISOLATED");
    if (v && std::strcmp(v, "1") == 0) return true;
    std::fprintf(stderr,
                 "KIHAGYVA: ez a teszt mérőjelet játszik le, ezért csak az elszigetelt hangrendszerben futhat; hang nem szólt.\n"
                 "Futtatás: %s <build-mappa>\n", script);
    return false;
}
/** Kilépési kód a keret nélküli indításnál: nem siker (0) és nem tesztbukás (1). */
inline constexpr int kLiveTestNotIsolated = 2;
