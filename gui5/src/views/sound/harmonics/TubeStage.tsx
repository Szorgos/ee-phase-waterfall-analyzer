import { useDspStore } from "@/store/dspStore";
import { useQuietPaused } from "@/store/quietStore";
import { curveNow, tubeLimit, TUBE_REALISTIC, type HarmonicsModel } from "@/dsp/harmonics";
import { kindKey, KindMark, ORDERS, useHarmonicsLive, useHarmonicsModel, useT } from "./parts";

const S = 200;   // a jelleggörbe rajzának oldala (viewBox)
const DB_LO = -120;
const DB_HI = -20;

/** A görbe értéke x-nél, egyenes közelítéssel. */
export function curveAt(m: Pick<HarmonicsModel, "x" | "y">, x: number): number {
  const i = Math.max(1, m.x.findIndex((v) => v >= x));
  const at = m.x[m.x.length - 1]! < x ? m.x.length - 1 : i;
  const [x0, x1, y0, y1] = [m.x[at - 1]!, m.x[at]!, m.y[at - 1]!, m.y[at]!];
  return y0 + ((x - x0) / (x1 - x0)) * (y1 - y0);
}

/** A csöves modell színpada: a motor futó jelleggörbéje az élő bemenő csúccsal, és a görbe H2–H5 értéke. */
export function TubeStage() {
  const t = useT();
  useHarmonicsModel();
  const live = useHarmonicsLive();
  const quiet = useQuietPaused();
  const model = useDspStore((s) => s.harmonicsModel);
  const on = useDspStore((s) => s.modules.harmonics && !s.harmonics.compare);
  const tube = useDspStore((s) => s.harmonics.tube);
  const kind = tube.topology === 0 ? "even" : "odd";
  const y = model ? curveNow(model, on ? live?.shift : 0) : [];   // tartós hangos jelnél az ellenütemű görbe lassan ellaposodik
  const span = model ? Math.max(1, ...model.y.map(Math.abs)) * 1.04 : 1;
  const px = (x: number) => ((x + 1) / 2) * S;
  const py = (v: number) => S / 2 - (v / span) * (S / 2);
  const k = tube.drive / TUBE_REALISTIC;
  const dot = on && live && model && live.in > 0.001 && k > 0 ? Math.min(1, live.in / k) : null;
  const db = on && dot !== null ? live!.db : null;

  return (
    <div className="aq-harm-tube" data-testid="harm-tube-stage">
      <figure dir="ltr">
        <figcaption>
          <strong>{t("harm.curve")}</strong>
          <span>{t(tube.topology === 0 ? "harm.bendOne" : "harm.bendSym")}</span>
        </figcaption>
        <div className="aq-harm-curve">
          <span className="aq-harm-axis-y">{t("harm.out")}</span>
          <svg viewBox={`0 0 ${S} ${S}`} preserveAspectRatio="none" role="img" aria-label={t("harm.curveLabel")}>
            {[0.25, 0.5, 0.75].map((g) => (
              <path key={g} className="aq-harm-grid" data-mid={g === 0.5} d={`M0 ${g * S}H${S}M${g * S} 0V${S}`} />
            ))}
            {model && (
              <>
                <path
                  className="aq-harm-bend"
                  data-kind={kind}
                  d={`M${model.x.map((x, i) => `${px(x)} ${py(y[i]!)}`).join("L")}L${px(1)} ${py(1)}L${px(-1)} ${py(-1)}Z`}
                />
                <path className="aq-harm-straight" d={`M${px(-1)} ${py(-1)}L${px(1)} ${py(1)}`} />
                <path className="aq-harm-line" data-kind={kind} d={`M${model.x.map((x, i) => `${px(x)} ${py(y[i]!)}`).join("L")}`} data-testid="harm-curve" />
              </>
            )}
          </svg>
          {dot !== null && (
            <i
              className="aq-harm-dot"
              data-kind={kind}
              style={{ left: `${(px(dot) / S) * 100}%`, top: `${(py(curveAt({ x: model!.x, y }, dot)) / S) * 100}%` }}
              data-testid="harm-dot"
              aria-hidden="true"
            />
          )}
          <span className="aq-harm-straight-label">{t("harm.straight")}</span>
        </div>
        <span className="aq-harm-axis-x">{t("harm.in")}</span>
      </figure>
      <figure dir="ltr">
        <figcaption>
          <strong>{t("harm.bars")}</strong>
          <span>{t(tube.drive <= tubeLimit(tube.topology) + 0.05 ? "harm.realistic" : "harm.stronger")}</span>
        </figcaption>
        <div className="aq-harm-bars">
          {[-40, -60, -80, -100].map((v) => (
            <span key={v} className="aq-harm-bar-grid" style={{ bottom: `calc(var(--bar-foot) + ${(v - DB_LO) / (DB_HI - DB_LO)} * (100% - var(--bar-foot)))` }}>
              {String(v).replace("-", "−")}
            </span>
          ))}
          {ORDERS.map((o, i) => {
            const v = db?.[i] ?? null;
            const h = v === null ? 0 : Math.min(1, Math.max(0.01, (v - DB_LO) / (DB_HI - DB_LO)));
            return (
              <div key={o.k} className="aq-harm-bar" data-kind={o.even ? "even" : "odd"}>
                <div className="aq-harm-bar-slot">
                  <b style={{ bottom: `${h * 100}%` }} data-testid={`harm-db-${o.k}`}>
                    {db === null ? "–" : v === null ? "< −120 dB" : `${v.toFixed(0).replace("-", "−")} dB`}
                  </b>
                  <i style={{ height: `${h * 100}%` }} aria-hidden="true" />
                </div>
                <span>
                  <KindMark even={o.even} /> {t(o.key)}
                </span>
                <small>{t(kindKey(o.even))}</small>
              </div>
            );
          })}
        </div>
        <span className="aq-harm-axis-x" data-testid="harm-bars-note">
          {/* szünetelő grafikonnál a zene szólhat: az okot a kártya alsó sora mondja meg; a szóköz a sor magasságát tartja */}
          {db !== null ? t("harm.barsNote") : quiet ? "\u00a0" : t("harm.noSignal")}
        </span>
      </figure>
    </div>
  );
}
