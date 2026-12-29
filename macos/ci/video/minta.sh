#!/bin/bash
# Mintafilm a videó CI-próbájához: minden kocka magán viseli a sorszámát, a hang minden egész másodpercnél 20 ms-ot sípol.
# Használat: minta.sh <kimenet.mkv> [mp=60]     (kell hozzá: ffmpeg)
#  - 1280x720, 30 kép/mp, H.264. Fent bíbor sáv (0–60. sor), lejjebb ciánkék (300–360.): ezek adják a kép helyét és méretét.
#  - Kódsor (120–200. sor, 16 darab 80 képpontos cella): fehér, 11 bit (a legkisebb elöl), párosság, fekete, piros, kék.
#    Alatta (210–290.) az első 14 cella fordítva: ha a kettő nem ellentétes, az olvasás érvénytelen.
#  - Hang: a k. másodperc sípja 500 + 250*(k mod 8) Hz, 0,25-ös csúccsal. Hangszóró a GitHub gépén nincs.
set -eu
ki=$1; mp=${2:-60}
v="color=c=0x202020:s=1280x720:r=30:d=$mp"
v="$v,drawbox=0:0:1280:60:0xFF00FF:fill,drawbox=0:300:1280:60:0x00FFFF:fill"
v="$v,drawbox=0:120:1280:80:black:fill,drawbox=0:210:1120:80:white:fill"
v="$v,drawbox=0:120:80:80:white:fill,drawbox=0:210:80:80:black:fill"
v="$v,drawbox=1120:120:80:80:0xFF0000:fill,drawbox=1200:120:80:80:0x0000FF:fill"
par=0
for b in 0 1 2 3 4 5 6 7 8 9 10; do
  x=$(( (b + 1) * 80 )); bit="mod(floor(n/$((1 << b))),2)"; par="$par+$bit"
  v="$v,drawbox=$x:120:80:80:white:fill:enable='$bit',drawbox=$x:210:80:80:black:fill:enable='$bit'"
done
v="$v,drawbox=960:120:80:80:white:fill:enable='mod($par,2)',drawbox=960:210:80:80:black:fill:enable='mod($par,2)'"
v="$v,drawbox=x=0:y=600:w=1280:h=40:color=0x606060:t=fill,format=yuv420p"
ffmpeg -v error -y -f lavfi -i "$v" -f lavfi -i "aevalsrc='if(lt(mod(t,1),0.02),0.25*sin(2*PI*(500+250*mod(floor(t),8))*mod(t,1)),0)|if(lt(mod(t,1),0.02),0.25*sin(2*PI*(500+250*mod(floor(t),8))*mod(t,1)),0)':s=48000:d=$mp" \
  -c:v libx264 -preset veryfast -crf 16 -g 60 -color_primaries bt709 -color_trc bt709 -colorspace bt709 -c:a flac "$ki"
