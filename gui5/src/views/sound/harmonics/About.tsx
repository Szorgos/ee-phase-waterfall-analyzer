import { ChevronLeft, ChevronRight, X } from "lucide-react";
import { useEffect, useRef, useState } from "react";
import { kindKey, ORDERS, useT } from "./parts";

const W = 360;
const H = 120;
type Wave = { k: number; y: number; a: number; kind?: "even" | "odd" };

function sine({ k, y, a }: Wave): string {
  return `M${Array.from({ length: 91 }, (_, i) => `${(i / 90) * W} ${y - a * Math.sin((i / 90) * Math.PI * 4 * k)}`).join("L")}`;
}

/** Hullám, az alaphang és egy felharmonikusa összegéből. */
function sum(x0: number, k: number, a: number): string {
  return `M${Array.from({ length: 81 }, (_, i) => {
    const w = (i / 80) * Math.PI * 4;
    return `${x0 + (i / 80) * 160} ${66 - 26 * (Math.sin(w) + a * Math.sin(k * w))}`;
  }).join("L")}`;
}

const bars = (x: number, h: readonly number[]) =>
  h.map((v, i) => <rect key={i} data-kind={i % 2 ? "odd" : "even"} x={x + i * 15} y={104 - v} width="11" height={v} rx="2" />);

const CURVES = { single: "M20 100Q90 34 160 22", pp: "M200 104C250 100 254 60 270 60S290 20 340 16" };

/** Rajzok a lapokhoz; a jelentést a szöveg mondja, ezért rejtettek a felolvasó elől. */
function Picture({ id }: { id: string }) {
  const t = useT();
  return (
    <svg viewBox={id === "a1" ? `-70 0 ${W + 140} ${H}` : `0 0 ${W} ${H}`} aria-hidden="true" className="aq-harm-about-pic">
      {id === "a1" &&
        ([{ k: 1, y: 98, a: 12 }, { k: 2, y: 70, a: 8, kind: "even" }, { k: 3, y: 48, a: 6, kind: "odd" }, { k: 4, y: 30, a: 4.5, kind: "even" }, { k: 5, y: 14, a: 3.5, kind: "odd" }] as Wave[]).map((w) => (
          <g key={w.k}>
            <path data-kind={w.kind} d={sine(w)} />
            <text x={W + 8} y={w.y + 3}>
              {w.k === 1 ? t("harm.base") : `${t(ORDERS[w.k - 2]!.key)} ${t(kindKey(w.kind === "even"))}`}
            </text>
          </g>
        ))}
      {id === "a2" && (
        <>
          <path data-kind="even" d={sum(5, 2, 0.35)} />
          <path data-kind="odd" d={sum(195, 3, 0.35)} />
        </>
      )}
      {id === "a3" && [[60, 20, 30, 10], [40, 50, 16, 24], [22, 14, 10, 6], [50, 34, 20, 12]].map((h, b) => <g key={b}>{bars(16 + b * 88, h)}</g>)}
      {id === "a4" && (
        <>
          {bars(60, [26, 12, 10, 4])}
          {bars(240, [92, 84, 66, 50])}
        </>
      )}
      {id === "t1" && [CURVES.single, CURVES.pp].map((d, i) => <path key={i} data-kind={i ? "odd" : "even"} d={d} />)}
      {id === "t2" && (
        <>
          {bars(70, [86, 34, 12, 6])}
          {bars(230, [20, 80, 8, 30])}
        </>
      )}
      {id === "t3" && (
        <>
          <path d="M80 104L280 16" strokeDasharray="4 4" />
          <path data-kind="even" d="M80 102Q190 66 280 22" />
        </>
      )}
    </svg>
  );
}

/** „Mi ez?”: a színpad helyén lapozható, rajzos magyarázat (nem ablak). Esc: vissza, ← →: lapozás. */
export function About({ pages, onClose }: { pages: readonly string[]; onClose: () => void }) {
  const t = useT();
  const [i, setI] = useState(0);
  const box = useRef<HTMLDivElement | null>(null);
  useEffect(() => box.current?.focus(), []);
  const go = (n: number) => setI(Math.min(pages.length - 1, Math.max(0, n)));
  const id = pages[i]!;
  return (
    <div
      ref={box}
      className="aq-harm-about"
      tabIndex={-1}
      role="region"
      aria-label={t("harm.about")}
      onKeyDown={(e) => {
        if (e.key === "Escape") onClose();
        else if (e.key === "ArrowRight") go(i + 1);
        else if (e.key === "ArrowLeft") go(i - 1);
      }}
      data-testid="harm-about"
    >
      <div className="aq-harm-about-head">
        <span className="aq-harm-pages">
          {pages.map((p, n) => (
            <button key={p} type="button" aria-current={n === i ? "page" : undefined} onClick={() => go(n)} data-testid={`harm-about-page-${n + 1}`}>
              {n + 1} / {pages.length}
            </button>
          ))}
        </span>
        <button type="button" className="aq-btn aq-btn-ghost aq-eq-ctl-sm" onClick={onClose} data-testid="btn-harm-about-close">
          {t("harm.aboutBack")} <X size={13} aria-hidden="true" />
        </button>
      </div>
      <Picture id={id} />
      <div className="aq-harm-about-text" aria-live="polite">
        <strong>{t(`harm.${id}t`)}</strong>
        <p>{t(`harm.${id}x`)}</p>
      </div>
      <div className="aq-harm-about-nav">
        <button type="button" className="aq-btn" disabled={i === 0} onClick={() => go(i - 1)} data-testid="btn-harm-about-prev">
          <ChevronLeft size={14} aria-hidden="true" className="rtl:-scale-x-100" /> {t("harm.prev")}
        </button>
        <button type="button" className="aq-btn aq-btn-primary" onClick={() => (i === pages.length - 1 ? onClose() : go(i + 1))} data-testid="btn-harm-about-next">
          {t(i === pages.length - 1 ? "harm.aboutBack" : "harm.next")} <ChevronRight size={14} aria-hidden="true" className="rtl:-scale-x-100" />
        </button>
      </div>
    </div>
  );
}
