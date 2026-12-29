import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

/**
 * Az „Audiofil úri huncutság” visszamérése (terv 6.2). Egyetlen helyen áll, hogy a súgóban és a fordításokban ne
 * maradhasson régi szám. `null`: még nem mértük, a táblázat helyei üresek.
 */
export interface QuietResult {
  /** Verzió, gép, rendszer, a mérés módja: fordítási kulcs */
  where: string;
  /** Mértünk-e különbséget a terv előre rögzített szabálya szerint */
  difference: boolean;
  /** [kikapcsolva, bekapcsolva]: a hangszál késése (ms, 99,9 %), kihagyások terhelés alatt, processzoridő (%) */
  lateMs: readonly [number, number];
  dropouts: readonly [number, number];
  cpuPct: readonly [number, number];
  /** Ugyanez terhelés nélkül, egy mondatban */
  calm?: { lateMs: readonly [number, number]; cpuPct: readonly [number, number] };
}
/**
 * 2026-12-29, 5–5 pár átlaga. A késés átlaga bekapcsolva mindkét helyzetben nagyobb volt, de a különbség 95 %-os tartománya
 * átlépi a nullát (terhelten −0,82 … +1,79 ms, nyugodtan −1,35 … +3,37 ms). Kerekítés nélkül írjuk ki; javulást nem állítunk.
 */
export const QUIET_RESULT: QuietResult | null = {
  where: "quiet.p.where",
  difference: false,
  lateMs: [6.86, 7.35],
  dropouts: [0, 0],
  cpuPct: [11.1, 2.8],
  calm: { lateMs: [0.36, 1.37], cpuPct: [12.7, 3.7] },
};

const BLANK = "____";

export function QuietResults({ result = QUIET_RESULT }: { result?: QuietResult | null }) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const num = (v: number) => v.toLocaleString(lang, { maximumFractionDigits: 2 });
  const cell = (v: number | undefined, unit = "") =>
    `${v === undefined ? BLANK : num(v)}${unit}`;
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
      {result?.calm && (
        <>
          <p>{t("quiet.p.cpuNote")}</p>
          <p>
            {t("quiet.p.calm", {
              l0: num(result.calm.lateMs[0]),
              l1: num(result.calm.lateMs[1]),
              c0: num(result.calm.cpuPct[0]),
              c1: num(result.calm.cpuPct[1]),
            })}
          </p>
        </>
      )}
      <p className="aq-help-note">
        {result && `${t(result.where)} `}
        {result && `${t("quiet.p.platforms")} `}
        {t("quiet.p.limits")}
      </p>
    </section>
  );
}