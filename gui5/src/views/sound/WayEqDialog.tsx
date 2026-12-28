import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { HelpCircle, Plus, RotateCcw, Trash2, X } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { formatFreqTick, makeFreqAxis } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { wayEqErrorText } from "@/utils/engineTexts";
import { multioutBoost } from "@/utils/multioutBoost";
import type { WayEqBand } from "@/ws/protocol";

const DB_MIN = -36;
const DB_MAX = 12;
const DB_TICKS = [-36, -24, -12, 0, 6, 12] as const;

function isBandValid(b: WayEqBand): boolean {
  return (
    Number.isFinite(b.freq) &&
    b.freq >= 20 &&
    b.freq <= 20000 &&
    Number.isFinite(b.gain) &&
    b.gain >= -18 &&
    b.gain <= 6 &&
    Number.isFinite(b.q) &&
    b.q >= 0.3 &&
    b.q <= 10
  );
}

function bandNameForWay(
  band: number,
  bandCount: number,
  t: (k: string, v?: Record<string, string | number>) => string
): string {
  if (band < 0) return t("mo.bandFull");
  if (band === 0) return t("mo.bandLow");
  if (band === bandCount - 1) return t("mo.bandHigh");
  return t("mo.bandMid", { n: band });
}

/**
 * Útonkénti EQ (Way EQ) modális dialógus (F-045, Base UI Dialog, R11 + R12 + R16).
 */
export function WayEqDialog() {
  // Állapot, nem ref: az ablak tartalma a nyitás UTÁN kerül a DOM-ba, és a rajzolásnak akkor kell elindulnia
  const [canvas, setCanvas] = useState<HTMLCanvasElement | null>(null);
  const [draftBands, setDraftBands] = useState<WayEqBand[]>([]);
  const [draftOn, setDraftOn] = useState(true);
  const [resetConfirmOpen, setResetConfirmOpen] = useState(false);

  const lang = useAppStore((s) => s.lang);
  const theme = useAppStore((s) => s.resolvedTheme);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const outputIndex = useDspStore((s) => s.wayEqOutputIndex);
  const mo = useDspStore((s) => s.multiout);
  const wayEqError = useDspStore((s) => s.wayEqError);
  const eqFreqRange = useDspStore((s) => s.eqFreqRange);
  const closeWayEq = useDspStore((s) => s.closeWayEq);
  const sendWayEq = useDspStore((s) => s.sendWayEq);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const open = outputIndex !== null;
  const out = outputIndex !== null ? mo?.outputs?.[outputIndex] : undefined;

  // Dialógus megnyitásakor vagy motorfrissítéskor betöltjük a sávokat
  useEffect(() => {
    if (outputIndex === null) return;
    const way = out?.way;
    setDraftOn(way ? Boolean(way.on) : true);
    setDraftBands(way?.bands ? way.bands.map((b) => ({ ...b })) : []);
  }, [outputIndex, out?.way?.on, out?.way?.bands]);

  // 2D átviteli görbe rajzolása (-36..+12 dB, 20..20k Hz, RTL-ben is LTR)
  useEffect(() => {
    if (!open || outputIndex === null) return;
    if (!canvas) return;
    // Elrendezési méret: a nyitó animáció nagyítása nem számít bele
    const w = Math.max(240, canvas.clientWidth || 560);
    const h = Math.max(150, canvas.clientHeight || 180);
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    const cs = getComputedStyle(document.documentElement);
    const bg = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
    const grid = cs.getPropertyValue("--border").trim() || "#2a3340";
    const gridStrong = cs.getPropertyValue("--border-strong").trim() || "#3e4a5c";
    const subtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
    const accent = cs.getPropertyValue("--accent-text").trim() || "#60a5fa";
    const mono = cs.getPropertyValue("--font-mono").trim() || "monospace";
    const isLight = theme.endsWith("-light");

    const padL = 38;
    const padR = 14;
    const padT = 12;
    const padB = 22;
    const plotW = Math.max(10, w - padL - padR);
    const plotH = Math.max(10, h - padT - padB);
    const axis = makeFreqAxis(eqFreqRange);
    const freqToX = (f: number) => padL + axis.toU(f) * plotW;
    const dbToY = (db: number) => padT + ((DB_MAX - db) / (DB_MAX - DB_MIN)) * plotH;

    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, w, h);

    ctx.font = `10px ${mono}`;
    for (const d of DB_TICKS) {
      const y = Math.round(dbToY(d)) + 0.5;
      ctx.strokeStyle = d === 0 ? gridStrong : grid;
      ctx.globalAlpha = d === 0 ? 0.9 : 0.45;
      ctx.beginPath();
      ctx.moveTo(padL, y);
      ctx.lineTo(padL + plotW, y);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = subtle;
      ctx.textAlign = "right";
      ctx.fillText(`${d > 0 ? "+" : ""}${d}`, padL - 5, y + 3);
    }

    // Mellékrács (évtizedenként 1–9)
    let lastMinorX = -999;
    ctx.strokeStyle = grid;
    ctx.globalAlpha = 0.2;
    for (const f of axis.minorTicks) {
      const x = Math.round(freqToX(f)) + 0.5;
      if (x < padL + 1 || x > padL + plotW - 1 || x - lastMinorX < 5) continue;
      lastMinorX = x;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;

    const placed: Array<{ l: number; r: number }> = [];
    for (const f of axis.majorTicks) {
      const xr = freqToX(f);
      const x = Math.round(xr) + 0.5;
      ctx.strokeStyle = grid;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
      ctx.globalAlpha = 1;
      const label = formatFreqTick(f);
      const tw = ctx.measureText(label).width;
      const tx = Math.min(padL + plotW - tw / 2, Math.max(padL + tw / 2, xr));
      const l = tx - tw / 2 - 4;
      const r = tx + tw / 2 + 4;
      if (!placed.some((p) => l < p.r && r > p.l)) {
        ctx.fillStyle = subtle;
        ctx.textAlign = "center";
        ctx.fillText(label, tx, h - 6);
        placed.push({ l, r });
      }
    }

    const resp = mo?.response;
    if (resp && resp.freqs.length > 1) {
      ctx.save();
      ctx.beginPath();
      ctx.rect(padL, padT, plotW, plotH);
      ctx.clip();

      // Összes út összege (áttetsző fehér / sötét téma szerint)
      if (resp.sum && resp.sum.length === resp.freqs.length) {
        ctx.beginPath();
        resp.freqs.forEach((f, i) => {
          const x = freqToX(f);
          const y = dbToY(resp.sum[i]!);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        });
        ctx.strokeStyle = isLight ? "rgba(15, 23, 42, 0.42)" : "rgba(255, 255, 255, 0.45)";
        ctx.lineWidth = 1.5;
        ctx.setLineDash([4, 3]);
        ctx.stroke();
        ctx.setLineDash([]);
      }

      // Aktuális út (kék)
      const wayCurve = resp.ways?.[outputIndex];
      if (wayCurve && wayCurve.length === resp.freqs.length) {
        ctx.beginPath();
        resp.freqs.forEach((f, i) => {
          const x = freqToX(f);
          const y = dbToY(wayCurve[i]!);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        });
        ctx.strokeStyle = accent;
        ctx.lineWidth = 2.2;
        ctx.stroke();
      }

      ctx.restore();
    }
  }, [canvas, open, outputIndex, mo?.response, theme, eqFreqRange]);

  const anyInvalid = draftBands.some((b) => !isBandValid(b));

  // Ennek az útnak az EQ-emelése kikapcsolt limiternél vághat. A szerkesztett (még úton lévő) sávokkal számolunk, hogy a
  // felirat a beírás pillanatában megjelenjen; érvénytelen sávnál a motorban lévő állapot számít.
  const eqBoost =
    outputIndex !== null &&
    mo != null &&
    multioutBoost({
      ...mo,
      outputs: mo.outputs.map((o, i) => {
        if (i !== outputIndex) return { ...o, way: undefined };
        return anyInvalid ? o : { ...o, way: { on: draftOn, bands: draftBands } };
      }),
    }).wayEq;

  const pushChanges = (nextOn: boolean, nextBands: WayEqBand[]) => {
    setDraftOn(nextOn);
    setDraftBands(nextBands);
    if (outputIndex === null) return;
    if (nextBands.every(isBandValid)) {
      sendWayEq(outputIndex, nextOn, nextBands);
    }
  };

  const addBand = () => {
    if (draftBands.length >= 10) return;
    pushChanges(draftOn, [...draftBands, { type: "bell", freq: 100, gain: 0, q: 1.4 }]);
  };

  const updateBand = (idx: number, patch: Partial<WayEqBand>) => {
    const next = draftBands.map((b, i) => (i === idx ? { ...b, ...patch } : b));
    pushChanges(draftOn, next);
  };

  const removeBand = (idx: number) => {
    pushChanges(
      draftOn,
      draftBands.filter((_, i) => i !== idx)
    );
  };

  const bandCount = (mo?.crossovers?.length ?? 1) + 1;
  const bandLabel = bandNameForWay(out?.band ?? -1, bandCount, t);

  return (
    <>
      <Dialog.Root open={open} onOpenChange={(isOpen) => !isOpen && closeWayEq()}>
        <Dialog.Portal>
          <Dialog.Backdrop className="aq-dialog-backdrop" />
          <Dialog.Popup
            className="aq-dialog-popup !w-[min(680px,94vw)] max-h-[90vh] flex flex-col gap-3 overflow-y-auto"
            data-testid="wayeq-dialog"
          >
            {/* Fejléc */}
            <div className="flex items-center justify-between gap-2">
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {outputIndex !== null
                  ? t("way.title", { n: outputIndex + 1, band: bandLabel })
                  : t("way.editBtn")}
              </Dialog.Title>
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  role="switch"
                  aria-checked={draftOn}
                  className="aq-led-switch"
                  onClick={() => pushChanges(!draftOn, draftBands)}
                  data-testid="toggle-wayeq-enable"
                >
                  <span className="aq-led-dot" aria-hidden="true" />
                  <span>{t("way.enable")}</span>
                </button>
                <Dialog.Close className="aq-btn px-2" aria-label={t("common.close")}>
                  <X size={14} aria-hidden="true" />
                </Dialog.Close>
              </div>
            </div>

            {!connected && (
              <div className="text-[12px] text-warn-text rounded-sm border border-border bg-surface-2 px-3 py-2">
                {t("way.noConn")}
              </div>
            )}

            {/* Összecsukható súgó */}
            <details className="rounded-sm border border-border bg-surface-2 px-2.5 py-1.5 text-[11px] text-ink-muted">
              <summary className="cursor-pointer select-none flex items-center gap-1.5 font-medium text-ink">
                <HelpCircle size={13} aria-hidden="true" />
                <span>{t("way.helpTitle")}</span>
              </summary>
              <p className="m-0 mt-1.5 leading-relaxed">{t("way.help")}</p>
            </details>

            {/* 2D görbe */}
            <div dir="ltr" className="rounded-md border border-border bg-surface-0 overflow-hidden">
              <canvas
                ref={setCanvas}
                className="block w-full h-[180px]"
                data-testid="wayeq-canvas"
              />
              <div className="flex items-center gap-4 px-3 py-1.5 border-t border-border text-[11px] text-ink-muted">
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-3 h-[2px] bg-accent-text inline-block" />
                  {t("way.legendWay")}
                </span>
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-3 h-[2px] border-t border-dashed border-ink-muted inline-block" />
                  {t("way.legendSum")}
                </span>
                <span className="ms-auto font-mono text-[10px] text-ink-subtle">
                  {t("way.limitNote")}
                </span>
              </div>
            </div>

            {/* Sávtábla */}
            {draftBands.length === 0 ? (
              <div className="rounded-sm border border-border bg-surface-2 p-3 text-[12px] text-ink-muted text-center">
                {t("way.empty")}
              </div>
            ) : (
              <div className="overflow-x-auto">
                <table className="w-full border-collapse text-[12px]">
                  <thead>
                    <tr className="text-ink-subtle text-[11px] border-b border-border">
                      <th className="text-start py-1.5 px-1 font-medium">{t("way.colType")}</th>
                      <th className="text-end py-1.5 px-1 font-medium">{t("way.colFreq")}</th>
                      <th className="text-end py-1.5 px-1 font-medium">{t("way.colGain")}</th>
                      <th className="text-end py-1.5 px-1 font-medium">{t("way.colQ")}</th>
                      <th className="w-9" />
                    </tr>
                  </thead>
                  <tbody>
                    {draftBands.map((b, idx) => {
                      const freqBad = !Number.isFinite(b.freq) || b.freq < 20 || b.freq > 20000;
                      const gainBad = !Number.isFinite(b.gain) || b.gain < -18 || b.gain > 6;
                      const qBad = !Number.isFinite(b.q) || b.q < 0.3 || b.q > 10;
                      return (
                        <tr key={idx} className="border-b border-border/60" data-testid={`wayeq-row-${idx}`}>
                          <td className="py-1.5 px-1">
                            <select
                              className="aq-select w-full"
                              value={b.type}
                              onChange={(e) =>
                                updateBand(idx, { type: e.target.value as WayEqBand["type"] })
                              }
                            >
                              <option value="bell">{t("way.typeBell")}</option>
                              <option value="lowshelf">{t("way.typeLowShelf")}</option>
                              <option value="highshelf">{t("way.typeHighShelf")}</option>
                            </select>
                          </td>
                          <td className="py-1.5 px-1">
                            <input
                              type="number"
                              min={20}
                              max={20000}
                              step={1}
                              value={b.freq}
                              aria-invalid={freqBad}
                              onChange={(e) => updateBand(idx, { freq: Number(e.target.value) })}
                              className={`aq-num-input w-[90px] ${freqBad ? "!border-danger" : ""}`}
                              data-testid={`wayeq-freq-${idx}`}
                            />
                          </td>
                          <td className="py-1.5 px-1">
                            <input
                              type="number"
                              min={-18}
                              max={6}
                              step={0.1}
                              value={b.gain}
                              aria-invalid={gainBad}
                              onChange={(e) => updateBand(idx, { gain: Number(e.target.value) })}
                              className={`aq-num-input w-[84px] ${gainBad ? "!border-danger" : ""}`}
                              data-testid={`wayeq-gain-${idx}`}
                            />
                          </td>
                          <td className="py-1.5 px-1">
                            <input
                              type="number"
                              min={0.3}
                              max={10}
                              step={0.1}
                              value={b.q}
                              aria-invalid={qBad}
                              onChange={(e) => updateBand(idx, { q: Number(e.target.value) })}
                              className={`aq-num-input w-[78px] ${qBad ? "!border-danger" : ""}`}
                              data-testid={`wayeq-q-${idx}`}
                            />
                          </td>
                          <td className="py-1.5 px-1 text-end">
                            <button
                              type="button"
                              className="aq-btn px-1.5"
                              aria-label={t("way.delBand")}
                              title={t("way.delBand")}
                              onClick={() => removeBand(idx)}
                              data-testid={`wayeq-del-${idx}`}
                            >
                              <Trash2 size={13} aria-hidden="true" />
                            </button>
                          </td>
                        </tr>
                      );
                    })}
                  </tbody>
                </table>
              </div>
            )}

            {/* Emelés: a kimenet limitere visszafogja, kikapcsolt limiternél vághat */}
            {eqBoost && (
              <div
                role="status"
                className="text-[11px] leading-relaxed text-warn-text rounded-[var(--r-ctl)] border border-warn/50 bg-warn/10 px-2.5 py-1.5"
                data-testid="wayeq-boost-warn"
              >
                {t("mo.boostWarnEq")}
              </div>
            )}

            {/* Inline validációs vagy motor-hibaüzenet (R16) */}
            {(anyInvalid || wayEqError) && (
              <div
                role="alert"
                className="text-[12px] text-danger-text rounded-sm border border-danger/60 bg-danger/10 px-2.5 py-1.5"
                data-testid="wayeq-error"
              >
                {anyInvalid ? t("way.rangeErr") : wayEqErrorText(lang, wayEqError ?? "")}
              </div>
            )}

            {/* Lábléc akciók */}
            <div className="flex items-center justify-between gap-2 pt-2 border-t border-border">
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  className="aq-btn aq-btn-primary"
                  disabled={draftBands.length >= 10}
                  onClick={addBand}
                  data-testid="btn-wayeq-add"
                >
                  <Plus size={13} aria-hidden="true" />
                  <span>{t("way.addBand").replace(/^\+\s*/, "")}</span>
                </button>
                <ReasonButton
                  className="aq-btn aq-btn-danger-led"
                  reason={draftBands.length === 0 ? t("why.noBands") : null}
                  onClick={() => setResetConfirmOpen(true)}
                  data-testid="btn-wayeq-reset"
                >
                  <RotateCcw size={13} aria-hidden="true" />
                  <span>{t("way.reset")}</span>
                </ReasonButton>
              </div>
              <Dialog.Close className="aq-btn" data-testid="btn-wayeq-close">
                {t("common.close")}
              </Dialog.Close>
            </div>
          </Dialog.Popup>
        </Dialog.Portal>
      </Dialog.Root>

      {/* Törlés / alaphelyzet megerősítés (AlertDialog, R12) */}
      <ConfirmDialog
        open={resetConfirmOpen}
        onOpenChange={setResetConfirmOpen}
        title={t("way.reset")}
        description={t("ui5.confirmResetWayEq")}
        confirmLabel={t("way.reset")}
        danger
        onConfirm={() => pushChanges(draftOn, [])}
      />
    </>
  );
}
