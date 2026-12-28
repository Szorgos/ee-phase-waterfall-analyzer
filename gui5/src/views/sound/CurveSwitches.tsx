import { Check, ChevronDown } from "lucide-react";
import type { CSSProperties, ReactNode } from "react";
import { targetKindOfId } from "@/dsp/profileTarget";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { headphoneMeasurementShown, useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { targetLabel, useTargetOptions } from "./targetOptions";

/** Az EQ saját görbéje látszik-e, és a kapcsolója: fejhallgató-mérés mellett külön állása van (alapból ki). */
export function useEqCurveSwitch(): { shown: boolean; toggle: () => void } {
  const items = useTargetLibrary((s) => s.items);
  const separate = useTargetOverlayStore((s) => headphoneMeasurementShown(s, items));
  const withMeasurement = useTargetOverlayStore((s) => s.showEqWithMeasurement);
  const plain = useDspStore((s) => s.showEqCurve);
  const shown = separate ? withMeasurement : plain;
  return {
    shown,
    toggle: () =>
      separate
        ? useTargetOverlayStore.getState().setShowEqWithMeasurement(!shown)
        : useDspStore.getState().setEqGraphOption({ showEqCurve: !shown }),
  };
}

function Swatch({ color, dashed = false }: { color: string; dashed?: boolean }) {
  return (
    <span
      className="aq-curve-swatch"
      data-dashed={dashed || undefined}
      style={{ "--swatch": `var(${color})` } as CSSProperties}
      aria-hidden="true"
    />
  );
}

function CurveSwitch(p: { on: boolean; onToggle: () => void; testId: string; swatch: ReactNode; label: string }) {
  return (
    <button
      type="button"
      className="aq-curve-switch"
      aria-pressed={p.on}
      onClick={p.onToggle}
      data-testid={p.testId}
    >
      {p.swatch}
      <span>{p.label}</span>
      {p.on && <Check size={14} className="aq-curve-check" aria-hidden="true" />}
    </button>
  );
}

/**
 * A grafikon görbéinek kapcsolói közvetlenül a grafikon fölött: mért, cél (helyben átválasztható), várható eredmény, az
 * EQ görbéje, és a mért adat forrása. A mért és a várható csak akkor van itt, ha van hozzá mérés.
 */
export function CurveSwitches() {
  const lang = useAppStore((s) => s.lang);
  const slots = useTargetOverlayStore((s) => s.slots);
  const activeSlot = useTargetOverlayStore((s) => s.activeSlot);
  const vis = useTargetOverlayStore((s) => s.visibility);
  const own = useTargetOverlayStore((s) => s.ownHeadphone);
  const setVisibility = useTargetOverlayStore((s) => s.setVisibility);
  const setSlotTarget = useTargetOverlayStore((s) => s.setSlotTarget);
  const libItems = useTargetLibrary((s) => s.items);
  const hpShown = useTargetOverlayStore((s) => headphoneMeasurementShown(s, libItems));
  const hasRoom = useToolsStore((s) => Boolean(s.room.result));
  const { renderOptions } = useTargetOptions();
  const eq = useEqCurveSwitch();
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const filled = slots.findIndex(Boolean);
  const slot = (slots[activeSlot] ? activeSlot : Math.max(0, filled)) as 0 | 1 | 2;
  const targetId = slots[slot];
  const roomShown = hasRoom && targetId !== null && targetKindOfId(targetId, libItems) === "room";
  const measured = hpShown || roomShown;
  const targetName = targetId ? (targetLabel(t, targetId, libItems) ?? t("st.targetMissing")) : null;

  const targetAutoEq = Boolean(targetId?.startsWith("autoeq:"));
  const source = roomShown
    ? t("eqTarget.roomMeasTag")
    : hpShown
      ? t(targetAutoEq ? "eqTarget.srcBoth" : "eqTarget.srcMeas")
      : targetAutoEq
        ? t("eqTarget.srcTarget")
        : null;
  const sourceTitle = hpShown && own ? `${own.name} · ${t("hpc.sourceAutoEqMeasured", { source: own.source })}` : undefined;

  return (
    <div className="aq-curve-switches" role="group" aria-label={t("eqTarget.switches")} data-testid="curve-switches">
      {measured && (
        <CurveSwitch
          on={vis.measured}
          onToggle={() => setVisibility({ measured: !vis.measured })}
          testId="switch-curve-measured"
          swatch={<Swatch color="--ink-muted" dashed />}
          label={t("eqTarget.measured")}
        />
      )}
      <div className="aq-curve-switch" data-on={(vis.target && Boolean(targetId)) || undefined} data-attn={(hpShown && !targetId) || undefined}>
        <ReasonButton
          className="aq-curve-switch-toggle"
          aria-pressed={vis.target && Boolean(targetId)}
          reason={targetId ? null : t("why.target")}
          onClick={() => setVisibility({ target: !vis.target })}
          data-testid="switch-curve-target"
        >
          <Swatch color="--series-4" />
          <span>{t("eqTarget.btn")}:</span>
        </ReasonButton>
        <span className="aq-curve-pick">
          <b title={targetName ?? undefined}>{targetName ?? t("eqTarget.choose")}</b>
          <ChevronDown size={13} aria-hidden="true" />
          <select
            className="aq-select"
            value={targetId ?? ""}
            aria-label={t("eqTarget.panelTitle")}
            onChange={(e) => {
              setSlotTarget(slot, e.target.value || null);
              if (e.target.value && !vis.target) setVisibility({ target: true });
            }}
            data-testid="select-curve-target"
          >
            <option value="">{t("eqTarget.none")}</option>
            {renderOptions(targetId)}
          </select>
        </span>
        {vis.target && targetId && <Check size={14} className="aq-curve-check" aria-hidden="true" />}
      </div>
      {measured && (
        <CurveSwitch
          on={vis.expected}
          onToggle={() => setVisibility({ expected: !vis.expected })}
          testId="switch-curve-expected"
          swatch={<Swatch color="--accent-text" />}
          label={t("eqTarget.expected")}
        />
      )}
      <CurveSwitch
        on={eq.shown}
        onToggle={eq.toggle}
        testId="switch-curve-eq"
        swatch={<Swatch color={measured ? "--ink-subtle" : "--accent-text"} />}
        label={t("eqTarget.eqCurve")}
      />
      {source && (
        <span className="aq-curve-source" title={sourceTitle} data-testid="curve-source">
          {source}
        </span>
      )}
    </div>
  );
}
