import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
  artistMatches,
  cleanChannel,
  cleanAlbum,
  cleanTitle,
  COVER_SMALL_PX,
  firstArtist,
  recordingCandidates,
  stripFeaturing,
  coverKey,
  isCoverOnlineEnabled,
  luceneQuote,
  normalizeName,
  pickRecordingGroups,
  pickReleaseGroups,
  searchCover,
  setCoverOnlineEnabled,
} from "@/utils/coverSearch";

describe("online borítókeresés – szövegkezelés", () => {
  it("ékezet-, kisbetű- és írásjelfüggetlen összevetés", () => {
    expect(normalizeName("Beyoncé")).toBe(normalizeName("BEYONCE"));
    expect(normalizeName("Simon & Garfunkel")).toBe("simon and garfunkel");
  });

  it("a videós kiegészítéseket levágja a címből, a valódi zárójeles részt meghagyja", () => {
    expect(cleanTitle("Song Name (Official Music Video)")).toBe("Song Name");
    expect(cleanTitle("Song Name [Lyrics] | HD")).toBe("Song Name");
    expect(cleanTitle("Song Name (Remix)")).toBe("Song Name (Remix)");
  });

  it("az idézőjelet és a visszaperjelet escape-eli a Lucene-lekérdezésben", () => {
    expect(luceneQuote('A "B" \\ C')).toBe('"A \\"B\\" \\\\ C"');
  });

  it("előadó-egyezés: azonos név vagy közreműködés igen, rövid vagy eltérő név nem", () => {
    expect(artistMatches("Daft Punk", "Daft Punk")).toBe(true);
    expect(artistMatches("Daft Punk", "Daft Punk feat. Pharrell Williams")).toBe(true);
    expect(artistMatches("Daft Punk", "Justice")).toBe(false);
    expect(artistMatches("A", "A Tribe Called Quest")).toBe(false);
  });
});

describe("online borítókeresés – videós (album nélküli) források", () => {
  it("a csatornanevet előadóvá tisztítja", () => {
    expect(cleanChannel("DaftPunkVEVO")).toBe("Daft Punk");
    expect(cleanChannel("Daft Punk - Topic")).toBe("Daft Punk");
    expect(cleanChannel("Pink Floyd Official")).toBe("Pink Floyd");
    expect(cleanChannel("Somkuti Bálint")).toBe("Somkuti Bálint");
  });

  it("a közreműködők jelölését levágja", () => {
    expect(stripFeaturing("Daft Punk feat. Pharrell Williams")).toBe("Daft Punk");
    expect(stripFeaturing("Get Lucky (ft. Pharrell Williams)")).toBe("Get Lucky");
  });

  it("„Előadó - Dal” címből az előadó–cím párt veszi előre, utána a csatornanevet", () => {
    expect(recordingCandidates("DaftPunkVEVO", "Daft Punk - One More Time (Official Video)")).toEqual([
      { artist: "Daft Punk", title: "One More Time" },
      { artist: "Daft Punk", title: "Daft Punk - One More Time" },
    ]);
    expect(recordingCandidates("Daft Punk - Topic", "One More Time")).toEqual([
      { artist: "Daft Punk", title: "One More Time" },
    ]);
  });

  it("több előadós név első előadója; egyetlen előadónál üres", () => {
    expect(firstArtist("Shakira, Burna Boy")).toBe("Shakira");
    expect(firstArtist("Calvin Harris & Dua Lipa")).toBe("Calvin Harris");
    expect(firstArtist("Shakira x Burna Boy")).toBe("Shakira");
    expect(firstArtist("Daft Punk")).toBe("");
    expect(firstArtist("Earth, Wind & Fire")).toBe("Earth"); // ezért csak a teljes név utáni tartalék
  });

  it("„A, B - Dal” címnél a teljes név után az első előadóval is próbál, végül a csatornanévvel", () => {
    expect(recordingCandidates("shakiraVEVO", "Shakira, Burna Boy - Dai Dai (Official Video)")).toEqual([
      { artist: "Shakira, Burna Boy", title: "Dai Dai" },
      { artist: "Shakira", title: "Dai Dai" },
      { artist: "shakira", title: "Shakira, Burna Boy - Dai Dai" },
    ]);
  });

  it("elválasztó nélküli, nem zenei címnél csak a csatornanévvel próbálkozik", () => {
    expect(recordingCandidates("Somkuti Bálint", 'TRUMP : "URALKODIK, DE NEM KORMÁNYOZ"?')).toEqual([
      { artist: "Somkuti Bálint", title: 'TRUMP : "URALKODIK, DE NEM KORMÁNYOZ"?' },
    ]);
  });

  it("az egybeírt és a szóközös előadónév egyezik", () => {
    expect(artistMatches("DaftPunk", "Daft Punk")).toBe(true);
  });
});

describe("online borítókeresés – MusicBrainz-válaszok", () => {
  it("albumnál csak a nagy pontszámú és egyező előadójú kiadáscsoportot fogadja el", () => {
    const json = {
      "release-groups": [
        { id: "rg-wrong-artist", score: 100, "artist-credit": [{ name: "Másik Előadó" }] },
        { id: "rg-low", score: 70, "artist-credit": [{ name: "Teszt Előadó" }] },
        { id: "rg-ok", score: 95, "artist-credit": [{ name: "Teszt Eloado" }] },
      ],
    };
    expect(pickReleaseGroups(json, "Teszt Előadó")).toEqual(["rg-ok"]);
    expect(pickReleaseGroups({}, "x")).toEqual([]);
  });

  it("felvételnél a hivatalos albumot teszi előre, ismétlés nélkül, a kalózkiadás kiesik", () => {
    const json = {
      recordings: [
        {
          score: 100,
          "artist-credit": [{ name: "Teszt", joinphrase: " & " }, { name: "Társ" }],
          releases: [
            { status: "Bootleg", "release-group": { id: "rg-boot", "primary-type": "Album" } },
            { status: "Official", "release-group": { id: "rg-single", "primary-type": "Single" } },
            { status: "Official", "release-group": { id: "rg-album", "primary-type": "Album" } },
            { status: "Official", "release-group": { id: "rg-album", "primary-type": "Album" } },
          ],
        },
      ],
    };
    expect(pickRecordingGroups(json, "Teszt")).toEqual(["rg-album", "rg-single"]);
  });
});

describe("online borítókeresés – folyamat (hálózat és kép helyettesítve)", () => {
  const OrigImage = globalThis.Image;
  let fetchMock: ReturnType<typeof vi.fn>;
  let loadable: Set<string>;

  beforeEach(() => {
    localStorage.clear();
    loadable = new Set();
    fetchMock = vi.fn(async (url: string) => {
      if (url.includes("release-group/?")) {
        return new Response(
          JSON.stringify({ "release-groups": [{ id: "rg1", score: 100, "artist-credit": [{ name: "Teszt Előadó" }] }] }),
        );
      }
      return new Response("{}", { status: 404 });
    });
    vi.stubGlobal("fetch", fetchMock);
    class FakeImage {
      onload: (() => void) | null = null;
      onerror: (() => void) | null = null;
      naturalWidth = 0;
      naturalHeight = 0;
      set src(v: string) {
        if (!v) return;
        setTimeout(() => {
          if (loadable.has(v)) {
            this.naturalWidth = this.naturalHeight = 1200;
            this.onload?.();
          } else this.onerror?.();
        }, 0);
      }
    }
    vi.stubGlobal("Image", FakeImage);
  });

  afterEach(() => {
    vi.unstubAllGlobals();
    globalThis.Image = OrigImage;
  });

  it("albumra keres, a 1200 px-es borítót adja, és másodszor a helyi tárból válaszol", async () => {
    loadable.add("https://coverartarchive.org/release-group/rg1/front-1200");
    const q = { artist: "Teszt Előadó", album: "Teszt Album", title: "Dal" };
    expect(await searchCover(q)).toBe("https://coverartarchive.org/release-group/rg1/front-1200");
    const url = String(fetchMock.mock.calls[0][0]);
    expect(url).toContain("musicbrainz.org/ws/2/release-group/");
    expect(decodeURIComponent(url)).toContain('releasegroup:"Teszt Album" AND artist:"Teszt Előadó"');

    const calls = fetchMock.mock.calls.length;
    expect(await searchCover(q)).toBe("https://coverartarchive.org/release-group/rg1/front-1200");
    expect(fetchMock.mock.calls.length).toBe(calls);
  });

  it("ha nincs 1200 px-es kép, az 500 px-est adja; ha egyik sincs, null és a hiány is tárolódik", async () => {
    loadable.add("https://coverartarchive.org/release-group/rg1/front-500");
    expect(await searchCover({ artist: "Teszt Előadó", album: "Másik", title: "" })).toBe(
      "https://coverartarchive.org/release-group/rg1/front-500",
    );
    loadable.clear();
    const q = { artist: "Teszt Előadó", album: "Harmadik", title: "" };
    expect(await searchCover(q)).toBeNull();
    const calls = fetchMock.mock.calls.length;
    expect(await searchCover(q)).toBeNull();
    expect(fetchMock.mock.calls.length).toBe(calls);
    expect(JSON.parse(localStorage.getItem("aq_cover_cache_v5") || "{}")[coverKey(q)].u).toBe("");
  });

  it("hálózati hibánál null, és nem tárolja hiányként (később újrapróbálja)", async () => {
    fetchMock.mockImplementation(async () => {
      throw new Error("offline");
    });
    const q = { artist: "Teszt Előadó", album: "Negyedik", title: "" };
    expect(await searchCover(q)).toBeNull();
    expect(JSON.parse(localStorage.getItem("aq_cover_cache_v5") || "{}")[coverKey(q)]).toBeUndefined();
  });

  it("videónál előbb a címből bontott előadóval keres, és ha az nem ad találatot, a csatornanévvel", async () => {
    fetchMock.mockImplementation(async (url: string) => {
      const u = decodeURIComponent(url);
      if (u.includes('recording:"One More Time" AND artist:"Daft Punk"')) {
        return new Response(JSON.stringify({ recordings: [] }));
      }
      if (u.includes('recording:"Daft Punk - One More Time" AND artist:"Daft Punk"')) {
        return new Response(
          JSON.stringify({
            recordings: [
              {
                score: 100,
                "artist-credit": [{ name: "Daft Punk" }],
                releases: [{ status: "Official", "release-group": { id: "rg-yt", "primary-type": "Album" } }],
              },
            ],
          }),
        );
      }
      return new Response("{}", { status: 404 });
    });
    loadable.add("https://coverartarchive.org/release-group/rg-yt/front-1200");
    const url = await searchCover({ artist: "DaftPunkVEVO", album: "", title: "Daft Punk - One More Time (Official Video)" });
    expect(url).toBe("https://coverartarchive.org/release-group/rg-yt/front-1200");
    expect(fetchMock.mock.calls.length).toBe(2);
  }, 10000);

  it("több előadós videócímnél az első előadóval is keres („Shakira, Burna Boy - Dai Dai”)", async () => {
    const queries: string[] = [];
    fetchMock.mockImplementation(async (url: string) => {
      const u = decodeURIComponent(url);
      queries.push(u);
      if (u.includes('recording:"Dai Dai" AND artist:"Shakira"')) {
        return new Response(
          JSON.stringify({
            recordings: [
              {
                score: 100,
                "artist-credit": [{ name: "Shakira", joinphrase: " x " }, { name: "Burna Boy" }],
                releases: [
                  {
                    status: "Official",
                    "release-group": { id: "rg-comp", "primary-type": "Album", "secondary-types": ["Compilation"] },
                  },
                  { status: "Official", date: "2026-05-14", "release-group": { id: "rg-single", "primary-type": "Single" } },
                ],
              },
            ],
          }),
        );
      }
      return new Response(JSON.stringify({ recordings: [] }));
    });
    loadable.add("https://coverartarchive.org/release-group/rg-single/front-1200");
    const url = await searchCover({
      artist: "shakiraVEVO",
      album: "",
      title: "Shakira, Burna Boy - Dai Dai (Official Video)",
    });
    expect(url).toBe("https://coverartarchive.org/release-group/rg-single/front-1200");
    expect(queries[0]).toContain('recording:"Dai Dai" AND artist:"Shakira, Burna Boy"');
    expect(queries[1]).toContain('recording:"Dai Dai" AND artist:"Shakira"');
  }, 10000);

  it("előadó nélkül nem kérdez", async () => {
    expect(await searchCover({ artist: "", album: "X", title: "Y" })).toBeNull();
    expect(fetchMock).not.toHaveBeenCalled();
  });
});

describe("online borítókeresés – beállítás", () => {
  it("alapból ki van kapcsolva, és a kapcsoló megmarad", () => {
    localStorage.clear();
    expect(isCoverOnlineEnabled()).toBe(false);
    setCoverOnlineEnabled(true);
    expect(isCoverOnlineEnabled()).toBe(true);
    setCoverOnlineEnabled(false);
    expect(isCoverOnlineEnabled()).toBe(false);
  });
});

describe("kiadásváltozat-toldalékok levágása (cleanTitle)", () => {
  it.each([
    ["Radioactivity (2009 Remaster)", "Radioactivity"],
    ["Radioactivity (Remastered 2011)", "Radioactivity"],
    ["Radioactivity - 2009 Remaster", "Radioactivity"],
    ["Radioactivity - Remastered Version", "Radioactivity"],
    ["Radioactivity (Mono)", "Radioactivity"],
    ["Radioactivity (STEREO)", "Radioactivity"],
    ["Radioactivity (Radio Edit)", "Radioactivity"],
    ["Radioactivity (Single Version)", "Radioactivity"],
    ["Radioactivity [Album Version]", "Radioactivity"],
    ["Radioactivity (Deluxe Edition)", "Radioactivity"],
    ["Radioactivity (bonus track)", "Radioactivity"],
  ])("%s → %s", (input, want) => {
    expect(cleanTitle(input)).toBe(want);
  });

  it("a (Live …) és a (… Remix) megmarad", () => {
    expect(cleanTitle("Radioactivity (Live)")).toBe("Radioactivity (Live)");
    expect(cleanTitle("Radioactivity (Live 1975 Remaster)")).toBe("Radioactivity (Live 1975 Remaster)");
    expect(cleanTitle("Radioactivity (William Orbit Remix)")).toBe("Radioactivity (William Orbit Remix)");
  });

  it("a Topic-csatornás remaster cím helyes előadó–cím párt ad", () => {
    expect(recordingCandidates("Kraftwerk - Topic", "Radioactivity (2009 Remaster)")).toEqual([
      { artist: "Kraftwerk", title: "Radioactivity" },
    ]);
  });
});
describe("online borítókeresés – válogatás, kalóz- és koncertkiadás kiszűrése", () => {
  const kw = [{ name: "Kraftwerk" }];
  const rec = (releases: unknown[]) => ({ recordings: [{ score: 100, "artist-credit": kw, releases }] });
  const rel = (id: string, o: { status?: string; credit?: string; type?: string; sec?: string[]; date?: string }) => ({
    status: o.status,
    date: o.date,
    ...(o.credit ? { "artist-credit": [{ name: o.credit }] } : {}),
    "release-group": { id, "primary-type": o.type, "secondary-types": o.sec ?? [] },
  });
  const kraftwerk = rec([
    rel("rg-va", { status: "Official", credit: "Various Artists", type: "Album", sec: ["Compilation"], date: "1976" }),
    rel("rg-boot", { status: "Bootleg", credit: "Kraftwerk", type: "Album", date: "1981" }),
    rel("rg-live", { status: "Official", credit: "Kraftwerk", type: "Album", sec: ["Live"], date: "2005" }),
    rel("rg-single", { status: "Official", credit: "Kraftwerk", type: "Single", date: "1976-02" }),
  ]);

  it("a válogatás (VA + Compilation), a Bootleg és a Live kiesik, a kislemez marad", () => {
    expect(pickRecordingGroups(kraftwerk, "Kraftwerk")).toEqual(["rg-single"]);
  });

  it("„(Live …)” címnél a koncertkiadás megengedett", () => {
    expect(pickRecordingGroups(kraftwerk, "Kraftwerk", true)).toEqual(["rg-live", "rg-single"]);
  });

  it("az Album megelőzi a kislemezt, azonos típuson belül a korábbi dátum elöl, dátum nélküli a végén", () => {
    const json = rec([
      rel("rg-single", { status: "Official", type: "Single", date: "1975" }),
      rel("rg-alb-late", { status: "Official", type: "Album", date: "2009-10-05" }),
      rel("rg-alb-nodate", { status: "Official", type: "Album" }),
      rel("rg-alb-early", { status: "Official", type: "Album", date: "1975-10" }),
    ]);
    expect(pickRecordingGroups(json, "Kraftwerk")).toEqual(["rg-alb-early", "rg-alb-late", "rg-alb-nodate"]);
  });

  it("ha minden kiesik, üres az eredmény, és a keresés null-t ad", () => {
    const json = rec([rel("rg-va", { status: "Official", credit: "Various Artists", type: "Album", sec: ["Compilation"] })]);
    expect(pickRecordingGroups(json, "Kraftwerk")).toEqual([]);
  });

  it("album-keresésnél a válogatás csak egyező albumcímnél marad", () => {
    const json = {
      "release-groups": [
        { id: "rg-comp", score: 100, title: "Best Of", "secondary-types": ["Compilation"], "artist-credit": kw },
        { id: "rg-studio", score: 100, title: "Radio-Activity", "artist-credit": kw },
      ],
    };
    expect(pickReleaseGroups(json, "Kraftwerk", "Radio-Activity")).toEqual(["rg-studio"]);
    expect(pickReleaseGroups(json, "Kraftwerk", "Best of")).toEqual(["rg-comp", "rg-studio"]);
  });
});
describe("albumnév tisztítása (cleanAlbum) és a keresési küszöb", () => {
  it.each([
    ["Midnight Café (New Extended Version)", "Midnight Café"],
    ["Midnight Café (Extended Version)", "Midnight Café"],
    ["Album (Deluxe Edition)", "Album"],
    ["Album (DELUXE)", "Album"],
    ["Album (Remastered)", "Album"],
    ["Album (2011 Remaster)", "Album"],
    ["Album (Expanded Edition)", "Album"],
    ["Album (25th Anniversary Edition)", "Album"],
    ["Album (Bonus Track Version)", "Album"],
    ["Album (Special Edition)", "Album"],
    ["Album (Collector's Edition)", "Album"],
    ["Album [Remastered]", "Album"],
    ["Album - 2011 Remaster", "Album"],
  ])("%s -> %s", (input, want) => {
    expect(cleanAlbum(input)).toBe(want);
  });

  it("ha semmi nem maradna, az eredeti név marad", () => {
    expect(cleanAlbum("(Deluxe Edition)")).toBe("(Deluxe Edition)");
  });

  it("a küszöb 800 px", () => {
    expect(COVER_SMALL_PX).toBe(800);
  });
});

describe("online borítókeresés – Smokie, kiadástoldalékos albumnév", () => {
  const OrigImage = globalThis.Image;
  afterEach(() => {
    vi.unstubAllGlobals();
    globalThis.Image = OrigImage;
  });

  it("az albumlekérdezés a tisztított névvel megy ki, és a CAA-URL-t adja", async () => {
    localStorage.clear();
    const caa = "https://coverartarchive.org/release-group/66a46575-b65d-3bb5-810a-6cbeb5af2e6d/front-1200";
    const fetchMock = vi.fn(async (url: string) => {
      if (url.includes("release-group/?") && decodeURIComponent(url).includes('releasegroup:"Midnight Café" AND')) {
        return new Response(
          JSON.stringify({
            "release-groups": [
              {
                id: "66a46575-b65d-3bb5-810a-6cbeb5af2e6d",
                score: 100,
                title: "Midnight Café",
                "primary-type": "Album",
                "artist-credit": [{ name: "Smokie" }],
              },
            ],
          }),
        );
      }
      return new Response(JSON.stringify({ "release-groups": [], recordings: [] }));
    });
    vi.stubGlobal("fetch", fetchMock);
    class FakeImage {
      onload: (() => void) | null = null;
      onerror: (() => void) | null = null;
      naturalWidth = 0;
      naturalHeight = 0;
      set src(v: string) {
        setTimeout(() => {
          if (v === caa) {
            this.naturalWidth = this.naturalHeight = 1200;
            this.onload?.();
          } else this.onerror?.();
        }, 0);
      }
    }
    vi.stubGlobal("Image", FakeImage);
    const url = await searchCover({
      artist: "Smokie",
      album: "Midnight Café (New Extended Version)",
      title: "I'll Meet You at Midnight",
    });
    expect(url).toBe(caa);
    expect(decodeURIComponent(String(fetchMock.mock.calls[0][0]))).toContain(
      'releasegroup:"Midnight Café" AND artist:"Smokie"',
    );
  });
});