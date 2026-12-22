/** A motor mérési összefoglalója olvasható listaként. A motor szövege változatlan: itt csak a sorrendje és a
 *  tagolása más. A „• ” kezdetű sorok a tételek; a többi sor (jel-zaj viszony, teendő) a lista alá kerül. */
export interface MeasSummary {
  /** Tételek, a figyelmeztetésekkel elöl. */
  items: { text: string; warn: boolean }[];
  /** A nem tételes sorok, az eredeti sorrendben. */
  notes: string[];
}

const BULLET = "• ";
// A motor a figyelmeztető tételt ezzel a szóval kezdi (measurement_session.hpp).
const WARN = /^(Figyelem|Warning):/;

export function parseMeasSummary(text: string): MeasSummary {
  const lines = text.split("\n").map((l) => l.trim()).filter(Boolean);
  const items = lines
    .filter((l) => l.startsWith(BULLET))
    .map((l) => l.slice(BULLET.length))
    .map((l) => ({ text: l, warn: WARN.test(l) }));
  items.sort((a, b) => Number(b.warn) - Number(a.warn));
  return { items, notes: lines.filter((l) => !l.startsWith(BULLET)) };
}

/** Levágás nélkül; ha a szövegben nincs tétel, egyszerűen a teljes szöveg látszik. */
export function MeasSummaryList({ text }: { text: string }) {
  const { items, notes } = parseMeasSummary(text);
  return (
    <div className="flex-1 min-w-0" data-testid="meas-summary-text">
      {items.length > 0 && (
        <ul className="m-0 pl-4 list-disc">
          {items.map((it) => (
            <li key={it.text} className={it.warn ? "text-warn-text font-medium" : undefined}>{it.text}</li>
          ))}
        </ul>
      )}
      {notes.length > 0 && (
        <p className={`m-0 ${items.length > 0 ? "text-[11px] text-ink-muted" : ""}`}>{notes.join(" ")}</p>
      )}
    </div>
  );
}
