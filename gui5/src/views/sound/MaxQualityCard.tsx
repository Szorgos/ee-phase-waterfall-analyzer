import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import {
  isMaxQualityOverride,
  useDspStore,
  type DspState,
  type MaxQualityOverride,
} from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";

/** A felülírt mód felirata (a motor maxq::apply szabálya szerint) */
const OVERRIDE_KEYS: Record<MaxQualityOverride, string> = {
  subsonic: "mq.ovSubsonic",
  mono: "mq.ovMono",
  eq: "mq.ovEq",
  loudness: "mq.ovLoudness",
  limiter: "mq.ovLimiter",
  dither: "mq.ovDither",
};

/** Szól-e az adott modul (a kikapcsolt modul felülírt módját a kártya nem sorolja fel, mert nem hallható) */
function overrideAudible(
  modules: DspState["modules"],
  subsonicHz: number,
  id: MaxQualityOverride
): boolean {
  switch (id) {
    case "subsonic":
      return subsonicHz > 0;
    case "mono":
      return modules.mono;
    case "eq":
      return modules.eq;
    case "loudness":
      return modules.loudness;
    case "limiter":
      return modules.limiter;
    case "dither":
      return modules.outstage;
  }
}

/**
 * „Legjobb minőség” kapcsoló a DSP-lánc tetején: minden modul a legpontosabb módjában fut, a mentett beállítás
 * nem változik. Bekapcsolva felsorolja a felülírt (és hallható) módokat, kiírja a lánc késleltetését, a videós
 * késésre figyelmeztet, és több kimenetnél azt, hogy a 2–4. kimenet láncára nem hat. Régebbi motornál (nincs
 * state.maxQuality) nem jelenik meg.
 */
export function MaxQualityCard() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const mq = useDspStore((s) => s.maxQuality);
  const modules = useDspStore((s) => s.modules);
  const subsonicHz = useDspStore((s) => s.monoBass.subsonicHz);
  const multioutOn = useDspStore((s) => Boolean(s.multiout?.enabled));
  const setMaxQuality = useDspStore((s) => s.setMaxQuality);
  const path = useSystemStore((s) => s.lastStatus?.path);

  if (!mq) return null;
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const audible = mq.overrides.filter((id) => overrideAudible(modules, subsonicHz, id));
  // A Windows megosztott útján (mixer) a DSP az APO-ban fut, a motor ott 0-t küld: ott nem írunk számot
  const dspMs = typeof path?.dspMs === "number" && path.mixer !== true ? path.dspMs : null;
  const title = t("mq.title");

  return (
    <section
      className="flex flex-col gap-1.5 pb-3 border-b border-border"
      aria-label={title}
      data-testid="max-quality-card"
    >
      <div className="flex items-center justify-between gap-2">
        <span className="text-[12px] font-semibold text-ink">{title}</span>
        <button
          type="button"
          role="switch"
          aria-checked={mq.on}
          aria-label={`${title} – ${mq.on ? t("mod.on") : t("mod.off")}`}
          className="aq-led-switch"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => setMaxQuality(!mq.on)}
          data-testid="switch-max-quality"
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{mq.on ? t("mod.btnOn") : t("mod.btnOff")}</span>
        </button>
      </div>
      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("mq.desc")}</p>
      {mq.on && (
        <p className="m-0 text-[11px] leading-relaxed text-ink-muted" data-testid="max-quality-overrides">
          {audible.length > 0
            ? t("mq.overriddenList", { list: audible.map((id) => t(OVERRIDE_KEYS[id])).join(", ") })
            : t("mq.noneOverridden")}
        </p>
      )}
      {dspMs !== null && (
        <p className="m-0 font-mono text-[11px] text-ink-muted tabular-nums" data-testid="max-quality-latency">
          {t("mq.latency", { ms: Math.round(dspMs) })}
        </p>
      )}
      {mq.on && (
        <p className="m-0 text-[11px] leading-relaxed text-warn-text" data-testid="max-quality-video">
          {t("mq.videoWarn")}
        </p>
      )}
      {mq.on && multioutOn && (
        <p className="m-0 text-[11px] leading-relaxed text-ink-muted" data-testid="max-quality-zones">
          {t("mq.zonesNote")}
        </p>
      )}
    </section>
  );
}

/**
 * „Felülírva” sor egy modulpanel módválasztója alatt: a mentett mód a választóban marad, alatta az, ami most szól.
 */
export function MaxQualityNote({ id }: { id: MaxQualityOverride }) {
  const lang = useAppStore((s) => s.lang);
  const overridden = useDspStore((s) => isMaxQualityOverride(s, id));
  if (!overridden) return null;
  return (
    <p className="m-0 text-[11px] leading-relaxed text-accent-text" data-testid={`max-quality-note-${id}`}>
      {translate(lang, "mq.overridden", { mode: translate(lang, OVERRIDE_KEYS[id]) })}
    </p>
  );
}
