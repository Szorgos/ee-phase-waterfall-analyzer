# Felmintavételezés a beépített lejátszóban

A felmintavételezés (upsampling) a beépített zenelejátszóban a dekódolt PCM hanganyag mintavételi frekvenciáját lejátszás előtt magasabb, a kimeneti eszköz (DAC) által támogatott mintavételre emeli (például 44,1 kHz → 88,2 kHz vagy 176,4 kHz).

**Új telepítésnél** (amíg nincs mentett `audio.json`) az alapértelmezés a **szinkron** szabály, 384 kHz-es felső korláttal:
96 kHz-es DAC-on a 44,1 kHz-es anyag 88,2 kHz-re, a 48 kHz-es 96 kHz-re megy. A már mentett beállítás nem változik.
**Kikapcsolva** a hang a fájl eredeti mintavételén, bitpontosan jut a kimenetre.

## Mikor van értelme?

A modern DAC-ok túlnyomó többsége belül is felmintavételezi a beérkező PCM-jelet saját beépített digitális szűrőjével. Szoftveres felmintavételezéssel a szűrés egy része vagy egésze a számítógépre helyezhető át, ahol pontosabb és szabadon hangolható (lineáris, köztes vagy minimumfázisú) szűrő választható.

- A hallható különbség erősen **DAC-függő** és szakmailag is vitatott.
- Csak akkor van valódi hatása, ha a hangrendszer ténylegesen a megemelt mintavételi frekvencián továbbítja a jelet a DAC-nak (lásd lentebb a rendszer-visszaalakításról szóló részt).

## Hol állítható be?

Az **Eszköz** menü **Mintavételezés** fülén. A fül három részből áll:

1. **A hang útja:** lejátszás közben egy sor mutatja, hol és milyen rátán alakul át a jel, például
   `Lejátszó: forrás 44,1 kHz → DSP 88,2 kHz → DAC 88,2 kHz · szinkron ×2`. A „Minden hang” külön sort kap. A „szűrő
   a DAC rátáján” módban: `forrás 44,1 → szűrő 88,2 → DSP 44,1 → DAC 44,1 kHz`. Nem szinkron átalakításnál a sor narancs
   `nem szinkron (×2,18)` jelzést kap.
2. **Felmintavételezés a kimeneten (DAC felé):** a DAC-ra menő jel mintavétele (szabály, motor, szűrő, felső korlát,
   fejtér, lefelé alakítás, „Minden hang”).
3. **Felmintavételezés feldolgozáshoz (DSP):** a kimenet rátáját nem változtatja. Itt látszik, milyen rátán fut a
   DSP-lánc (ma a kimenet rátáján), és itt is állítható az EQ belső túlmintavételezése (**Decramp**), a tényleges
   szorzóval: a Decramp 44,1 kHz-hez viszonyít, ezért 88,2 kHz-en a ×2 tényleges szorzója ×1, a ×4-é ×2. Ugyanaz a
   beállítás, mint az EQ-sávban.

### Szabályok (célmintavétel)

A szabályok mentett számai (0–4) nem változtak, csak a sorrend és a nevek. A lejátszó felfelé csak a kimenet által
támogatott mintavételi frekvenciákra alakít:

- **Kikapcsolva** – nincs átalakítás, eredeti bitpontos kimenet.
- **Szinkron: a DAC legnagyobb azonos családú rátája (ajánlott)** (korábban „Legnagyobb ×2ⁿ”) – a forrás legnagyobb, a
  DAC által támogatott kettő-hatvány többszöröse (44,1-es család a 44,1-es családban marad, 48-as a 48-asban).
  Ha a DAC nem tud ilyet (pl. 96 kHz-et igen, 88,2-t nem), nem alakít, és a felület ezt jelzi.
- **×2 (szinkron)** – a forrás kétszerese (pl. 44,1 → 88,2 kHz, 48 → 96 kHz, 96 → 192 kHz).
- **DAC maximuma (nem mindig szinkron)** (korábban „Kimenet maximuma”) – a kimenet által támogatott legmagasabb
  mintavételi frekvencia, akkor is, ha az nem a forrás családjába esik (44,1 → 96 kHz). Ilyenkor a felület
  figyelmeztet, de a döntés a felhasználóé.
- **Egyéni táblázat** – forrásmintavételenként külön megadható célfrekvencia (ha a cél nem támogatott vagy kisebb a forrásnál, a fájl eredeti frekvencián szól). A nem szinkron sorok ⚠ jelet kapnak.

A **Felső korlát** (korábban „Legnagyobb célmintavétel”) fölé a szabály nem választ rátát; a DSP-lánc legfeljebb
384 kHz-en dolgozik, fölötte feldolgozás nélkül átenged.

### Ajánlott beállítási példák

- **Kiegyensúlyozott kiindulópont:** szabály **×2**, előbeállítás **Köztes (ajánlott)** (fázis: 25, 28 bit, 95 % sávszélesség, 100 % záró sáv), fejtér **−1 dB**.
- **Előrezgés-mentes hangzás (minimumfázis):** szabály **×2** vagy **Szinkron**, előbeállítás **Minimumfázis** (fázis: 0), fejtér **−1 dB**.
- **Szimmetrikus fázisválasz:** szabály **×2**, előbeállítás **Lineáris fázis** (fázis: 50), fejtér **−1 dB**.
- **Referencia (a legpontosabb):** előbeállítás **Referencia** (lineáris fázis, 32 bit, 99,7 % sávszélesség, 100 % záró sáv). A szűrő 44,1 kHz-es forrásnál kb. 21,99 kHz-ig sík; az ára a hosszabb szűrő: több számítás, és a lineáris fázis miatt hosszabb előcsengés. Gyengébb gépen a terhelés-tanácsadó szól, ha nem bírja.

### Haladó szűrőbeállítások és fejtér

- **Fázis (0–50):** a `libsoxr` saját skálája (`0` = minimumfázis, `25` = köztes, `50` = lineáris fázis). 50 fölötti (maximumfázisú) érték nem választható.
- **Sávszélesség (80,0 – 99,7 %):** az áteresztő sáv vége a forrás Nyquist-frekvenciájához viszonyítva (alap: 95 %).
- **Záró sáv kezdete (100 – 150 %):** 100 % esetén a szűrő a Nyquist-frekvenciánál teljesen zár; 100 % fölött lankásabb lefutás érhető el némi szándékos tükörkép (aliasing) árán. A sávszélességnek mindig kisebbnek kell lennie a záró sáv kezdeténél.
- **Pontosság:** 20 / 24 / 28 / 32 bit. A szűrőhosszt és a belső fokozatot a motor automatikusan számolja a fenti értékekből.
- **Fejtér (0 / −1 / −3 / −6 dB):** a mintavételek közti csúcsok (intersample peaks) miatt a felmintavételezett jel 0 dBFS fölé mehet. Az alapértelmezett **−1 dB** biztonsági tartalékot ad; ha mégis keletkezik 1,0 fölötti minta, az állapotsor kiírja a túlvezérelt minták pontos számát.

## Mi a teendő, ha a rendszer visszaalakít?

Az állapotsor mindig a **valódi** kimeneti mintavételt mutatja:

- Ha például 44,1 → 88,2 kHz a cél, de az állapotsor figyelmeztetést jelez (*„Figyelem: a rendszer 48 kHz frekvenciára alakítja vissza”*), akkor az operációs rendszer hangkeverője visszaalakítja a jelet, így a felmintavételezésnek nincs haszna.
- **Linux / Raspberry Pi:** a *Hangkimenet (haladó)* résznél válaszd a **Mintavétel → A forrást követi** beállítást, vagy kapcsold be a **Közvetlen ALSA-kimenet (kizárólagos mód)** opciót.
- **Windows:** kapcsold be a **Kizárólagos mód (WASAPI exclusive)** opciót (megosztott módban a Windows keverője a rendszer-mintavételre alakít).
- **macOS:** kapcsold be a kizárólagos (hog) módot, vagy állítsd a kimeneti eszközt a kívánt mintavételre.

## Korlátok

- **Csak a beépített lejátszóra hat:** külső alkalmazások hangjára és a rendszerszintű DSP-lánc bemenetére nem alkalmazódik.
- **DSD / DoP és 192 kHz fölötti forrás:** natív DSD (DoP) lejátszásnál, DSD-fájloknál és 192 kHz-nél magasabb mintavételű forrásoknál a felmintavételezés automatikusan kimarad (nincs DSD-re való felmintavételezés).
- **Szobamérés:** a szobakorrekciós mérőjel mindig a megkerülő úton, felmintavételezés nélkül szól.
- **Feldolgozás:** az átalakítás a dekóder-szálon, előre fut (a hangszálon nincs memóriafoglalás). Azonos forrásmintavételű egymást követő számoknál a lejátszás szünetmentesen, folytonos szűrőállapottal folytatódik.

## Licenc és forrásmegjelölés

A felmintavételezést a **libsoxr** (0.1.3) könyvtár végzi, **LGPL-2.1+** licenc alatt. A forrás és a licencszöveg megtalálható a `third_party/soxr` mappában és a telepítőcsomagok licencfájljai között.
