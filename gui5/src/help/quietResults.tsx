import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

/**
 * Az „Audiofil úri huncutság” visszamérése (terv 6.2). Egyetlen helyen áll, hogy a súgóban és a fordításokban ne
 * maradhasson régi szám. `null`: még nem mértük, a táblázat helyei üresek.
 */
export interface QuietResult {
  /** Verzió, gép, rendszer */
  where: string;
  /** Mértünk-e különbséget a terv előre rögzített szabálya szerint */
  difference: boolean;
  /** [kikapcsolva, bekapcsolva]: a hangszál késése (ms, 99,9 %), kihagyások terhelés alatt, processzoridő (%) */
  lateMs: readonly [number, number];
  dropouts: readonly [number, number];
  cpuPct: readonly [number, number];
}
export const QUIET_RESULT: QuietResult | null = null;

const BLANK = "____";

export function QuietResults({ result = QUIET_RESULT }: { result?: QuietResult | null }) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);
  const cell = (v: number | undefined, unit = "") =>
    `${v === undefined ? BLANK : v.toLocaleString(lang, { maximumFractionDigits: 2 })}${unit}`;
  const rows = [
    { key: "quiet.p.late", v: result?.lateMs, unit: " ms" },
    { key: "quiet.p.drop", v: result?.dropouts, unit: "" },
    { key: "quiet.p.cpu", v: result?.cpuPct, unit: " %" },
  ];
  return (
    <section lang={lang} dir="auto" data-testid="quiet-results">
      <h3>{t("quiet.p.measured")}</h3>
      <table>
        <thead>
          <tr>
            <td />
            <th scope="col">{t("quiet.p.off")}</th>
            <th scope="col">{t("quiet.p.on")}</th>
          </tr>
        </thead>
        <tbody>
          {rows.map(({ key, v, unit }) => (
            <tr key={key}>
              <th scope="row">{t(key)}</th>
              <td>{cell(v?.[0], unit)}</td>
              <td>{cell(v?.[1], unit)}</td>
            </tr>
          ))}
        </tbody>
      </table>
      {!result ? <p>{t("quiet.p.pending")}</p> : !result.difference && <p>{t("quiet.p.none")}</p>}
      <p className="aq-help-note">
        {result && `${result.where}. `}
        {t("quiet.p.limits")}
      </p>
    </section>
  );
}