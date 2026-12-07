/**
 * Fejhallgató-korrekció grafikonja (SVG): mérés, összetett cél, korrigált görbe, vagy a céltól való eltérés.
 * Csak a kapott számokat rajzolja; színek a téma tokenjeiből (egy kiemelőszín: a korrigált görbe).
 */
export interface HpChartSeries {
  key: string;
  label: string;
  values: readonly number[];
  color: string;
  dash?: string;
  width?: number;
}

const W = 640;
const H = 240;
const PAD_L = 34;
const PAD_R = 8;
const PAD_T = 8;
const PAD_B = 20;
const F_MIN = 20;
const F_MAX = 20000;
const FREQ_TICKS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] as const;

function niceStep(span: number): number {
  if (span <= 12) return 2;
  if (span <= 30) return 5;
  if (span <= 60) return 10;
  return 20;
}

export function HpFitChart({
  grid,
  series,
  symmetric,
  ariaLabel,
}: {
  grid: readonly number[];
  series: readonly HpChartSeries[];
  /** Eltérés-nézet: 0 dB körül szimmetrikus tengely. */
  symmetric: boolean;
  ariaLabel: string;
}) {
  let lo = Infinity;
  let hi = -Infinity;
  for (const s of series) {
    for (const v of s.values) {
      if (!Number.isFinite(v)) continue;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
  }
  if (!Number.isFinite(lo) || !Number.isFinite(hi)) {
    lo = -10;
    hi = 10;
  }
  if (symmetric) {
    const m = Math.max(6, Math.ceil(Math.max(Math.abs(lo), Math.abs(hi)) / 2) * 2);
    lo = -m;
    hi = m;
  } else {
    lo = Math.floor(lo / 5) * 5;
    hi = Math.ceil(hi / 5) * 5;
    if (hi - lo < 20) {
      const mid = (hi + lo) / 2;
      lo = Math.floor((mid - 10) / 5) * 5;
      hi = lo + 20;
    }
  }
  const step = niceStep(hi - lo);
  const plotW = W - PAD_L - PAD_R;
  const plotH = H - PAD_T - PAD_B;
  const lMin = Math.log10(F_MIN);
  const lMax = Math.log10(F_MAX);
  const xOf = (f: number) => PAD_L + ((Math.log10(Math.min(F_MAX, Math.max(F_MIN, f))) - lMin) / (lMax - lMin)) * plotW;
  const yOf = (db: number) => PAD_T + ((hi - Math.min(hi, Math.max(lo, db))) / (hi - lo)) * plotH;

  const dbTicks: number[] = [];
  for (let v = Math.ceil(lo / step) * step; v <= hi + 1e-9; v += step) dbTicks.push(v);

  const pathOf = (vals: readonly number[]) => {
    let d = "";
    for (let i = 0; i < grid.length && i < vals.length; i++) {
      const v = vals[i]!;
      if (!Number.isFinite(v)) continue;
      d += `${d ? "L" : "M"}${xOf(grid[i]!).toFixed(1)} ${yOf(v).toFixed(1)}`;
    }
    return d;
  };

  return (
    <div className="flex flex-col gap-1.5 min-w-0">
      <svg
        viewBox={`0 0 ${W} ${H}`}
        className="w-full h-auto block rounded-sm border border-border bg-surface-0"
        role="img"
        aria-label={ariaLabel}
        data-testid="hpc-chart"
      >
        {dbTicks.map((v) => (
          <g key={`y${v}`}>
            <line
              x1={PAD_L}
              x2={W - PAD_R}
              y1={yOf(v)}
              y2={yOf(v)}
              stroke={v === 0 ? "var(--border-strong)" : "var(--border)"}
              strokeWidth={1}
            />
            <text x={PAD_L - 4} y={yOf(v) + 3} textAnchor="end" fontSize={9} fill="var(--ink-subtle)" fontFamily="var(--font-mono)">
              {v > 0 ? `+${v}` : v}
            </text>
          </g>
        ))}
        {FREQ_TICKS.map((f) => (
          <g key={`x${f}`}>
            <line x1={xOf(f)} x2={xOf(f)} y1={PAD_T} y2={H - PAD_B} stroke="var(--border)" strokeWidth={1} />
            <text x={xOf(f)} y={H - 6} textAnchor="middle" fontSize={9} fill="var(--ink-subtle)" fontFamily="var(--font-mono)">
              {f >= 1000 ? `${f / 1000}k` : f}
            </text>
          </g>
        ))}
        {series.map((s) => (
          <path
            key={s.key}
            d={pathOf(s.values)}
            fill="none"
            stroke={s.color}
            strokeWidth={s.width ?? 1.5}
            strokeDasharray={s.dash}
            strokeLinejoin="round"
            data-series={s.key}
          />
        ))}
      </svg>
      <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-[11px] text-ink-muted">
        {series.map((s) => (
          <span key={s.key} className="inline-flex items-center gap-1.5">
            <svg width="18" height="6" aria-hidden="true">
              <line x1="0" x2="18" y1="3" y2="3" stroke={s.color} strokeWidth={s.width ?? 1.5} strokeDasharray={s.dash} />
            </svg>
            {s.label}
          </span>
        ))}
      </div>
    </div>
  );
}
