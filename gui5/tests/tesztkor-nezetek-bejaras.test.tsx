import { act, type ReactNode } from "react";
import { afterAll, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalDialogs } from "@/components/dialogs/GlobalDialogs";
import { GlobalBanners } from "@/components/GlobalBanners";
import { PlayerBar } from "@/components/PlayerBar";
import { TopRightControls } from "@/components/TopRightControls";
import { LANG_LIST, translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useKeysStore } from "@/store/keysStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore, type ActiveModalId } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useTopbarStore } from "@/store/topbarStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { buildSettingsViewSlots, type SettingsTabId } from "@/views/SettingsView";
import { QualityNote } from "@/views/sound/SoundQualityCard";
import { buildToolsViewSlots } from "@/views/ToolsView";
import { defaultSeriesVisibility, useCompareStore } from "@/views/tools/compare/compareStore";
import {
  bejaroElokeszit,
  bejaroLezar,
  click,
  engineProblems,
  JAVASLAT,
  javaslatKiir,
  leltarBetolt,
  mount,
  nyelviBejaras,
  rogzito,
  sent,
  setValue,
  tick,
  unmount,
  walk,
  type Eredmeny,
  type Leltar,
  type Terulet,
} from "./tesztkor/bejaro";
import { HANG_TESZTADAT, hangTeruletek } from "./tesztkor/hang-teruletek";

/**
 * Funkció-tesztkör, 3. lépés (S3): a Hang nézeten kívüli nézetek, a párbeszédablakok, a felső sáv „…” menüje és a
 * figyelmeztető sávok felület-bejárása motor nélkül (terv-teljes-tesztkor, 2.1 pont és 10. pont S3 sora).
 *
 * A bejáró és a motor-ellenőrző közös az S1-gyel (`tesztkor/bejaro.tsx`). Nézetenként egy leltárfájl van
 * (`tesztkor/<nézet>-leltar.json`), a futó nézetből előállítva:
 *   `AQ_TESZTKOR_LELTAR=javaslat npx vitest run tests/tesztkor-nezetek-bejaras.test.tsx`
 * kiírja a `<nézet>-leltar.javaslat.json` fájlokat; a `fajta` és az `uzenet` oszlopot kézzel kell átnézni.
 *
 * Amit más teszt fed, azt ez a bejárás nem nyomja meg újra (a terv 2.4 pontja):
 *   - a Most szól DSP-kártyájának modulkapcsolói (`cover-quick-mod-*`): `now-playing-v3.test.tsx`;
 *   - a hibajelentő ablak: `error-report-keepawake-512.test.tsx`; a Hangminőség ablak: az S1;
 *   - a felső sáv fokozatai, a témaváltó és a nyelvválasztó: `topbar-responsive.test.tsx`, `theme-toggle.test.tsx`
 *     (itt csak a „…” menü és a belőle nyíló almenük);
 *   - az alsó inspektor-dokk: `inspector-dock.test.tsx`.
 *
 * Egyszer angolul is lefut minden terület (a Hang nézeté is): nem maradhat magyar szöveg vagy nyers fordítási kulcs.
 */

// ------------------------------------------------------------------ kiinduló állapot

const INITIAL = {
  app: useAppStore.getState(),
  dsp: useDspStore.getState(),
  sys: useSystemStore.getState(),
  player: usePlayerStore.getState(),
  tools: useToolsStore.getState(),
  streamer: useStreamerStore.getState(),
  topbar: useTopbarStore.getState(),
};

let NYELV: "hu" | "en" = "hu";

/** Tesztadat: csak ékezet nélküli szöveg, hogy az angol futás a fordítatlan magyar szöveget megtalálja. */
const TRACKS = [
  { id: "t1", title: "First Track", artist: "Artist One", album: "Album One", duration: 180, available: true },
  { id: "t2", title: "Second Track", artist: "Artist Two", album: "Album One", duration: 215, available: true },
];
const RADIO = [
  { id: "r1", name: "Radio One", url: "https://radio.example/one" },
  { id: "r2", name: "Radio Two", url: "https://radio.example/two" },
];

function alap(extra: { app?: object; sys?: object; player?: object; dsp?: object; tools?: object; streamer?: object } = {}): void {
  localStorage.clear();
  useAppStore.setState(
    {
      ...INITIAL.app,
      lang: NYELV,
      connectionPhase: "connected",
      engineVersion: "5.1.2",
      activeTargetId: "local",
      targets: [],
      ...extra.app,
    } as never,
    true
  );
  useDspStore.setState(
    {
      ...INITIAL.dsp,
      hasEngineState: true,
      caps: ["multiout", "quality"],
      presetsDoc: {
        version: 1,
        active: "Neutral",
        presets: { Neutral: { bands: [], preamp: 0, eqMode: 0 }, Bass: { bands: [], preamp: -2, eqMode: 0 } },
      },
      outputSinks: [
        { name: "a", desc: "Output A", active: true },
        { name: "b", desc: "Output B" },
      ],
      currentSink: "a",
      ...extra.dsp,
    } as never,
    true
  );
  useSystemStore.setState(
    {
      ...INITIAL.sys,
      lastStatus: { sr: 96000, platform: "linux", source: "PipeWire", dspActive: true, path: { transparent: false, rate: 96000 } },
      ...extra.sys,
    } as never,
    true
  );
  usePlayerStore.setState(
    {
      ...INITIAL.player,
      media: {
        available: true,
        playing: true,
        live: false,
        title: "First Track",
        artist: "Artist One",
        album: "Album One",
        app: "Aqulify",
        artId: "",
        position: 30,
        positionAtMs: Date.now(),
        duration: 180,
        fmt: { rate: 96000, bits: 24, dsd: 0 },
        can: { play: true, pause: true, next: true, previous: true, seek: true },
      },
      volumeAvailable: true,
      volumeLevel: 0.5,
      volumeMuted: false,
      queueItems: TRACKS.map((t) => ({ ...t })),
      queueCount: 2,
      queueIndex: 0,
      ...extra.player,
    } as never,
    true
  );
  useToolsStore.setState({ ...INITIAL.tools, ...extra.tools } as never, true);
  useStreamerStore.setState({ ...INITIAL.streamer, ...extra.streamer } as never, true);
  useCompareStore.getState().resetForTests();
  useTopbarStore.setState({ ...INITIAL.topbar, tier: 0 } as never, true);
}

// ------------------------------------------------------------------ területek

interface NezetTerulet extends Terulet {
  /** A leltárfájl neve (nézetenként egy). */
  fajl: string;
}

const POPUP = ".aq-dialog-popup";
const MEGEROSITO = "[role=alertdialog]";
const MENU = ".aq-menu-popup";

function zenetar(tab: LibrarySubTab, player: object = {}, reszlet: "toolbar" | "stage" | "both" = "stage"): () => ReactNode {
  return () => {
    alap({ player: { libTab: tab, ...player } });
    const s = buildLibraryViewSlots();
    // "both": a felső sor és a színpad együtt (a Rádió „Új állomás” gombja fent áll, az ablaka a színpadon nyílik)
    if (reszlet === "both") {
      return (
        <>
          {s.toolbar}
          {s.stage}
        </>
      );
    }
    return reszlet === "toolbar" ? s.toolbar : s.stage;
  };
}

const ALBUMS = [
  { id: "a1", title: "Album One", artist: "Artist One", art: false },
  { id: "a2", title: "Album Two", artist: "Artist Two", art: false },
];
const ALBUM_DETAIL = {
  id: "a1",
  title: "Album One",
  artist: "Artist One",
  year: 2020,
  art: false,
  duration: 395,
  tracks: TRACKS.map((t, i) => ({ id: t.id, track: i + 1, title: t.title, artist: t.artist, duration: t.duration, available: true })),
};
const FOLDER = {
  id: "f1",
  name: "Music",
  folders: [{ id: "f2", name: "Sub Folder" }],
  tracks: TRACKS.map((t) => ({ id: t.id, title: t.title, artist: t.artist, album: t.album, duration: t.duration, available: true })),
};
const PLAYLISTS = [
  { id: "p1", name: "My List", count: 2, duration: 395 },
  { id: "recent", name: "Recently added", smart: true, count: 2 },
];
const PLAYLIST_DETAIL = { id: "p1", name: "My List", items: TRACKS.map((t) => ({ ...t })) };
const RADIO_ALLAPOT = {
  radioItems: RADIO.map((r) => ({ ...r })),
  radioStatus: { state: "playing", station: "r1", codec: "MP3", bitrate: 128 },
};

const ZENETAR: NezetTerulet[] = [
  { fajl: "zenetar", nev: "Zenetár – eszköztár", felallit: zenetar("albums", { libraryInfo: { ...INITIAL.player.libraryInfo, tracks: 2, albums: 1, errorCount: 1 } }, "toolbar") },
  { fajl: "zenetar", nev: "Zenetár – albumok", felallit: zenetar("albums", { albums: ALBUMS, albumsTotal: 2 }) },
  { fajl: "zenetar", nev: "Zenetár – album részletei", felallit: zenetar("albums", { albums: ALBUMS, albumsTotal: 2, currentAlbum: ALBUM_DETAIL }) },
  { fajl: "zenetar", nev: "Zenetár – mappák", felallit: zenetar("folders", { currentFolder: FOLDER, folderTrail: [{ id: "f1", name: "Music" }] }) },
  { fajl: "zenetar", nev: "Zenetár – lejátszási listák", felallit: zenetar("lists", { playlists: PLAYLISTS }) },
  { fajl: "zenetar", nev: "Zenetár – lejátszási lista részletei", felallit: zenetar("lists", { playlists: PLAYLISTS, currentPlaylist: PLAYLIST_DETAIL }) },
  { fajl: "zenetar", nev: "Zenetár – sor", felallit: zenetar("queue") },
  { fajl: "zenetar", nev: "Zenetár – rádió", felallit: zenetar("radio", RADIO_ALLAPOT) },
  { fajl: "zenetar", nev: "Rádió – katalógus keresés", felallit: zenetar("radio", { ...RADIO_ALLAPOT, radioCatalog: true }), csak: /^(input|button\[submit\])/, elotolt: "jazz" },
  // A Rádió „Új állomás” és „Leállítás” gombja a nézet felső sorában áll; a sorrend, a cím módosítása és a törlés az
  // állomás csempéjének „Továbbiak” menüjében (a menü pontjai: div[role=menuitem], a kulcsuk „div:<felirat>”)
  { fajl: "zenetar", nev: "Zenetár – rádió eszköztára", felallit: zenetar("radio", RADIO_ALLAPOT, "both"), csak: /^btn-radio-(add|stop)$/ },
  { fajl: "zenetar", nev: "Rádió – az első állomás menüje", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Továbbiak"], belul: MENU },
  { fajl: "zenetar", nev: "Rádió – az utolsó állomás menüje", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Továbbiak#1"], belul: MENU },
  { fajl: "zenetar", nev: "Rádió – új állomás ablak", felallit: zenetar("radio", RADIO_ALLAPOT, "both"), nyit: ["btn-radio-add"], belul: POPUP, elotolt: ["Radio Three", "https://radio.example/three"] },
  { fajl: "zenetar", nev: "Rádió – szerkesztés ablak", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Továbbiak", "div:Cím módosítása"], belul: POPUP },
  { fajl: "zenetar", nev: "Rádió – törlés megerősítése", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Továbbiak", "div:Törlés"], belul: MEGEROSITO },
  { fajl: "zenetar", nev: "Rádió – katalógus hozzájárulás", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["btn-radio-catalog-toggle"], belul: MEGEROSITO },
  { fajl: "zenetar", nev: "Lejátszási lista – új lista ablak", felallit: zenetar("lists", { playlists: PLAYLISTS }), nyit: ["btn-playlist-new"], belul: POPUP, elotolt: "New List" },
  { fajl: "zenetar", nev: "Lejátszási lista – új okos lista ablak", felallit: zenetar("lists", { playlists: PLAYLISTS }), nyit: ["btn-playlist-new-smart"], belul: POPUP, elotolt: "Smart List" },
  { fajl: "zenetar", nev: "Sor – mentés listaként ablak", felallit: zenetar("queue"), nyit: ["btn-queue-save-list"], belul: POPUP, elotolt: "Saved Queue" },
  { fajl: "zenetar", nev: "Sor – ürítés megerősítése", felallit: zenetar("queue"), nyit: ["btn-queue-full-clear"], belul: MEGEROSITO },
];

const MOSTSZOL: NezetTerulet[] = [
  {
    fajl: "mostszol",
    nev: "Most szól – borító és DSP-kártya",
    felallit: () => {
      alap();
      localStorage.setItem("aqulify_np_dsp_open", "1");
      return buildNowPlayingViewSlots().stage;
    },
    kiveve: /^cover-quick-mod-/,
  },
  {
    fajl: "mostszol",
    nev: "Most szól – sor (inspektor)",
    felallit: () => {
      alap({ player: { playlists: PLAYLISTS } });
      return buildNowPlayingViewSlots().inspector;
    },
  },
  {
    fajl: "mostszol",
    nev: "Lejátszósáv",
    felallit: () => {
      alap();
      return <PlayerBar />;
    },
  },
];

function setupCompareItem() {
  const freqs = [20, 50, 100, 250, 500, 1000, 2000, 4000, 8000, 16000, 20000];
  const dbs = freqs.map((f) => (f === 2000 ? 88 : 80));
  window.AUTOEQ_GLOBAL_INDEX = [
    { name: "Alpha Model One", path: "oratory1990/over-ear/Alpha Model One", source: "oratory1990" },
    { name: "Beta Model Two", path: "oratory1990/in-ear/Beta Model Two", source: "oratory1990" },
  ];
  useCompareStore.setState({
    items: [
      {
        id: "autoeq:oratory1990/over-ear/Alpha Model One",
        name: "Alpha Model One",
        source: "oratory1990",
        originKind: "autoeq",
        indexItem: window.AUTOEQ_GLOBAL_INDEX[0],
        form: "over-ear",
        colorIndex: 0,
        targetId: "builtin:hp_neutral",
        visible: defaultSeriesVisibility(),
        useActiveEq: false,
        rawCurve: { freq: freqs, db: dbs },
        loading: false,
        error: null,
        fittedBands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: -2, q: 1.2, width: 4 }],
        fitting: false,
        fitError: null,
      },
    ],
  });
}

const ESZKOZOK: NezetTerulet[] = [
  {
    fajl: "eszkozok",
    nev: "Eszközök",
    felallit: () => {
      alap();
      return buildToolsViewSlots().stage;
    },
  },
  {
    // K2: a További eszközök sorainak súgója a kártya közös menüjében van; a Hangminőség cikke a sorával együtt
    fajl: "eszkozok",
    nev: "Eszközök – a További eszközök súgómenüje",
    felallit: () => {
      alap({ dsp: { quality: { tier: "balanced" } } });
      return buildToolsViewSlots().stage;
    },
    nyit: ["tools-more-help"],
    belul: '[data-testid="tools-more-help-menu"]',
  },
  {
    fajl: "eszkozok",
    nev: "Eszközök – Összevetés eszköztár",
    felallit: () => {
      alap({ app: { activeView: "tools", toolsPage: "compare" } });
      setupCompareItem();
      return buildToolsViewSlots("compare").toolbar;
    },
  },
  {
    fajl: "eszkozok",
    nev: "Eszközök – Összevetés színpad",
    felallit: () => {
      alap({ app: { activeView: "tools", toolsPage: "compare" } });
      setupCompareItem();
      return buildToolsViewSlots("compare").stage;
    },
  },
  {
    fajl: "eszkozok",
    nev: "Eszközök – Összevetés inspektor",
    felallit: () => {
      alap({ app: { activeView: "tools", toolsPage: "compare" } });
      setupCompareItem();
      return buildToolsViewSlots("compare").inspector;
    },
    // A modell-sorok kattintásra HTTP letöltést indítanak; külön teszt (compare-view-v3.test.tsx) ellenőrzi mock fetch-csel
    kiveve: /^btn-hpc-add-model/,
  },
];

const AUDIO_CAPS = {
  buffer: true,
  rate: true,
  resample: true,
  keepAwake: true,
  netRecv: true,
  upnp: true,
  player: true,
  upsample: true,
  systemUpsample: true,
  exclusive: true,
  exclusiveKind: "alsa",
  dop: true,
};

/** Minden feltételes mező látsszon: ReplayGain be, kizárólagos mód és DoP be, felmintavételezési szabály be. */
const AUDIO_OPTS = { replayGain: "track", exclusive: true, dsdDop: true, upsampleRule: 1 };

const STREAMERS = {
  devices: [
    { id: "d1", name: "Living Room Renderer", manufacturer: "Maker", model: "R1", addrs: ["192.168.1.40"], protocols: [{ kind: "upnp-renderer", controllable: true }] },
  ],
  loading: false,
  error: null,
  searched: true,
};

function beallitas(tab: SettingsTabId, sys: object = {}): () => ReactNode {
  return () => {
    alap({ sys: { audioCaps: AUDIO_CAPS, audioOpts: { ...INITIAL.sys.audioOpts, ...AUDIO_OPTS }, ...sys } });
    localStorage.setItem("aqDevPane", tab);
    return buildSettingsViewSlots().stage;
  };
}

const BEALLITASOK: NezetTerulet[] = (["device", "output", "player", "rate", "general"] as const).map((tab) => ({
  fajl: "beallitasok",
  nev: `Beállítások – ${tab}`,
  felallit: beallitas(tab),
  // A fülsor minden fülön ugyanaz: csak az első fülnél járjuk be
  ...(tab === "device" ? {} : { kiveve: /^settings-subtab-/ }),
}));
BEALLITASOK.push(
  {
    fajl: "beallitasok",
    nev: "Beállítások – keys",
    // egy átírt billentyűvel: a visszaállító gombok csak így nyomhatók
    felallit: () => {
      const n = beallitas("keys")();
      useKeysStore.getState().resetAll();
      useKeysStore.getState().assign("mute", "B");
      return n;
    },
    kiveve: /^settings-subtab-/,
  },
  { fajl: "beallitasok", nev: "Beállítások – rate, haladó", felallit: beallitas("rate"), nyit: ["btn-ups-advanced-toggle"], kiveve: /^settings-subtab-/ },
  {
    fajl: "beallitasok",
    nev: "Beállítások – output, hálózati lejátszók",
    felallit: () => {
      const n = beallitas("output", { streamers: STREAMERS })();
      useStreamerStore.setState({ target: { id: "", name: "", status: "idle", error: "", volume: null, muted: null } as never });
      return n;
    },
    belul: '[data-testid="section-streamers"]',
  },
  { fajl: "beallitasok", nev: "Beállítások – DoP megerősítése", felallit: beallitas("player", { audioOpts: { ...INITIAL.sys.audioOpts, ...AUDIO_OPTS, dsdDop: false } }), nyit: ["ao-dsd-dop-chk"], belul: MEGEROSITO }
);

function ablak(id: ActiveModalId, sys: object = {}): () => ReactNode {
  return () => {
    alap({ sys });
    useSystemStore.setState({ activeModal: id });
    return <GlobalDialogs />;
  };
}

const ABLAKOK: NezetTerulet[] = [
  { fajl: "ablakok", nev: "Ablak – zenei mappák", felallit: ablak("libraryRoots"), belul: POPUP, elotolt: "/home/user/Music" },
  { fajl: "ablakok", nev: "Ablak – távvezérlés", felallit: ablak("remote", { remoteState: { enabled: true, devices: [{ id: "d1", name: "Phone", online: true }] } }), belul: POPUP },
  {
    fajl: "ablakok",
    nev: "Ablak – párosítási kérés",
    felallit: ablak("pairRequest", { pairRequest: { requestId: "q1", name: "Phone", ip: "192.168.1.20", receivedAt: Date.now() } }),
    belul: POPUP,
  },
  { fajl: "ablakok", nev: "Ablak – másik gép párosítása", felallit: ablak("targetPair"), belul: POPUP, elotolt: ["192.168.1.30", "47820", "123456", "Living Room"] },
  { fajl: "ablakok", nev: "Ablak – frissítés", felallit: ablak("update"), belul: POPUP },
  { fajl: "ablakok", nev: "Ablak – bezárás", felallit: ablak("close"), belul: POPUP },
  {
    fajl: "ablakok",
    nev: "Ablak – visszaállítás",
    felallit: ablak("restore", {
      restoreState: { pending: true, mode: "ask", parts: { chain: true, multi: true, audio: true }, available: { chain: true, multi: true, audio: true } },
    }),
    belul: POPUP,
  },
  { fajl: "ablakok", nev: "Ablak – támogatás", felallit: ablak("support"), belul: POPUP },
  { fajl: "ablakok", nev: "Ablak – AutoEq importálás", felallit: ablak("importAutoEq"), belul: POPUP },
  { fajl: "ablakok", nev: "Ablak – szobakorrekció", felallit: ablak("roomCorrection"), belul: POPUP },
  { fajl: "ablakok", nev: "Ablak – bejáratás", felallit: ablak("burnIn"), belul: POPUP },
  { fajl: "ablakok", nev: "Ablak – automatikus profil", felallit: ablak("autoProfile"), belul: POPUP },
];

const FELSOSAV: NezetTerulet[] = [
  {
    // K2 (A terv): a sávban álló vezérlők – gépválasztó, gép hozzáadása, nyelv, téma, Súgó, „…”
    fajl: "felsosav",
    nev: "Felső sáv – a sáv vezérlői",
    felallit: () => {
      alap({ app: { targets: [{ id: "remote1", name: "Living Room", host: "192.168.1.30" }] } });
      return <TopRightControls />;
    },
  },
  {
    fajl: "felsosav",
    nev: "Felső sáv – „…” menü",
    felallit: () => {
      alap({ app: { targets: [{ id: "remote1", name: "Living Room", host: "192.168.1.30" }] } });
      return <TopRightControls />;
    },
    nyit: ["btn-top-more"],
    belul: '[data-testid="top-more-menu"]',
  },
  {
    fajl: "felsosav",
    nev: "Felső sáv – „…” menü, legkeskenyebb fokozat",
    felallit: () => {
      alap({ app: { targets: [{ id: "remote1", name: "Living Room", host: "192.168.1.30" }] } });
      useTopbarStore.setState({ tier: 4 });
      return <TopRightControls />;
    },
    nyit: ["btn-top-more"],
    belul: '[data-testid="top-more-menu"]',
  },
];

// A nyelvi almenü (menu-language-trigger) jsdom-ban kattintásra nem nyílik meg; a nyelvválasztást a
// topbar-responsive és a theme-toggle teszt fedi.
for (const [trig, menu] of [["menu-target-trigger", "menu-target-submenu"]] as const) {
  FELSOSAV.push({
    fajl: "felsosav",
    nev: `Felső sáv – almenü: ${trig}`,
    felallit: FELSOSAV[2]!.felallit,
    nyit: ["btn-top-more", trig],
    belul: `[data-testid="${menu}"]`,
  });
}

const SAVOK: NezetTerulet[] = [
  {
    fajl: "savok",
    nev: "Sávok – távoli gép, lejátszó hibája, összeomlás, kettős telepítés, terhelés",
    felallit: () => {
      alap({
        app: { activeTargetId: "remote1", targets: [{ id: "remote1", name: "Living Room", host: "192.168.1.30" }] },
        streamer: { target: { id: "tv1", name: "Living Room TV", status: "error", error: "unreachable", volume: null, muted: null } },
        sys: {
          lastStatus: {
            sr: 96000,
            platform: "linux",
            dspActive: true,
            error_report: { has_previous: true },
            dualInstall: { other: "/opt/aqulify-old", removeCmd: "sudo dnf remove aqulify-old" },
            loadAdvisor: { warn: true, step: "buffer", recentUnderruns: 3 },
          },
        },
      });
      return <GlobalBanners />;
    },
  },
  {
    fajl: "savok",
    nev: "Sávok – terhelés visszavonása",
    felallit: () => {
      alap();
      useSystemStore.setState({ laUndoSnapshot: { ...useSystemStore.getState().audioOpts } });
      return <GlobalBanners />;
    },
  },
  {
    fajl: "savok",
    nev: "Sávok – első indítás hibajelentés",
    felallit: () => {
      alap({ app: { audioOpts: { type: "audio_opts" } }, sys: { audioOpts: { ...INITIAL.sys.audioOpts, errorReportsAsked: false } } });
      return <GlobalBanners />;
    },
  },
  {
    fajl: "savok",
    nev: "Sávok – Windows APO",
    felallit: () => {
      alap({
        sys: { lastStatus: { sr: 48000, platform: "windows", dspActive: false, pluginExpected: true, dspState: "notLoaded", apoConfigurator: true } },
      });
      (window as unknown as { aetherOpenApoConfigurator?: () => boolean }).aetherOpenApoConfigurator = () => {
        rogzito.sideEffects++;
        return true;
      };
      return <GlobalBanners />;
    },
  },
  {
    fajl: "savok",
    nev: "Sávok – motor nem elérhető",
    felallit: () => {
      alap({ app: { connectionPhase: "disconnected" } });
      return <GlobalBanners />;
    },
    ido: 1000,
  },
];

const NEZETEK: Record<string, NezetTerulet[]> = {
  zenetar: ZENETAR,
  mostszol: MOSTSZOL,
  eszkozok: ESZKOZOK,
  beallitasok: BEALLITASOK,
  ablakok: ABLAKOK,
  felsosav: FELSOSAV,
  savok: SAVOK,
};
const MIND = Object.values(NEZETEK).flat();
const LELTAR: Leltar = Object.assign({}, ...Object.keys(NEZETEK).map((n) => leltarBetolt(`${n}-leltar.json`)));

// ------------------------------------------------------------------ a tesztek

// Egy terület bejárása gyors gépen is 2–4 s, terhelt vagy lassú (CI-) gépen az alapértelmezett 5 s fölé megy. A korlát csak
// az elakadást fogja meg.
vi.setConfig({ testTimeout: 30_000 });

const eredmenyek = new Map<string, Eredmeny>();
let walkMs = 0;

beforeAll(() => {
  bejaroElokeszit();
  const t0 = performance.now();
  for (const t of MIND) eredmenyek.set(t.nev, walk(t, LELTAR));
  walkMs = performance.now() - t0;
}, 300_000);

afterAll(() => {
  bejaroLezar();
  if (JAVASLAT) {
    for (const [n, ts] of Object.entries(NEZETEK)) javaslatKiir(`${n}-leltar.javaslat.json`, ts, LELTAR, eredmenyek);
  }
});

describe.runIf(JAVASLAT)("Tesztkör 3: leltárjavaslat (csak kézi futtatásra)", () => {
  it("a javaslat minden területre elkészült", () => {
    expect(eredmenyek.size).toBe(MIND.length);
  });
});

describe.skipIf(JAVASLAT)("Tesztkör 3: a többi nézet felület-bejárása", () => {
  for (const t of MIND) {
    it(`${t.nev}: minden vezérlő a leltár szerint működik`, () => {
      const r = eredmenyek.get(t.nev)!;
      expect(r.kulcsok.length, "a területen nincs egyetlen vezérlő sem").toBeGreaterThan(0);
      expect(r.hibak, `${t.nev}:\n${r.hibak.join("\n")}`).toEqual([]);
    });
  }

  it("a bejárás nem üres, és minden kiment üzenetet ismer a motor", () => {
    const all = [...eredmenyek.values()];
    const kulcs = all.reduce((n, r) => n + r.kulcsok.length, 0);
    const nyomva = all.reduce((n, r) => n + r.megnyomva, 0);
    const tipusok = new Set(all.flatMap((r) => r.uzenetek.map((m) => m.type)));
    const nezetenkent = Object.entries(NEZETEK)
      .map(([n, ts]) => `${n}: ${ts.reduce((s, t) => s + (eredmenyek.get(t.nev)?.kulcsok.length ?? 0), 0)}`)
      .join(", ");
    console.info(`[tesztkör 3] ${MIND.length} terület, ${kulcs} vezérlő, ${nyomva} megnyomva, ${tipusok.size} üzenettípus, ${Math.round(walkMs)} ms\n[tesztkör 3] nézetenként: ${nezetenkent}\n[tesztkör 3] üzenettípusok: ${[...tipusok].sort().join(", ")}`);
    expect(kulcs).toBeGreaterThanOrEqual(200);
    for (const ty of tipusok) expect(engineProblems(ty, []), ty).toEqual([]);
  });
});

// ------------------------------------------------------------------ a javított hibák (J2) és a döntések

/** Egy egyszeri terület a külön esetekhez (a bejárás nélkül). */
function egy(nev: string, felallit: () => ReactNode, extra: Partial<Terulet> = {}): Terulet {
  return { nev, felallit, ...extra };
}
const testid = (id: string) => document.querySelector(`[data-testid="${id}"]`);
const toastok = () => useSystemStore.getState().toasts.map((x) => x.text);
const STREAMER_CEL = { id: "d1", name: "Living Room Renderer", status: "playing", error: "", volume: null, muted: null };

/**
 * Az S3-ban talált hibák (F16, F25, F26, F9, F17, F18, F21) a J2 javítás után sima esetként, és a tulajdonos két
 * döntése (F11: marad; F23: üresen, magyarázattal). Új ismert hibánál a leltárban `ismertHiba` jelölés, és külön
 * `it.fails` eset kell; ha kijavítják, az eset megbukik, és sima esetté kell átírni.
 */
describe.skipIf(JAVASLAT)("Tesztkör 3: a javított hibák és a döntések", () => {
  const ismert = (id: string) => [...eredmenyek.values()].flatMap((r) => r.ismert[id] ?? []);

  beforeEach(() => useSystemStore.setState({ toasts: [] }));
  afterAll(() => unmount());

  it("a leltárban nincs ismertHiba jelölés, és a bejárás sem gyűjtött ilyet", () => {
    const ids = new Set<string>();
    for (const sorok of Object.values(LELTAR)) {
      for (const s of Object.values(sorok)) if (s.ismertHiba) ids.add(s.ismertHiba.split(":")[0]!.trim());
    }
    expect([...ids]).toEqual([]);
    expect(ismert("F16")).toEqual([]);
  });

  it("F16: a kiválasztott lejátszó „Lejátszás itt” gombja másodszorra visszavált erre a gépre (streamer_select {id:\"\"})", () => {
    mount(
      egy("F16", () => {
        const n = beallitas("output", { streamers: STREAMERS })();
        useStreamerStore.setState({ target: { ...STREAMER_CEL } as never });
        return n;
      })
    );
    try {
      const btn = testid("btn-streamer-play-here")!;
      expect(btn.getAttribute("aria-pressed")).toBe("true");
      click(btn);
      expect(sent.filter((m) => m.type === "streamer_select")).toEqual([{ type: "streamer_select", id: "", mode: "file" }]);
      expect(engineProblems("streamer_select", ["id", "mode"])).toEqual([]);
    } finally {
      unmount();
    }
  });

  it("F25: ha az Equalizer APO beállítója nem nyílik meg, figyelmeztetés jelenik meg; ha megnyílik, nem", async () => {
    const t = SAVOK.find((x) => x.nev === "Sávok – Windows APO")!;
    for (const nyilt of [false, true]) {
      useSystemStore.setState({ toasts: [] });
      mount(
        egy("F25", () => {
          const n = t.felallit();
          (window as unknown as { aetherOpenApoConfigurator?: () => boolean }).aetherOpenApoConfigurator = () => nyilt;
          return n;
        })
      );
      try {
        click(testid("btn-open-apo-config")!);
        await act(async () => {
          await Promise.resolve();
          await Promise.resolve();
        });
        const vart = translateNyelven("engine.apoConfiguratorFailed");
        if (nyilt) expect(toastok()).not.toContain(vart);
        else expect(toastok()).toContain(vart);
      } finally {
        unmount();
      }
    }
  });

  it("F26: a sikertelen rádióműveletről (radio_result ok:false) a felhasználó lefordított üzenetet kap", () => {
    mount(egy("F26", zenetar("radio", RADIO_ALLAPOT)));
    try {
      act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_result", ok: false, error: "remote" } as never));
      tick();
      expect(toastok()).toEqual([translateNyelven("lib.error").replace("{e}", translateNyelven("lib.r_remote"))]);
      // Ismeretlen kódnál általános szöveg a kóddal, nem nyers kulcs (F18)
      act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_result", ok: false, error: "proxy" } as never));
      tick();
      expect(toastok().at(-1)).toContain("proxy");
      expect(toastok().join("\n")).not.toContain("lib.r_");
    } finally {
      unmount();
    }
  });

  it("rádiótörlés: Továbbiak → Törlés → megerősítés → radio_remove {id}; a motor frissített listája után a csempe eltűnik", () => {
    mount(egy("rádiótörlés", zenetar("radio", RADIO_ALLAPOT)));
    try {
      const sor = testid("radio-row-r1")!;
      expect(sor).not.toBeNull();
      // A törlés a csempe „Továbbiak” menüjében van (az elfogadott rajz szerint), a menü pontja nyitja a megerősítést
      click(sor.querySelector('button[aria-label="Továbbiak"]')!);
      const kuka = Array.from(document.querySelectorAll(`${MENU} [role=menuitem]`)).find((m) => m.textContent?.trim() === "Törlés")!;
      expect(kuka).toBeDefined();
      click(kuka);
      // Csak a megerősítés után megy ki üzenet
      expect(sent.filter((m) => m.type === "radio_remove")).toEqual([]);
      const ablak = document.querySelector(MEGEROSITO)!;
      expect(ablak.textContent).toContain("Radio One");
      const ok = Array.from(ablak.querySelectorAll("button")).find((b) => b.textContent?.trim() === "Törlés")!;
      click(ok);
      expect(sent.filter((m) => m.type === "radio_remove")).toEqual([{ type: "radio_remove", id: "r1" }]);
      expect(engineProblems("radio_remove", ["id"])).toEqual([]);
      expect(document.querySelector(MEGEROSITO)).toBeNull();
      // A motor válasza a kérőnek: a frissített lista (radio_bridge.hpp: store.listJson(), type "radio")
      act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio", rev: 2, catalog: false, items: [RADIO[1]] } as never));
      tick();
      expect(testid("radio-row-r1")).toBeNull();
      expect(testid("radio-row-r2")).not.toBeNull();
    } finally {
      unmount();
    }
  });

  // F11 (a tulajdonos döntése: marad): a „Lejátszás” sorrendben játszik, a „Keverve” keverve
  it("F11: a „Lejátszás” sorrendben indít (queue_shuffle {on:false}), a „Keverve” keverve (on:true), bekapcsolt keverésnél is", () => {
    for (const [gomb, on] of [["btn-album-play", false], ["btn-album-shuffle", true]] as const) {
      mount(egy("F11", zenetar("albums", { albums: ALBUMS, albumsTotal: 2, currentAlbum: ALBUM_DETAIL, queueShuffle: true })));
      try {
        const el =
          testid(gomb) ??
          Array.from(document.querySelectorAll("button")).find((b) => b.textContent?.trim() === "Keverve")!;
        click(el);
        expect(sent.map((m) => m.type), gomb).toEqual(["queue_shuffle", "queue_play"]);
        expect(sent[0], gomb).toEqual({ type: "queue_shuffle", on });
      } finally {
        unmount();
      }
    }
  });

  // F23 (a tulajdonos döntése: üresen, magyarázattal): a mentett érték nem változik, kizárólagos módban visszajön
  it("F23: kizárólagos mód nélkül a DoP jelölője üres és letiltott, magyarázattal; a mentett érték megmarad", () => {
    mount(egy("F23", beallitas("player", { audioOpts: { ...INITIAL.sys.audioOpts, ...AUDIO_OPTS, exclusive: false, dsdDop: true } })));
    try {
      const chk = testid("ao-dsd-dop-chk") as HTMLInputElement;
      expect(chk.checked).toBe(false);
      expect(chk.disabled).toBe(true);
      expect(testid("ao-dsd-dop-needs-exclusive")!.textContent).toBe(translateNyelven("ao.dsdDopNeedsExclusive"));
      expect(useSystemStore.getState().audioOpts.dsdDop).toBe(true);
      expect(sent).toEqual([]);
      // Kizárólagos mód vissza: a DoP újra bejelölve, a magyarázat eltűnik
      click(testid("ao-exclusive-chk")!);
      expect(sent.at(-1)).toMatchObject({ type: "set_audio_opts", opts: { exclusive: true, dsdDop: true } });
      expect((testid("ao-dsd-dop-chk") as HTMLInputElement).checked).toBe(true);
      expect(testid("ao-dsd-dop-needs-exclusive")).toBeNull();
    } finally {
      unmount();
    }
  });

  it("F9: az élő korlát felirata a motor által küldött korlátot (liveCapMs) írja ki", () => {
    mount(
      egy("F9", () => {
        alap({
          dsp: {
            quality: {
              tier: "custom",
              undo: false,
              liveCapMs: 45,
              live: { ms: 40, overrides: ["eq"], modes: { eq: 0, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
              player: { ms: 25, ownChain: true, modes: { eq: 2, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 } },
              notImplemented: [],
            },
          },
        });
        return <QualityNote id="eq" />;
      })
    );
    try {
      const txt = testid("quality-note-eq")!.textContent ?? "";
      expect(txt).toContain("45 ms");
      expect(txt).not.toContain("30");
    } finally {
      unmount();
    }
  });

  it("F18: ismeretlen rádióhiba-kódnál általános szöveg látszik a kóddal, nem nyers fordítási kulcs", () => {
    mount(egy("F18", zenetar("radio", { ...RADIO_ALLAPOT, radioStatus: { state: "error", station: "r1", error: "proxy" } })));
    try {
      const txt = testid("radio-row-r1")!.textContent ?? "";
      expect(txt).not.toContain("lib.r_");
      expect(txt).toContain(translateNyelven("lib.r_other").replace("{e}", "proxy"));
    } finally {
      unmount();
    }
  });

  it("F17: a zenei mappák „Mentve” üzenete csak a motor válasza (library a mappákkal) után jelenik meg; elutasításnál figyelmeztetés", () => {
    for (const valasz of ["ok", "remote"] as const) {
      useSystemStore.setState({ toasts: [] });
      mount(egy("F17", ablak("libraryRoots")));
      try {
        click(testid("btn-library-roots-save")!);
        expect(sent.map((m) => m.type)).toContain("library_set_roots");
        expect(toastok(), "a motor válasza előtt").toEqual([]);
        // Más library üzenet (mappák nélkül, pl. a bejárás állapota) nem igazolja a mentést
        act(() => usePlayerStore.getState().ingestServerMessage({ type: "library", scanning: true } as never));
        expect(toastok()).toEqual([]);
        act(() =>
          usePlayerStore
            .getState()
            .ingestServerMessage(
              (valasz === "ok"
                ? { type: "library", rev: 3, roots: ["/home/user/Music"], tracks: 2 }
                : { type: "library_error", error: "remote" }) as never
            )
        );
        const sz = useSystemStore.getState().toasts;
        expect(sz.length, valasz).toBe(1);
        expect(sz[0]!.kind, valasz).toBe(valasz === "ok" ? "ok" : "warn");
        // Egy mentésre egy üzenet: a következő library üzenet már nem ad újat
        act(() => usePlayerStore.getState().ingestServerMessage({ type: "library", rev: 4, roots: ["/home/user/Music"] } as never));
        expect(useSystemStore.getState().toasts.length).toBe(1);
      } finally {
        unmount();
      }
    }
  });

  it("F17: az automatikus profil „Mentve” üzenete csak a motor válasza (auto_profile_config) után jelenik meg", () => {
    mount(egy("F17 profil", ablak("autoProfile")));
    try {
      const mentes = testid("dialog-autoprofile")!.querySelector('button[type="submit"]')!;
      click(mentes);
      expect(sent.map((m) => m.type)).toContain("set_auto_profile_config");
      expect(toastok()).toEqual([]);
      act(() =>
        useToolsStore.getState().ingestServerMessage({
          type: "auto_profile_config",
          enabled: false,
          mappings: { headphones: "", speakers: "", usb_dac: "", bluetooth: "" },
          devices: {},
        } as never)
      );
      expect(useSystemStore.getState().toasts.map((x) => x.kind)).toEqual(["ok"]);
    } finally {
      unmount();
    }
  });

  it("F21: lejátszó képesség (caps.player) nélkül a beépített lejátszó beállításai letiltva, magyarázattal", () => {
    mount(egy("F21", beallitas("player", { audioCaps: { ...AUDIO_CAPS, player: false } })));
    try {
      for (const id of ["ao-rg-select", "ao-rg-preamp", "ao-rg-clip", "ao-preload"]) {
        expect((testid(id) as HTMLInputElement).disabled, id).toBe(true);
      }
      expect(testid("ao-player-unavailable")!.textContent).toBe(translateNyelven("ao.noPlayerHint"));
      // A zenei mappák gombja nem a lejátszó képességétől függ
      expect((testid("btn-player-library-roots") as HTMLButtonElement).disabled).toBe(false);
    } finally {
      unmount();
    }
    // A Terhelés-kártyán lévő ao-load-advisor szintén tiltott caps.player nélkül
    mount(egy("F21 rate", beallitas("rate", { audioCaps: { ...AUDIO_CAPS, player: false } })));
    try {
      expect((testid("ao-load-advisor") as HTMLInputElement).disabled, "ao-load-advisor").toBe(true);
    } finally {
      unmount();
    }
    // Képességgel nincs magyarázat, és a választás kimegy
    mount(egy("F21 képességgel", beallitas("player")));
    try {
      expect(testid("ao-player-unavailable")).toBeNull();
      setValue(testid("ao-rg-select") as HTMLSelectElement, "album");
      expect(sent.find((x) => x.type === "set_audio_opts")).toMatchObject({ opts: { replayGain: "album" } });
    } finally {
      unmount();
    }
  });
});

/** A fordítási kulcs szövege a futó nyelven (a toast összevetéséhez). */
function translateNyelven(key: string): string {
  return translate(NYELV, key);
}

// ------------------------------------------------------------------ angol futás

/** Az angol felületen megengedett nem angol szöveg: a tesztadat és a nyelvek saját neve. */
const ENGEDETT = [...HANG_TESZTADAT, ...LANG_LIST.map((l) => l.nativeName)];

describe.skipIf(JAVASLAT)("Tesztkör 3: angol nyelvű futás (minden terület, a Hang nézeté is)", () => {
  beforeAll(() => {
    NYELV = "en";
  });
  afterAll(() => {
    NYELV = "hu";
    unmount();
  });

  // Az Általános fül nyelvválasztója (settings-lang-select) és a felső sávé (top-lang-select) helyesen átvált egy másik
  // nyelvre: ott magyar szöveg várható. (A működésüket a magyar bejárás és a theme-toggle teszt ellenőrzi.)
  const NYELVVALASZTO: Record<string, string> = {
    "Beállítások – general": "^settings-lang-select$",
    "Felső sáv – a sáv vezérlői": "^top-lang-select$",
  };
  const teruletek: Terulet[] = [...MIND, ...hangTeruletek("en")].map((t) =>
    NYELVVALASZTO[t.nev]
      ? { ...t, kiveve: new RegExp(`${t.kiveve ? `${t.kiveve.source}|` : ""}${NYELVVALASZTO[t.nev]}`) }
      : t
  );
  for (const t of teruletek) {
    it(`${t.nev}: angolul nem marad magyar szöveg vagy nyers kulcs`, () => {
      const r = nyelviBejaras(t, "en", ENGEDETT);
      expect(r.hibak, `${t.nev}:\n${r.hibak.join("\n")}`).toEqual([]);
    });
  }
});
