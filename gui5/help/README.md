# Súgócikkek

Egy cikk egy fájl: `hu/<azonosító>.md`, `en/<azonosító>.md`, valamint a fordított nyelvek (`de/`, `es/`). Fordításkor a
felületbe kerülnek (`src/help/articles.ts`), ezért módosítás után `npm run build` kell. A többi nyelv (és hiányzó cikk
esetén cikkenként) az angolt kapja.

**Fejléc:** `id` (= fájlnév), `title`, `lang`, `group` (`kezdo`, `hangzas`, `meres`, `zene`, `eszkozok`, `beallitasok`,
`szojegyzek`), `order`, `platforms`, `keywords`, `phrases` (hétköznapi kifejezések a keresőnek, vesszővel elválasztva),
`related`, `checked` (melyik állapothoz lett ellenőrizve). Fordított cikkeknél `source`: az angol eredeti SHA-256
összegének első 12 jegye (`node tools/help_source_hash.mjs --write`). `pending`: egy készülő nézet neve, ha a cikkben
még ideiglenes `[gombnév]` áll; véglegesítéskor törlendő.

**Szöveg:** `##` cím, bekezdés, `-` és `1.` lista, `**félkövér**`. Más jelölés és nyers HTML nincs. Belső megjegyzés sem
lehet benne, mert a cikk a programmal együtt nyilvános.

**Képernyőfelirat:** `[felirat](ui:kulcs)`, ahol a kulcs az `i18n/gui/*.json` kulcsa, a felirat pedig betűre a mostani
szövege. A program a kulcsból írja ki, a felület nyelvén. Ha egy feliratot átneveznek, a `tests/sugo-cikkek.test.tsx`
elbukik, és megnevezi a javítandó cikket. A `ph.` kulcsok a telefonos alkalmazás feliratai, ezeket a teszt nem ellenőrzi.

A nézetek és a cikkek összerendelése: `src/help/topics.ts`; a cikkből nyíló hely: `src/help/places.ts`; a hibakereső cikkek
élő sorai: `src/help/liveStatus.ts`. A kereső kérdéslistája: `tests/sugo-kereso.test.ts`.
