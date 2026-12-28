import { createContext, type ReactNode, useContext, useId } from "react";
import { NumberField } from "@/components/NumberField";
import { ReasonButton } from "@/components/ReasonButton";
import { sliderReset } from "@/components/sliderReset";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

/**
 * Igaz, ha a modulpanel a DSP-lánc modulsora alatt nyílik le (harmonika, 5.1.1). Ilyenkor a panel saját
 * név + BE/KI sora nem jelenik meg, mert a modulsorban már ott van a név és az egyetlen kapcsoló;
 * a fejléc többi része (pl. az A/B választó) marad. Máshol (önálló panel) a fejléc változatlan.
 */
const ModuleTitleRowHiddenContext = createContext(false);

export function HideModuleTitleRow({ children }: { children: ReactNode }) {
  return (
    <ModuleTitleRowHiddenContext.Provider value={true}>{children}</ModuleTitleRowHiddenContext.Provider>
  );
}

export function useModuleTitleRowHidden(): boolean {
  return useContext(ModuleTitleRowHiddenContext);
}

export function stripInlineHtml(s: string): string {
  return s.replace(/<[^>]+>/g, "");
}

export interface ModulePanelHeaderProps {
  title: string;
  enabled: boolean;
  onToggle: (next: boolean) => void;
  compare?: boolean;
  onCompareChange?: (original: boolean) => void;
  hideCompareWhenOff?: boolean;
  testIdPrefix: string;
}

/**
 * Egységes DSP-modul fejléc az inspektorban: név + BE/KI LED kapcsoló + opcionális A/B választó.
 */
export function ModulePanelHeader({
  title,
  enabled,
  onToggle,
  compare,
  onCompareChange,
  hideCompareWhenOff = false,
  testIdPrefix,
}: ModulePanelHeaderProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);
  const showAb = onCompareChange !== undefined && (!hideCompareWhenOff || enabled);
  const titleRowHidden = useModuleTitleRowHidden();

  if (titleRowHidden && !showAb) return null;

  return (
    <div className="flex flex-col gap-2">
      {!titleRowHidden && (
      <div className="flex items-center justify-between gap-2">
        <h3 className="m-0 text-[13px] font-semibold text-ink leading-tight">{title}</h3>
        <button
          type="button"
          role="switch"
          aria-checked={enabled}
          className="aq-led-switch shrink-0"
          onClick={() => onToggle(!enabled)}
          data-testid={`${testIdPrefix}-toggle`}
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{enabled ? t("mod.btnOn") : t("mod.btnOff")}</span>
        </button>
      </div>
      )}

      {showAb && (
        <div className="flex flex-wrap items-center justify-between gap-1.5">
          <span className="text-[11px] text-ink-muted">{t("ab.hear")}</span>
          <div
            className="aq-seg"
            role="group"
            aria-label={t("ab.hear")}
            title={!enabled ? t("ab.needModule") : undefined}
          >
            <ReasonButton
              reason={!enabled ? t("why.moduleOff") : null}
              aria-pressed={!compare}
              onClick={() => onCompareChange!(false)}
              data-testid={`${testIdPrefix}-ab-processed`}
            >
              {t("ab.processed")}
            </ReasonButton>
            <ReasonButton
              reason={!enabled ? t("why.moduleOff") : null}
              aria-pressed={Boolean(compare)}
              onClick={() => onCompareChange!(true)}
              data-testid={`${testIdPrefix}-ab-original`}
            >
              {t("ab.original")}
            </ReasonButton>
          </div>
        </div>
      )}
    </div>
  );
}

export interface ParamSliderProps {
  label: string;
  value: number;
  /** Az alapérték (dupla kattintás), a beállítás `DEFAULT_…` állandójából; soha nem ide írt szám. */
  def: number;
  min: number;
  max: number;
  smin?: number;
  smax?: number;
  step: number;
  unit?: string;
  sign?: boolean;
  offAt?: number;
  hint?: string;
  badge?: string;
  onChange: (val: number) => void;
  testId?: string;
}

/**
 * Kompakt csúszka + jobbra igazított tabular-nums monospace számmező 340 px inspektorhoz.
 */
export function ParamSlider({
  label,
  value,
  def,
  min,
  max,
  smin,
  smax,
  step,
  unit = "",
  sign = false,
  offAt,
  hint,
  badge,
  onChange,
  testId,
}: ParamSliderProps) {
  const id = useId();
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const dec = step >= 1 ? 0 : step >= 0.1 ? 1 : 2;
  const sliderMin = smin ?? min;
  const sliderMax = smax ?? max;
  const clampedSlider = Math.min(sliderMax, Math.max(sliderMin, value));

  const shown = (v: number) =>
    offAt !== undefined && v <= offAt
      ? t("ctl.off")
      : `${sign && v > 0 ? "+" : ""}${v.toFixed(dec)}${unit ? ` ${unit}` : ""}`;

  return (
    <div className="flex flex-col gap-1">
      <div className="flex items-center justify-between gap-2 text-[12px]">
        <label htmlFor={id} className="text-ink-muted leading-tight">
          {label}
        </label>
        <div className="flex items-center gap-1.5 shrink-0">
          {badge && (
            <span className="text-[10px] font-semibold uppercase tracking-wide px-1.5 py-0.5 rounded-sm bg-warn/20 text-warn-text border border-border">
              {badge}
            </span>
          )}
          <span className="font-mono text-[11px] font-semibold text-accent-text tabular-nums">
            {shown(value)}
          </span>
        </div>
      </div>

      <div className="flex items-center gap-2">
        <input
          type="range"
          min={sliderMin}
          max={sliderMax}
          step={step}
          value={clampedSlider}
          onChange={(e) => onChange(Number(e.target.value))}
          className="aq-range flex-1 min-w-0"
          aria-label={label}
          {...sliderReset(t, shown(def), () => onChange(def))}
        />
        <NumberField
          id={id}
          min={min}
          max={max}
          step={step}
          value={value}
          format={(v) => String(Number(v.toFixed(dec)))}
          onChange={onChange}
          className="aq-num-input w-[74px] shrink-0"
          data-testid={testId}
        />
      </div>

      {hint && <p className="m-0 text-[11px] leading-snug text-ink-subtle">{hint}</p>}
    </div>
  );
}

export interface ParamSelectProps {
  label: string;
  value: number;
  options: ReadonlyArray<{ value: number; label: string }>;
  hint?: string;
  onChange: (val: number) => void;
  testId?: string;
}

export function ParamSelect({ label, value, options, hint, onChange, testId }: ParamSelectProps) {
  const id = useId();
  return (
    <div className="flex flex-col gap-1">
      <label htmlFor={id} className="text-[12px] text-ink-muted leading-tight">
        {label}
      </label>
      <select
        id={id}
        className="aq-select w-full"
        value={value}
        onChange={(e) => onChange(Number(e.target.value))}
        data-testid={testId}
      >
        {options.map((o) => (
          <option key={o.value} value={o.value}>
            {o.label}
          </option>
        ))}
      </select>
      {hint && <p className="m-0 text-[11px] leading-snug text-ink-subtle">{hint}</p>}
    </div>
  );
}

export interface ParamToggleProps {
  label: string;
  checked: boolean;
  hint?: string;
  onChange: (next: boolean) => void;
  testId?: string;
}

export function ParamToggle({ label, checked, hint, onChange, testId }: ParamToggleProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);
  return (
    <div className="flex flex-col gap-1">
      <div className="flex items-center justify-between gap-2 text-[12px]">
        <span className="text-ink-muted leading-tight">{label}</span>
        <button
          type="button"
          role="switch"
          aria-checked={checked}
          className="aq-led-switch shrink-0"
          onClick={() => onChange(!checked)}
          data-testid={testId}
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{checked ? t("mod.btnOn") : t("mod.btnOff")}</span>
        </button>
      </div>
      {hint && <p className="m-0 text-[11px] leading-snug text-ink-subtle">{hint}</p>}
    </div>
  );
}

export function ParamGroup({
  title,
  defaultOpen = true,
  children,
}: {
  title: string;
  defaultOpen?: boolean;
  children: ReactNode;
}) {
  return (
    <details
      open={defaultOpen}
      className="rounded-sm border border-border bg-surface-2 px-2.5 py-2"
    >
      <summary className="cursor-pointer select-none text-[11px] font-semibold uppercase tracking-wider text-ink-muted">
        {title}
      </summary>
      <div className="flex flex-col gap-2.5 pt-2.5">{children}</div>
    </details>
  );
}
