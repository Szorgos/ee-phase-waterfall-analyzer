import { useEffect, useMemo } from "react";
import { Check, ChevronLeft, ChevronRight, Globe, Play, Plus, Search, Square } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import RECOMMENDED from "@/data/radioStations.json";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { radioErrorText, usePlayerStore, type RadioSearchHit } from "@/store/playerStore";
import { browseQuery, RADIO_GENRES, useRadioBrowse, type RadioFilter, type RadioGenre } from "@/store/radioBrowseStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { homeCountry } from "@/utils/homeCountry";
import { RadioCover } from "./RadioCover";

export interface RecommendedStation {
  name: string;
  url: string;
  genre: RadioGenre;
  country: string;
  codec: string;
  bitrate: number;
}
const STATIONS = RECOMMENDED as RecommendedStation[];

const TYPE_DELAY_MS = 450;
const RATES = [128, 192, 320];
/** Az országválasztó kínálata (a katalógusban sok állomással jelen lévő országok); a nevük a felület nyelvén jelenik meg. */
const COUNTRIES = (
  "AR AT AU BE BG BR CA CH CL CN CO CZ DE DK EE ES FI FR GB GR HR HU IE IL IN IS IT JP KR LT LU LV MX NL NO NZ PE PL PT RO RS SE SI SK TR UA US ZA"
).split(" ");

/** A katalógus címkéiből a borító mintája; ismeretlennél a „világzene” semleges mintája. */
function genreOfTags(tags: string | undefined): RadioGenre {
  const s = (tags ?? "").toLowerCase();
  return RADIO_GENRES.find((g) => s.includes(g.tag.split(" ")[0]!))?.id ?? "vilag";
}

/**
 * Az adás bitrátája szövegként. A veszteségmentes adásé névleges vagy félrevezető szám (a szerver gyakran egy másik
 * adásáét küldi), ezért FLAC-nál üres. A motor kisbetűvel („flac”), a katalógus nagybetűvel írja a kodeket.
 */
export function bitrateText(codec?: string, bitrate?: number): string {
  return bitrate && codec?.toUpperCase() !== "FLAC" ? `${bitrate} kbps` : "";
}

/** Szól-e (vagy kapcsolódik) ez a cím: a listából indított és a belehallgatott állomásnál is. */
function useLiveUrl(): { url: string; state: string; error: string } {
  const status = usePlayerStore((s) => s.radioStatus);
  const own = usePlayerStore((s) => s.radioItems);
  const url = status.station === "try" ? (status.url ?? "") : (own.find((x) => x.id === status.station)?.url ?? "");
  return { url, state: status.state ?? "idle", error: status.error ?? "" };
}

function StationCard({ item, genre }: { item: RadioSearchHit; genre: RadioGenre }) {
  const lang = useAppStore((s) => s.lang);
  const ownId = usePlayerStore((s) => s.radioItems.find((x) => x.url === item.url)?.id);
  const { playRadio, tryRadio, stopRadio, addRadioStation } = usePlayerStore.getState();
  const showToast = useSystemStore((s) => s.showToast);
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const live = useLiveUrl();
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const mine = live.url !== "" && live.url === item.url;
  const on = mine && ["playing", "connecting", "buffering", "reconnecting"].includes(live.state);
  const note = mine && live.state === "error" ? radioErrorText(lang, live.error) : on && live.state !== "playing" ? t(`lib.rs_${live.state}`) : "";
  const meta = [item.codec, bitrateText(item.codec, item.bitrate), item.country].filter(Boolean).join(" · ");
  const playLabel = `${t(on ? "lib.radioStop" : "lib.radioPlay")}: ${item.name}`;

  return (
    <li className="aq-rf-kartya" data-on={on ? "true" : undefined} data-testid="radio-card">
      <div className="aq-rf-borito">
        <RadioCover name={item.name} genre={genre} />
        <button
          type="button"
          className={`aq-btn aq-rf-indit ${on ? "aq-btn-primary" : ""}`}
          onClick={() => (on ? stopRadio() : ownId ? playRadio(ownId) : tryRadio(item.name, item.url))}
          disabled={streaming && !on}
          aria-label={playLabel}
          title={streaming ? t("streamer.radioBlocked") : playLabel}
        >
          {on ? <Square size={11} fill="currentColor" aria-hidden="true" /> : <Play size={13} fill="currentColor" aria-hidden="true" />}
        </button>
      </div>
      <div className="aq-rf-adat">
        <div>
          <b title={item.name}>{item.name}</b>
          <small data-error={mine && live.state === "error" ? "true" : undefined} title={note || meta}>
            {note || meta}
          </small>
        </div>
        <button
          type="button"
          className="aq-btn aq-rf-felvesz"
          data-own={ownId ? "true" : undefined}
          disabled={Boolean(ownId)}
          onClick={() => {
            useRadioBrowse.getState().setView("discover"); // az első felvett állomás ne váltson át magától a másik fülre
            addRadioStation(item.name, item.url);
            showToast(t("lib.radioAdded", { name: item.name }), "ok");
          }}
          aria-label={`${t(ownId ? "radio.inOwn" : "lib.radioAddThis")}: ${item.name}`}
          title={t(ownId ? "radio.inOwn" : "lib.radioAddThis")}
        >
          {ownId ? <Check size={13} aria-hidden="true" /> : <Plus size={13} aria-hidden="true" />}
        </button>
      </div>
    </li>
  );
}

/**
 * „Felfedezés” (az elfogadott rajz szerint: radio-551, 2026-12-26): keresőmező, ország és minőség; alatta a műfajok; az
 * „Ajánlott” műfajonként csoportosítva, egy műfaj pedig laponként a közösségi katalógusból. Kikapcsolt katalógusnál az
 * ajánlottak látszanak, és a bekapcsoló (hozzájárulási ablakkal, amelyet a `RadioPane` nyit).
 */
export function RadioDiscover({ onEnableCatalog }: { onEnableCatalog: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const catalog = usePlayerStore((s) => s.radioCatalog);
  const setRadioCatalog = usePlayerStore((s) => s.setRadioCatalog);
  const { genre, text, country, minRate, page, items, more, loading, error, key, setFilter, setPage, load } = useRadioBrowse();
  const t = (k: string, vars?: Record<string, string | number>) => translate(lang, k, vars);

  const home = useMemo(() => homeCountry(), []);
  // Kikapcsolt keresőnél csak akkor látszik a saját ország gombja, ha van onnan ajánlott adó; bekapcsoltnál a katalógusból tölt
  const homeShown = catalog || STATIONS.some((s) => s.country === home) ? home : "";
  const activeGenre: RadioFilter["genre"] = genre === "hazai" && !homeShown ? "ajanlott" : genre;

  const query = browseQuery({ genre: activeGenre, text, country, minRate, page });
  const wanted = query ? JSON.stringify(query) : "";
  const typed = text.trim();
  // Szövegnél a gépelés szünetére várunk, és egyszerre egy kérés fut; a többi választás azonnal kér
  useEffect(() => {
    if (!catalog || !connected || wanted === key) return;
    if (loading && typed) return;
    const timer = setTimeout(load, typed && wanted ? TYPE_DELAY_MS : 0);
    return () => clearTimeout(timer);
  }, [catalog, connected, wanted, key, loading, typed, load]);

  const { countries, countryName } = useMemo(() => {
    const names = new Intl.DisplayNames([lang], { type: "region" });
    const nameOf = (id: string) => (id ? (names.of(id) ?? id) : ""); // üres vagy hibás kódra a names.of kivételt dob
    const ids = home && !COUNTRIES.includes(home) ? [...COUNTRIES, home] : COUNTRIES;
    return { countryName: nameOf, countries: ids.map((id) => ({ id, name: nameOf(id) })).sort((a, b) => a.name.localeCompare(b.name, lang)) };
  }, [lang, home]);

  // A „hazai” választás a saját országot jelenti, amíg a lenyíló listában mást nem választanak
  const where = country || (activeGenre === "hazai" ? homeShown : "");
  const fits = (s: RecommendedStation) =>
    (!where || s.country === where) && s.bitrate >= minRate && (!typed || s.name.toLocaleLowerCase(lang).includes(typed.toLocaleLowerCase(lang)));
  const fromCatalog = catalog && query !== null;
  const label = (id: string) => (id === "hazai" ? countryName(where || homeShown) : t(`radio.g.${id}`));
  // Az ajánlottak élén a saját ország adói állnak, külön csoportban (a műfajoknál már nem ismétlődnek)
  const localFirst = activeGenre === "ajanlott" && !country && homeShown !== "";
  const groups: { id: RadioFilter["genre"]; list: RecommendedStation[] }[] = fromCatalog
    ? []
    : [
        ...(localFirst || activeGenre === "hazai"
          ? [{ id: "hazai" as const, list: STATIONS.filter((s) => s.country === (where || homeShown) && fits(s)) }]
          : []),
        ...(activeGenre === "ajanlott" || activeGenre === "vesztesegmentes"
          ? [{ id: "vesztesegmentes" as const, list: STATIONS.filter((s) => s.codec === "FLAC" && fits(s)) }]
          : []),
        ...RADIO_GENRES.filter((g) => activeGenre === "ajanlott" || g.id === activeGenre).map((g) => ({
          id: g.id,
          list: STATIONS.filter((s) => s.genre === g.id && !(localFirst && s.country === homeShown) && fits(s)),
        })),
      ].filter((g) => g.list.length > 0);
  const title = typed.length >= 2 ? t("lib.radioResults", { q: typed }) : activeGenre === "ajanlott" ? countryName(where) : label(activeGenre);

  return (
    <div className="aq-rf" data-testid="radio-discover">
      <div className="aq-rf-szurok">
        <label className="aq-zt-kereso aq-rf-kereso">
          <Search size={14} aria-hidden="true" />
          <input
            type="search"
            value={text}
            // Gépelés kezdetekor az összes állomás között keres, ahogy a mező ígéri; a veszteségmentes lapon marad a szűrés
            onChange={(e) =>
              setFilter(typed === "" && e.target.value.trim() !== "" && activeGenre !== "vesztesegmentes" ? { text: e.target.value, genre: "ajanlott" } : { text: e.target.value })
            }
            onKeyDown={(e) => {
              if (e.key === "Enter" && catalog && connected && query) load();
            }}
            placeholder={t(catalog && activeGenre !== "vesztesegmentes" ? "radio.searchAll" : "radio.searchRec")}
            aria-label={t("lib.radioSearch")}
            data-testid="radio-discover-search"
          />
        </label>
        <select className="aq-select" value={where} onChange={(e) => setFilter({ country: e.target.value })} aria-label={t("radio.country")} data-testid="radio-country">
          <option value="">{t("radio.allCountries")}</option>
          {countries.map((c) => (
            <option key={c.id} value={c.id}>
              {c.name}
            </option>
          ))}
        </select>
        <select className="aq-select" value={minRate} onChange={(e) => setFilter({ minRate: Number(e.target.value) })} aria-label={t("radio.quality")} data-testid="radio-quality">
          <option value={0}>{t("radio.allQuality")}</option>
          {RATES.map((n) => (
            <option key={n} value={n}>
              {t("radio.qMin", { n })}
            </option>
          ))}
        </select>
      </div>

      <div className="aq-rf-mufajok" role="group" aria-label={t("radio.genres")}>
        {(["ajanlott", ...(homeShown ? (["hazai"] as const) : []), "vesztesegmentes", ...RADIO_GENRES.map((g) => g.id)] as const).map((id) => (
          <button key={id} type="button" className="aq-rf-mufaj" aria-pressed={activeGenre === id} onClick={() => setFilter({ genre: id })} data-testid={`radio-genre-${id}`}>
            {label(id)}
          </button>
        ))}
      </div>

      <div className="aq-rf-gorg" key={fromCatalog ? key : activeGenre}>
        {!catalog && activeGenre !== "vesztesegmentes" && (activeGenre !== "ajanlott" || typed !== "" || country !== "") && (
          <div className="aq-rf-bekapcs" data-testid="radio-need-catalog">
            <Globe size={18} aria-hidden="true" />
            <p>{t("radio.needCatalog")}</p>
            <button type="button" className="aq-btn" disabled={!connected} onClick={onEnableCatalog}>
              {t("lib.radioCatalogOn")}
            </button>
          </div>
        )}
        {groups.map((g) => (
          <section key={g.id} aria-labelledby={`aq-rf-${g.id}`}>
            <div className="aq-rf-cim">
              <h3 id={`aq-rf-${g.id}`}>{label(g.id)}</h3>
              <small>{t("radio.checked")}</small>
              {activeGenre === "ajanlott" && (
                <button type="button" className="aq-rf-mind" onClick={() => setFilter({ genre: g.id })} aria-label={`${label(g.id)}: ${t("radio.all")}`}>
                  {t("radio.all")}
                  <ChevronRight size={12} className="rtl:rotate-180" aria-hidden="true" />
                </button>
              )}
            </div>
            <ul className="aq-rf-racs">
              {g.list.map((s) => (
                <StationCard key={s.url} item={s} genre={s.genre} />
              ))}
            </ul>
          </section>
        ))}
        {!fromCatalog && groups.length === 0 && <p className="aq-rf-ures">{t("radio.noneHere")}</p>}

        {fromCatalog && (
          <section aria-labelledby="aq-rf-lista" aria-busy={loading || undefined}>
            <div className="aq-rf-cim">
              <h3 id="aq-rf-lista">{title}</h3>
              <small role="status">{loading ? t("lib.radioSearching") : items.length > 0 ? t("radio.popular") : ""}</small>
            </div>
            {error ? (
              <div className="aq-rf-ures" role="alert">
                <p>{t("lib.error", { e: radioErrorText(lang, error) })}</p>
                <button type="button" className="aq-btn" onClick={load} data-testid="radio-retry">
                  {t("radio.retry")}
                </button>
              </div>
            ) : items.length === 0 && !loading ? (
              <p className="aq-rf-ures">{t("radio.noneHere")}</p>
            ) : (
              <ul className="aq-rf-racs" data-loading={loading ? "true" : undefined}>
                {items.map((s, i) => (
                  <StationCard
                    key={`${s.url}-${i}`}
                    item={s}
                    genre={activeGenre === "ajanlott" || activeGenre === "hazai" || activeGenre === "vesztesegmentes" ? genreOfTags(s.tags) : activeGenre}
                  />
                ))}
              </ul>
            )}
          </section>
        )}
      </div>

      <div className="aq-rf-lab">
        <p>{t(fromCatalog ? "radio.source" : "radio.recNote")}</p>
        {catalog && (
          <button type="button" className="aq-btn aq-btn-ghost" onClick={() => setRadioCatalog(false)} data-testid="btn-radio-catalog-toggle">
            <Globe size={13} aria-hidden="true" />
            <span>{t("lib.radioCatalogOff")}</span>
          </button>
        )}
        {fromCatalog && (page > 0 || more) && (
          <nav className="aq-rf-lapok" aria-label={t("radio.pages")}>
            <button type="button" className="aq-btn" disabled={page === 0} onClick={() => setPage(page - 1)} aria-label={t("radio.prev")} data-testid="radio-page-prev">
              <ChevronLeft size={14} className="rtl:rotate-180" aria-hidden="true" />
            </button>
            <span aria-live="polite" data-testid="radio-page">
              {t("radio.page", { n: page + 1 })}
            </span>
            <ReasonButton className="aq-btn" reason={loading ? t("why.busy") : !more ? t("why.noMorePages") : null} onClick={() => setPage(page + 1)} aria-label={t("radio.next")} data-testid="radio-page-next">
              <ChevronRight size={14} className="rtl:rotate-180" aria-hidden="true" />
            </ReasonButton>
          </nav>
        )}
      </div>
    </div>
  );
}
