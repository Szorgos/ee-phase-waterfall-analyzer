#pragma once
/**
 * A Mac-videó próbaprogramja: a főprogram és a videófolyamat közös felülete.
 *
 * A libmpv csak a videófolyamatba (XPC-szolgáltatás) töltődik be. A kép közös képpufferben (IOSurface) jön át, a hang egy
 * csövön.
 */
#include <cmath>
#include <cstdint>

#ifdef __OBJC__
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceObjC.h>

#define AQ_SZOLG_NEV @"io.github.szorgos.AqVideoProba.szolg"

/** Főprogram → videófolyamat */
@protocol AqSzolg
/** mod: "gl" vagy "sw" (processzoros rajzolás). A válasz kulcsai: ok, hiba, valtozat, rajzolo. */
- (void)kezdd:(NSString*)konyvtar film:(NSString*)film cso:(NSString*)cso mod:(NSString*)mod keses:(double)mp valasz:(void (^)(NSDictionary* adat))valasz;
- (void)meret:(int)szeles magas:(int)magas;
- (void)allj:(void (^)(void))valasz;
- (void)elsz:(void (^)(int pid))valasz;
@end

/** Videófolyamat → főprogram */
@protocol AqGazda
- (void)kocka:(IOSurface*)kep;
- (void)adat:(NSDictionary*)adat;
@end

#endif

/** A mintafilm (minta.sh) sorszáma egy BGRA-képből; -1: nem olvasható, vagy fordított, tükrözött, felcserélt színű a kép. */
inline int kockaSorszam(const uint8_t* px, size_t lepes, int w, int h) {
    const auto cella = [&](int i, int y, int c) {
        int s = 0;
        for (int dx = -15; dx <= 15; dx += 15)
            for (int dy = -15; dy <= 15; dy += 15) {
                const int x = static_cast<int>(static_cast<double>(i * 80 + 40 + dx) * w / 1280), sor = static_cast<int>(static_cast<double>(y + dy) * h / 720);
                s += px[static_cast<size_t>(sor) * lepes + static_cast<size_t>(x) * 4 + static_cast<size_t>(c)];
            }
        return s / 9;
    };
    if (w < 160 || h < 90) return -1;
    const auto vil = [&](int i, int y) { return cella(i, y, 0) + cella(i, y, 1) + cella(i, y, 2) > 3 * 127; };
    int n = 0, db = 0;
    for (int i = 0; i < 14; ++i) {
        const bool b = vil(i, 160);
        if (b == vil(i, 250)) return -1;
        if (i == 0 && !b) return -1;
        if (i == 13 && b) return -1;
        if (i >= 1 && i <= 11 && b) { n |= 1 << (i - 1); ++db; }
        if (i == 12 && b != (db % 2 == 1)) return -1;
    }
    const bool piros = cella(14, 160, 2) > cella(14, 160, 0) + 80, kek = cella(15, 160, 0) > cella(15, 160, 2) + 80;
    return piros && kek ? n : -1;
}
