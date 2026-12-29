#!/bin/bash
# A próbaprogram fordítása és ad hoc aláírása: epit.sh <kimeneti mappa>
set -eu
itt=$(cd "$(dirname "$0")" && pwd); ki=$1; mkdir -p "$ki"; ki=$(cd "$ki" && pwd)
app="$ki/AqVideoProba.app/Contents"; xpc="$app/XPCServices/io.github.szorgos.AqVideoProba.szolg.xpc/Contents"
rm -rf "$ki/AqVideoProba.app"; mkdir -p "$app/MacOS" "$xpc/MacOS"
kapcsolok="-std=c++20 -fobjc-arc -O2 -g -Wall -mmacosx-version-min=12.0"
fw() { local f; for f in "$@"; do printf -- '-framework %s ' "$f"; done; }
clang++ $kapcsolok "$itt/szolg.mm" -o "$xpc/MacOS/AqVideoSzolg" $(fw Foundation IOSurface OpenGL)
clang++ $kapcsolok "$itt/app.mm" -o "$app/MacOS/AqVideoProba" $(fw Cocoa QuartzCore WebKit AudioToolbox CoreAudio IOSurface)
printf '#include <stdlib.h>\n__attribute__((constructor)) static void f(void) { abort(); }\n' > "$ki/rossz.c"
clang -dynamiclib -mmacosx-version-min=12.0 "$ki/rossz.c" -o "$ki/rossz.dylib"
plist() { # $1: fájl, $2: azonosító, $3: program, $4: fajta, $5: további sorok
  cat > "$1" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>$2</string><key>CFBundleExecutable</key><string>$3</string><key>CFBundleName</key><string>$3</string>
<key>CFBundlePackageType</key><string>$4</string><key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleShortVersionString</key><string>1.0</string><key>CFBundleVersion</key><string>1</string><key>LSMinimumSystemVersion</key><string>12.0</string>
$5
</dict></plist>
P
}
plist "$app/Info.plist" io.github.szorgos.AqVideoProba AqVideoProba APPL "<key>NSHighResolutionCapable</key><true/>"
plist "$xpc/Info.plist" io.github.szorgos.AqVideoProba.szolg AqVideoSzolg 'XPC!' \
  "<key>XPCService</key><dict><key>ServiceType</key><string>Application</string><key>JoinExistingSession</key><true/></dict>"
plutil -lint "$app/Info.plist" "$xpc/Info.plist"
codesign --force --deep --sign - --timestamp=none "$ki/AqVideoProba.app"
codesign --verify --deep --strict --verbose=2 "$ki/AqVideoProba.app"
codesign -dvv "$ki/AqVideoProba.app" "$ki/AqVideoProba.app/Contents/XPCServices/"*.xpc
