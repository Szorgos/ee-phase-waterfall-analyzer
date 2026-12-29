#!/bin/bash
# A Mac-próbaprogram szintaktikai átnézése Linuxon, helyettesítő fejlécekkel (csonk.h). Kell hozzá: clang, ffmpeg.
# Elírást, típushibát, ARC-hibát és rossz blokkot fog; azt nem, ha egy Apple-függvény másképp viselkedik vagy a valódi fejléc eltér.
cd "$(dirname "$0")" || exit 2
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; hiba=0
for f in Foundation/Foundation.h Cocoa/Cocoa.h WebKit/WebKit.h QuartzCore/QuartzCore.h AudioToolbox/AudioToolbox.h IOSurface/IOSurface.h IOSurface/IOSurfaceObjC.h \
         OpenGL/CGLIOSurface.h OpenGL/OpenGL.h OpenGL/gl3.h mach/mach_time.h; do mkdir -p "$t/$(dirname $f)"; echo "#include \"$PWD/csonk.h\"" > "$t/$f"; done
k="-std=c++20 -x objective-c++ -fobjc-runtime=macosx-12.0 -fobjc-arc -fobjc-weak -fblocks -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-four-char-constants -fsyntax-only -I$t"
for f in szolg app; do if clang++ $k ../app/$f.mm; then echo "OK    $f.mm"; else echo "HIBA  $f.mm"; hiba=1; fi; done
# a képolvasó C++-változata ugyanazt adja-e, mint a mintafilm
cat > "$t/k.cpp" <<'P'
#include <cstdio>
#include <vector>
#include "KOZOS"
int main(int, char** a) { std::vector<uint8_t> b(1280 * 720 * 4); FILE* f = fopen(a[1], "rb"); if (fread(b.data(), 1, b.size(), f) != b.size()) return 2; printf("%d\n", kockaSorszam(b.data(), 1280 * 4, 1280, 720)); }
P
sed -i "s#KOZOS#$PWD/../app/kozos.h#" "$t/k.cpp"
clang++ -std=c++20 "$t/k.cpp" -o "$t/k" && bash ../minta.sh "$t/f.mkv" 30 || exit 2
nez() { ffmpeg -v error -y -i "$t/f.mkv" -vf "select=eq(n\,$1),$2" -frames:v 1 -f rawvideo -pix_fmt bgra "$t/x.raw"; got=$("$t/k" "$t/x.raw"); if [ "$got" = "$3" ]; then echo "OK    $4"; else echo "HIBA  $4: $got"; hiba=1; fi; }
nez 0 null 0 "0. kocka"; nez 777 null 777 "777. kocka"; nez 777 vflip -1 "fejjel lefelé: nem olvasható"; nez 777 hflip -1 "tükrözve: nem olvasható"
nez 777 "colorchannelmixer=rr=0:rb=1:bb=0:br=1" -1 "piros-kék csere: nem olvasható"
exit $hiba
