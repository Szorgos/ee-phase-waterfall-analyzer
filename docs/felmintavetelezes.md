# Felmintavételezés a beépített lejátszóban

A felmintavételezés (upsampling) a beépített zenelejátszóban a dekódolt PCM hanganyag mintavételi frekvenciáját lejátszás előtt magasabb, a kimeneti eszköz (DAC) által támogatott mintavételre emeli (például 44,1 kHz → 88,2 kHz vagy 176,4 kHz).

Alapértelmezés szerint **ki van kapcsolva**: kikapcsolt állapotban a hang a fájl eredeti mintavételén, bitpontosan jut a kimenetre.

## Mikor van értelme?

A modern DAC-ok túlnyomó többsége belül is felmintavételezi a beérkező PCM-jelet saját beépített digitális szűrőjével. Szoftveres felmintavételezéssel a szűrés egy része vagy egésze a számítógépre helyezhető át, ahol pontosabb és szabadon hangolható (lineáris, köztes vagy minimumfázisú) szűrő választható.

- A hallható különbség erősen **DAC-függő** és szakmailag is vitatott.
- Csak akkor van valódi hatása, ha a hangrendszer ténylegesen a megemelt mintavételi frekvencián továbbítja a jelet a DAC-nak (lásd lentebb a rendszer-visszaalakításról szóló részt).

## Hol állítható be?

A felső sáv **Kimenet** menüjében, a **Hangkimenet (haladó) → Beépített lejátszó → Felmintavételezés (beépített lejátszó)** blokkban.

### Szabályok (célmintavétel)

A lejátszó **lefelé soha nem alakít**, és mindig figyelembe veszi a kimenet által támogatott mintavételi frekvenciákat:

- **Kikapcsolva** – nincs átalakítás, eredeti bitpontos kimenet.
- **×2** – a forrás kétszerese (pl. 44,1 → 88,2 kHz, 48 → 96 kHz, 96 → 192 kHz).
- **Legnagyobb ×2ⁿ** – a forrás legnagyobb, a DAC által támogatott kettő-hatvány többszöröse (44,1-es család a 44,1-es családban marad, 48-as a 48-asban).
- **Kimenet maximuma** – a kimenet által támogatott legmagasabb mintavételi frekvencia.
- **Egyéni táblázat** – forrásmintavételenként külön megadható célfrekvencia (ha a cél nem támogatott vagy kisebb a forrásnál, a fájl eredeti frekvencián szól).

### Ajánlott beállítási példák

- **Kiegyensúlyozott kiindulópont:** szabály **×2**, előbeállítás **Köztes (ajánlott)** (fázis: 25, 28 bit, 95 % sávszélesség, 100 % záró sáv), fejtér **−1 dB**.
- **Előrezgés-mentes hangzás (minimumfázis):** szabály **×2** vagy **Legnagyobb ×2ⁿ**, előbeállítás **Minimumfázis** (fázis: 0), fejtér **−1 dB**.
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

## A feldolgozás (DSP-lánc) mintavétele

Ez **külön beállítás**, és nem a kimenetet (DAC) állítja. A teljes DSP-lánc (EQ, konvolver, szobakorrekció, crossfeed,
basszus, Magic Touch) a kimenet rátájánál magasabb, **mindig egész arányú** rátán fut, utána a jel visszaalakul a kimenet
rátájára. Helye: **Eszközök → Mintavételezés → Feldolgozás (DSP-lánc) mintavétele**.

- **Szintek:** *Kikapcsolva* (a lánc a kimenet rátáján fut, mint eddig), *88,2 / 96 kHz* és *176,4 / 192 kHz*. A ráta
  mindig a kimenet családjában marad: a 44,1 kHz-es anyag 88,2 / 176,4 kHz-en, a 48 kHz-es 96 / 192 kHz-en
  dolgozik. Ha a kimenet már eléri a szintet (pl. egy 96 kHz-es fájl a 88,2 / 96-os szinten), nincs külön lépcső.
- **Jelút:** forrás → (a választott szűrővel, egy lépésben) feldolgozási ráta → DSP-lánc → egész arányú
  visszaalakítás (lineáris fázis, 0,95·Nyquistig sík, a záró sávban legalább ~140 dB) → limiter, hangerő, dither a kimenet
  rátáján → DAC. A **limiter** tehát a DAC-ra menő jelet védi, a true-peak mérése ugyanaz, mint feldolgozási ráta nélkül.
- **Késleltetés:** a visszaalakítás 44,1 kHz-es kimeneten kb. 4,6 ms. Ez a jelút-kijelzőn a DSP késleltetésében
  szerepel.
- **Decramp:** nem kell külön kikapcsolni. Az EQ belső túlmintavételezése a 44,1 kHz-hez viszonyít, így magasabb
  feldolgozási rátán magától kisebb (88,2 kHz-en a ×2 → ×1, a ×4 → ×2). A tényleges szorzót az állapotsor kiírja.
- **Konvolver / szobakorrekció:** az impulzusválasz betöltéskor a feldolgozási rátára alakul. A kernel ezzel k-szor
  hosszabb, a számítás is több. Az átalakítás arány-kompenzált: a szélesség és az autogain az IR saját rátáján számol, az
  átalakított kernel szintje, frekvenciamenete és időzítése így bármilyen rátán ugyanaz. (A 3.0.6-ig a más rátára alakított
  IR néhány dB-lel eltérő szinten és ~0,4 ms késéssel szólt; ez a rendszer útját is érintette, ha a gráf rátája eltért az
  IR-étől.)
- **Hol hat:** a beépített lejátszó **kizárólagos** kimenetein (közvetlen ALSA, WASAPI exclusive, ASIO, macOS) és a
  „Minden hang” **saját motoros** útján (Windows kábel-híd, PipeWire saját motor, macOS osztott út). Megosztott
  kimeneten a lánc a rendszer útján fut, ilyenkor az állapotsor ezt kiírja. Az Equalizer APO-ra, a PipeWire saját
  átalakítós módjára és a macOS normál útjára ez a beállítás egyelőre nem hat.
- **Bitpontosság:** bekapcsolva a kimenet akkor sem bitpontos, ha a lánc átlátszó.
- **Terhelés:** a lánc terhelése nagyjából k-szoros. A terhelés-tanácsadó első javaslata ilyenkor a szint csökkentése.
  Raspberry Pi-n a 176,4 / 192 kHz-es szint konvolverrel valószínűleg sok.
- **Váltás:** a szint lejátszás közben is váltható: a szám ugyanonnan, rövid csend után szól tovább.

## Licenc és forrásmegjelölés

A felmintavételezést a **libsoxr** (0.1.3) könyvtár végzi, **LGPL-2.1+** licenc alatt. A forrás és a licencszöveg megtalálható a `third_party/soxr` mappában és a telepítőcsomagok licencfájljai között.
