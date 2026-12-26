# Internetrádió

A beépített lejátszó internetrádiót is játszik: az adás ugyanazon a láncon szól, mint egy zenefájl (EQ, A/B,
felmintavételezés, mérők, vízesés), minden platformon (Windows, macOS, Linux, Raspberry Pi).

- Állomáslista: a felhasználó saját listája (név + cím), előre betöltött állomás nincs. Mentés: `radio.json` a
  beállítások mellett (Linux / Pi / macOS: a konfigurációs mappa, Windows: `%APPDATA%\Aqulify`).
- Felület: Zenetár panel → **Rádió** fül (új állomás, lejátszás, átnevezés, cím módosítása, sorrend, törlés).
- Formátumok: MP3, AAC (ADTS-folyam; AAC-LC, HE-AAC, HE-AACv2, a FAAD2 2.11.4 könyvtárral, `third_party/faad2`),
  Ogg Vorbis, Ogg Opus, FLAC (natív és Ogg); ICY metaadat („most szól”), PLS és M3U lista. A láncolt Ogg-adásnál (a
  szerver számonként új logikai folyamot kezd, pl. FLAC-adóknál) a motor ugyanazon a kapcsolaton új dekódert indít, a
  cím az új lánc Vorbis-megjegyzéséből jön. Szegmentált (HLS, .m3u8) élő adás: lásd lent. Nem támogatott: HLS-en kívüli
  MP4-konténeres AAC.
- Puffer: indulás előtt 2 s; ha kiürül, a lejátszó csendet ad és újrapufferel (nem áll le). Legfeljebb 10 s; túlcsorduláskor
  (szünet, órajel-eltérés) a legrégebbi rész kiesik, az adás élő marad.
- Újracsatlakozás: a kapcsolat megszakadásakor magától, 1, 2, 4 … legfeljebb 30 s várakozással; 8 egymás utáni sikertelen
  próba után hiba. Az első kapcsolódás hibája azonnal látszik (nincs újrapróbálás).

## Szegmentált (HLS) adás

- Szegmensek: MPEG-TS (ADTS AAC vagy MPEG-hang), ADTS AAC és MP3 (az elején ID3-címkékkel), fMP4 / CMAF AAC. A hang
  mindegyikből folyamatos ADTS- vagy MP3-folyamként jut a meglévő dekóderekhez (`include/hls.hpp`).
- Változat: a csak hangot adók közül a legnagyobb sávszélességű, amelynek a kodekjét ismerjük; ha az nem érhető el, a
  következő (legfeljebb 4 próba). Videós adásnál a külön hangsáv, ennek híján a legkisebb videós változat hangja.
  Lejátszás közben nincs változatváltás.
- Indulás a lista végétől három céldarabnyira (`EXT-X-TARGETDURATION`). A lista akkor frissül, amikor elfogyott a sor. A
  motor a sorszám szerint halad: ismétlés nincs, a kiesett szegmenst átugorja. A hibás szegmenst egyszer újrapróbálja.
- `EXT-X-DISCONTINUITY`, kiesett szegmens vagy más hangsáv: új dekóder. Ha a mintavétel vagy a csatornaszám is más, a régi
  rész még kiszól, utána a vezérlő új hangfolyamot nyit, és a váltás helyétől folytatja.
- Puffer: 20 s, és a dekódoló vár a helyre (semmi nem esik ki). 10 s-nál hosszabb szünet után az élő adástól folytatja.
- „Most szól”: az `EXTINF` `title=` / `artist=` mezője vagy a szegmens ID3-címkéje. A `bitrate` a szegmensekből mért érték.
- Újracsatlakozás: három egymás utáni sikertelen lista vagy szegmens, illetve három céldarabnyi (legalább 15 s) új szegmens
  nélküli idő után, az eredeti címről; ahol lehet, a következő sorszámtól.
- Korlátok: lista 1 MB (kitömörítve is), 4096 szegmens, 32 változat, szegmens 16 MB, `EXT-X-MAP` 256 KB. Egy lista
  letöltésére 15 s, egy szegmensére 20–60 s van. Minden kérés és átirányítás az alábbi címellenőrzésen megy át.
- Nem támogatott: titkosított vagy DRM-es adás (`encrypted`); LATM, AC-3, xHE-AAC, fMP4-ben más kodek, `EXT-X-BYTERANGE`
  (`hls`).

## Szállítás

- Linux / Pi és macOS: a rendszer `curl` programja (argumentumtömbbel, héj nélkül; `-q`: a felhasználó `.curlrc`-je nem
  számít; proxy nincs). Ha a `curl` hiányzik, a hibakód `nocurl`.
- Windows: WinHTTP (proxy nélkül). A régi „ICY 200 OK” válaszsort a WinHTTP nem fogadja el (ilyen szerver ma ritka).

## Biztonság (SSRF-védelem)

A rádiónál `http://` is kell, ezért ez nem a `media_url.hpp` szűk https-fehérlistája, hanem annak ellentéte: bármely
**nyilvános** cím mehet, a helyi és belső címek nem.

- Tiltott cél: loopback (127/8, ::1), magánhálózat (10/8, 172.16/12, 192.168/16, 100.64/10, fc00::/7), link-local
  (169.254/16 – a felhők metaadat-címe is –, fe80::/10), multicast, fenntartott és dokumentációs tartományok, 0/8, és az
  IPv6-ba ágyazott ilyen IPv4-cím (::ffff:, 64:ff9b::, 2002::). IPv6-ból csak a 2000::/3 globális tartomány.
- A motor maga oldja fel a nevet; ha **bármelyik** feloldott cím tiltott, nem kapcsolódik. A curl a már ellenőrzött címre
  kapcsolódik (`--resolve`), így a név a kettő között nem kötődhet át (DNS-újrakötés). Windowson a WinHTTP is az ellenőrzött
  címet kapja, ahol a rendszer ezt ismeri, és a válasz után a ténylegesen használt cím is ellenőrzés alá esik: tiltott címnél
  a törzs nem olvasódik.
- Átirányítást a szállítás nem követ: a motor minden lépésnél újra ellenőriz (legfeljebb 5 lépés; a lejátszási lista is egy
  lépés). Csak `http` és `https` séma.
- Időkorlátok: kapcsolódás 10 s, a fejléc 15 s, adat nélkül legfeljebb 20 s (utána újracsatlakozás).
- Méretkorlátok: fejléc 16 KB, lejátszási lista 64 KB, cím 2048 karakter, ICY-blokk 4080 bájt, állomásnév 120 bájt,
  legfeljebb 500 állomás.
- A hálózatról (telefon) tetszőleges cím nem játszható le, csak a listában lévő állomás; a listát a saját gép vagy egy
  adminisztrátor távirányító szerkesztheti.

## Távvezérlő protokoll (WebSocket-híd)

Képesség: az állapotüzenet `caps` tömbjében `"radio"`.

| Üzenet | Ki küldheti | Válasz |
|---|---|---|
| `{"type":"radio_list"}` | bárki | `radio` |
| `{"type":"radio_play","id":"…"}` | bárki | `radio_result` |
| `{"type":"radio_stop"}` | bárki | `radio_result` |
| `{"type":"radio_add","name":"…","url":"…"}` | helyi / admin | `radio` |
| `{"type":"radio_update","id":"…","name"?:"…","url"?:"…"}` | helyi / admin | `radio` |
| `{"type":"radio_remove","id":"…"}` | helyi / admin | `radio` |
| `{"type":"radio_move","from":0,"to":2}` | helyi / admin | `radio` |
| `{"type":"radio_catalog","on":true}` | helyi / admin | `radio` |
| `{"type":"radio_search","q":"…","req":"…"}` | bárki, ha a kereső be van kapcsolva | `radio_search` (azonnal `state:"searching"`, utána a találatok) |

```json
{"type":"radio","rev":7,"items":[{"id":"r3f9a0c12bd","name":"Kedvenc adó","url":"https://stream.example.org/live.mp3"}]}
{"type":"radio_result","ok":false,"error":"remote"}
```

Hibakódok a `radio_result`-ban: `remote` (nem admin távirányító szerkesztene), `unknown` (nincs ilyen állomás), `name`,
`url`, `full`, `index`, `empty`, `unsupported`.

A `radio_play` aszinkron: a válasz azonnal jön, a kapcsolódás állapota az állapotüzenet `radio` mezőjében:

```json
"radio":{"rev":7,"count":3,"state":"playing","station":"r3f9a0c12bd","codec":"mp3","bitrate":128}
```

- `rev`: ha változik, a lista megváltozott (`radio_list` újra).
- `state`: `idle` | `connecting` | `buffering` | `playing` | `reconnecting` | `error`.
- `error` (hiba és újracsatlakozás esetén): `dns`, `blocked`, `connect`, `timeout`, `tls`, `http`, `hls`, `encrypted`, `html`,
  `format`, `decode`, `playlist`, `redirect`, `nocurl`, `formatChange`, `eof`, `empty`, `output`, `url`, `aborted`.
- `codec`, `bitrate` (kbit/s, az `icy-br` fejlécből, HLS-nél mérve; 0: ismeretlen), `reconnects` (ha nem 0).

A „most szól” a meglévő `media` mezőben jön: `live: true`, `title` / `artist` az ICY `StreamTitle` („Előadó - Cím”)
vagy az Ogg-megjegyzés alapján, `album` az állomás neve; `duration` 0, `can.seek` false. A lejátszás vezérlése (szünet,
leállítás) a meglévő `media` paranccsal megy; a `stop` a rádiót is leállítja.

## Állomáskereső

Alapból **ki** van kapcsolva; a felület a bekapcsolás előtt elmondja, mi történik. Bekapcsolva a motor a
radio-browser.info közösségi katalógusában keres (`https://all.api.radio-browser.info/json/stations/search`, név szerint,
legfeljebb 50 találat, népszerűség szerint, a hibás adások nélkül; szegmentált (HLS) adásnál az állomás eredeti címével,
mert a feloldottban gyakran lejáró kulcs van). A katalógus szerverei látják a gép IP-címét és a keresett szöveget; a szervereket a katalógus közössége üzemelteti, adatvédelmi szabályzatot és az
adatbázis licencét nem találtuk. Az Aqulify csak a keresést küldi el: a katalógus „kattintás”-végpontját (népszerűség
számlálása) nem hívja, a lejátszott állomásokat nem jelenti. A kérés ugyanazon az SSRF-védett szállításon megy, mint az
adás (időkorlát, legfeljebb 1 MB válasz). A találat a felhasználó saját listájába kerül (`radio_add`), onnan szól.

```json
{"type":"radio_search","req":"k1","items":[{"name":"…","url":"https://…","codec":"AAC","bitrate":128,"country":"HU","tags":"…"}]}
{"type":"radio_search","req":"k1","error":"dns"}
```

A válasz minden kliensnek megy; a kliens a saját `req` jele szerint válogat. Kikapcsolt keresőnél `radio_result`
`error:"catalogOff"`. Az állapotüzenet `radio` mezőjében `catalog: true|false`.

## Tesztek

`test_radio` (CMake cél): a tiszta segédek, és egy helyi próbaszerverrel (a teszt maga indítja a 127.0.0.1-en) a valódi
szállítás: ICY metaadat, átirányítás, PLS, megszakadás és újracsatlakozás, elakadás, tiltott címek (közvetlenül, átirányítás
és lejátszási lista után is), nem támogatott formátumok, megszakítás, a FilePlayer és a vezérlő / híd üzenetei. A szegmentált adásnál
csúszó élő lista mind a négy szegmensfajtával, megszakadás, szünet, elakadás, titkosított és tiltott címek.
