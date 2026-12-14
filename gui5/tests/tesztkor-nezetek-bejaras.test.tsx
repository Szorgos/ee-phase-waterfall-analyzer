import { act, type ReactNode } from "react";
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { GlobalDialogs } from "@/components/dialogs/GlobalDialogs";
import { GlobalBanners } from "@/components/GlobalBanners";
import { PlayerBar } from "@/components/PlayerBar";
import { TopRightControls } from "@/components/TopRightControls";
import { LANG_LIST, translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore, type ActiveModalId } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useTopbarStore } from "@/store/topbarStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { buildSettingsViewSlots, type SettingsTabId } from "@/views/SettingsView";
import { QualityNote } from "@/views/sound/SoundQualityCard";
import { buildToolsViewSlots } from "@/views/ToolsView";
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
  useTopbarStore.setState({ ...INITIAL.topbar, tier: 0 } as never, true);
}

// ------------------------------------------------------------------ területek

interface NezetTerulet extends Terulet {
  /** A leltárfájl neve (nézetenként egy). */
  fajl: string;
}

const POPUP = ".aq-dialog-popup";
const MEGEROSITO = "[role=alertdialog]";

function zenetar(tab: LibrarySubTab, player: object = {}, reszlet: "toolbar" | "stage" = "stage"): () => ReactNode {
  return () => {
    alap({ player: { libTab: tab, ...player } });
    const s = buildLibraryViewSlots();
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
  { fajl: "zenetar", nev: "Rádió – új állomás ablak", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["btn-radio-add"], belul: POPUP, elotolt: ["Radio Three", "https://radio.example/three"] },
  { fajl: "zenetar", nev: "Rádió – szerkesztés ablak", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Cím módosítása"], belul: POPUP },
  { fajl: "zenetar", nev: "Rádió – törlés megerősítése", felallit: zenetar("radio", RADIO_ALLAPOT), nyit: ["button[button]:Törlés"], belul: MEGEROSITO },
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

const ESZKOZOK: NezetTerulet[] = [
  {
    fajl: "eszkozok",
    nev: "Eszközök",
    felallit: () => {
      alap();
      return buildToolsViewSlots().stage;
    },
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
    felallit: FELSOSAV[1]!.felallit,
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

// ------------------------------------------------------------------ jelöltek és ismert hibák

/** Egy egyszeri terület a külön esetekhez (a bejárás nélkül). */
function egy(nev: string, felallit: () => ReactNode, extra: Partial<Terulet> = {}): Terulet {
  return { nev, felallit, ...extra };
}
const testid = (id: string) => document.querySelector(`[data-testid="${id}"]`);
const toastok = () => useSystemStore.getState().toasts.map((x) => x.text);
/**
 * Ismert hiba esete: `it.fails`. Az `AQ_TESZTKOR_HIBAK=1` futás sima `it`-ként futtatja, hogy látsszon: az eset a
 * hibát jelző feltételen bukik meg (és nem egy elromlott előfeltételen, ami az `it.fails`-t hamisan zöldre vinné).
 */
const hibaEset = process.env.AQ_TESZTKOR_HIBAK ? it : it.fails;
const STREAMER_CEL ={ id: "d1", name: "Living Room Renderer", status: "playing", error: "", volume: null, muted: null };

/**
 * A terv jelöltjei (F9, F11, F16, F17, F18, F21, F23) és az S3-ban talált új hibák (F25, F26). Az ismert hiba
 * `it.fails` esetként áll: ha kijavítják, az eset megbukik, és sima esetté kell átírni (a leltár `ismertHiba`
 * jelölésével együtt). A „ma így van” esetek a vitatott viselkedést rögzítik; ezekről a tulajdonos dönt.
 */
describe.skipIf(JAVASLAT)("Tesztkör 3: jelöltek és ismert hibák", () => {
  const ismert = (id: string) => [...eredmenyek.values()].flatMap((r) => r.ismert[id] ?? []);

  afterAll(() => unmount());

  it("a leltár ismertHiba jelölései: csak az F16, és a bejárás meg is találta", () => {
    const ids = new Set<string>();
    for (const sorok of Object.values(LELTAR)) {
      for (const s of Object.values(sorok)) if (s.ismertHiba) ids.add(s.ismertHiba.split(":")[0]!.trim());
    }
    expect([...ids]).toEqual(["F16"]);
    expect(ismert("F16").length).toBeGreaterThan(0);
  });

  // F16: a hálózati lejátszó „Lejátszás itt” gombja aria-pressed kapcsolóként jelenik meg, de nem kapcsolható ki
  hibaEset("F16: a kiválasztott lejátszó „Lejátszás itt” gombja másodszorra visszakapcsol erre a gépre", () => {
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
      expect(sent.some((m) => m.type === "streamer_select" && m.id === "")).toBe(true);
    } finally {
      unmount();
    }
  });

  // F25 (új, S3): az openApoConfigurator aszinkron (Promise<boolean>), a GlobalBanners szinkron igaznak veszi,
  // ezért a sikertelen megnyitásról szóló figyelmeztetés soha nem jelenik meg (GlobalBanners.tsx handleOpenApo).
  hibaEset("F25: ha az Equalizer APO beállítója nem nyílik meg, figyelmeztetés jelenik meg", async () => {
    const t = SAVOK.find((x) => x.nev === "Sávok – Windows APO")!;
    mount(
      egy("F25", () => {
        const n = t.felallit();
        (window as unknown as { aetherOpenApoConfigurator?: () => boolean }).aetherOpenApoConfigurator = () => false;
        return n;
      })
    );
    try {
      click(testid("btn-open-apo-config")!);
      await act(async () => {
        await Promise.resolve();
        await Promise.resolve();
      });
      expect(toastok()).toContain(translateNyelven("engine.apoConfiguratorFailed"));
    } finally {
      unmount();
    }
  });

  // F26 (új, S3): a motor a sikertelen rádióműveletre `radio_result {ok:false, error}` választ küld
  // (radio_bridge.hpp), de a gui5 ezt az üzenetet nem kezeli: a hiba (pl. távoli, nem admin kliensnél) néma marad.
  // A régi felület kezeli (gui_player.js: radio_result -> toast).
  hibaEset("F26: a sikertelen rádióállomás-törlésről (radio_result ok:false) a felhasználó üzenetet kap", () => {
    mount(egy("F26", zenetar("radio", RADIO_ALLAPOT)));
    try {
      act(() => usePlayerStore.getState().ingestServerMessage({ type: "radio_result", ok: false, error: "remote" } as never));
      tick();
      expect(toastok().length).toBeGreaterThan(0);
    } finally {
      unmount();
    }
  });

  it("rádiótörlés: kuka → megerősítés → radio_remove {id}; a motor frissített listája után a sor eltűnik", () => {
    mount(egy("rádiótörlés", zenetar("radio", RADIO_ALLAPOT)));
    try {
      const sor = testid("radio-row-r1")!;
      expect(sor).not.toBeNull();
      const kuka = sor.querySelector('button[aria-label="Törlés"]')!;
      expect(kuka).not.toBeNull();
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

  // F11 (ma így van, a tulajdonos dönt): a sima „Lejátszás” kikapcsolja a sor keverését
  it("F11 (ma így van): a sima Lejátszás a queue_play előtt queue_shuffle {on:false}-t küld, bekapcsolt keverésnél is", () => {
    mount(egy("F11", zenetar("albums", { albums: ALBUMS, albumsTotal: 2, currentAlbum: ALBUM_DETAIL, queueShuffle: true })));
    try {
      click(testid("btn-album-play")!);
      expect(sent.map((m) => m.type)).toEqual(["queue_shuffle", "queue_play"]);
      expect(sent[0]).toEqual({ type: "queue_shuffle", on: false });
    } finally {
      unmount();
    }
  });

  // F23 (ma így van): a kizárólagos mód kikapcsolása után a DoP jelölője bejelölve, letiltva marad; a motor csak
  // kizárólagos módban használja (exclusive && dsdDop), tehát hatása nincs, csak a jelölő félrevezető.
  it("F23 (ma így van): kizárólagos mód nélkül a DoP jelölője bejelölve és letiltva látszik", () => {
    mount(egy("F23", beallitas("player", { audioOpts: { ...INITIAL.sys.audioOpts, ...AUDIO_OPTS, exclusive: false, dsdDop: true } })));
    try {
      const chk = testid("ao-dsd-dop-chk") as HTMLInputElement;
      expect(chk.checked).toBe(true);
      expect(chk.disabled).toBe(true);
    } finally {
      unmount();
    }
  });

  // F9: a felirat a fix „30 ms”-ot írja, miközben a motor a valódi korlátot küldi (quality.liveCapMs, 10–60 ms)
  hibaEset("F9: az élő korlát felirata a motor által küldött korlátot (liveCapMs) írja ki", () => {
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
      expect(txt).toContain("45");
    } finally {
      unmount();
    }
  });

  // F18: ismeretlen rádióhiba-kódnál a nyers fordítási kulcs látszik („lib.r_<kód>”), mert a translate a kulcsot
  // adja vissza, és a `|| err` tartalék így soha nem fut le (RadioPane.tsx statusTextFor és a keresési hiba).
  hibaEset("F18: ismeretlen rádióhiba-kódnál nem látszik nyers fordítási kulcs", () => {
    mount(egy("F18", zenetar("radio", { ...RADIO_ALLAPOT, radioStatus: { state: "error", station: "r1", error: "proxy" } })));
    try {
      expect(testid("radio-row-r1")!.textContent).not.toContain("lib.r_");
    } finally {
      unmount();
    }
  });

  // F17: a mentés sikerüzenete a motor visszaigazolása előtt megjelenik (LibraryRootsDialog, AutoProfileDialog)
  hibaEset("F17: a zenei mappák mentésének sikerüzenete csak a motor visszaigazolása után jelenik meg", () => {
    mount(egy("F17", ablak("libraryRoots")));
    try {
      useSystemStore.setState({ toasts: [] });
      click(testid("btn-library-roots-save")!);
      expect(sent.length).toBeGreaterThan(0);
      expect(toastok()).toEqual([]);
    } finally {
      unmount();
    }
  });

  // F21: a ReplayGain-mezők caps.player nélkül is látszanak, de a választás nem megy ki (buildAudioOptsPayload eldobja)
  hibaEset("F21: lejátszó képesség (caps.player) nélkül a ReplayGain-választó nem látszik, vagy a választás kimegy", () => {
    mount(egy("F21", beallitas("player", { audioCaps: { ...AUDIO_CAPS, player: false } })));
    try {
      const sel = testid("ao-rg-select") as HTMLSelectElement | null;
      if (sel) {
        setValue(sel, "album");
        const m = sent.find((x) => x.type === "set_audio_opts") as { opts?: { replayGain?: string } } | undefined;
        expect(m?.opts?.replayGain).toBe("album");
      }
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

  // Az Általános fül nyelvválasztója (select#2) helyesen átvált egy másik nyelvre: ott magyar szöveg várható
  const NYELVVALASZTO = "^settings-tab-general>select#2$";
  const teruletek: Terulet[] = [...MIND, ...hangTeruletek("en")].map((t) =>
    t.nev === "Beállítások – general" ? { ...t, kiveve: new RegExp(`${t.kiveve ? `${t.kiveve.source}|` : ""}${NYELVVALASZTO}`) } : t
  );
  for (const t of teruletek) {
    it(`${t.nev}: angolul nem marad magyar szöveg vagy nyers kulcs`, () => {
      const r = nyelviBejaras(t, "en", ENGEDETT);
      expect(r.hibak, `${t.nev}:\n${r.hibak.join("\n")}`).toEqual([]);
    });
  }
});
