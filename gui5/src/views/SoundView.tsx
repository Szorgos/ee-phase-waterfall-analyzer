import { SlidersHorizontal } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";

function SoundStage() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const activePort = useAppStore((s) => s.activePort);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const bufferSize = useAppStore((s) => s.bufferSize);
  const cpuLoad = useAppStore((s) => s.cpuLoad);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  return (
    <div className="flex flex-col gap-4 max-w-5xl">
      <section className="rounded-md border border-border bg-surface-1 p-5 shadow-[var(--shadow-panel)]">
        <div className="flex items-center justify-between gap-3 mb-3">
          <div className="flex items-center gap-2">
            <SlidersHorizontal size={16} className="text-accent-text" aria-hidden="true" />
            <h1 className="m-0 text-[15px] font-semibold text-ink">{t("view.sound")}</h1>
          </div>
          <span className="font-mono text-[11px] text-ink-muted tabular-nums">
            {phase === "connected" && engineVersion
              ? `${t("ui5.engineVersion", { ver: engineVersion })}${activePort ? ` · :${activePort}` : ""}`
              : phase === "connecting"
                ? t("ui5.connecting")
                : t("ui5.disconnected")}
          </span>
        </div>

        <p className="m-0 text-[13px] text-ink-muted">{t("ui5.stagePlaceholder")}</p>

        <dl className="grid grid-cols-2 sm:grid-cols-4 gap-3 mt-4 mb-0">
          <div className="rounded-sm border border-border bg-surface-2 p-3">
            <dt className="text-[11px] text-ink-subtle uppercase tracking-wide">WS</dt>
            <dd className="m-0 mt-1 font-mono text-[13px] text-ink tabular-nums">
              {phase === "connected" ? t("ui5.connected") : phase === "connecting" ? t("ui5.connecting") : t("ui5.disconnected")}
            </dd>
          </div>
          <div className="rounded-sm border border-border bg-surface-2 p-3">
            <dt className="text-[11px] text-ink-subtle uppercase tracking-wide">Rate</dt>
            <dd className="m-0 mt-1 font-mono text-[13px] text-ink tabular-nums">
              {outputRate ?? sampleRate ? `${outputRate ?? sampleRate} Hz` : "—"}
            </dd>
          </div>
          <div className="rounded-sm border border-border bg-surface-2 p-3">
            <dt className="text-[11px] text-ink-subtle uppercase tracking-wide">Buffer</dt>
            <dd className="m-0 mt-1 font-mono text-[13px] text-ink tabular-nums">
              {bufferSize ? `${bufferSize}` : "—"}
            </dd>
          </div>
          <div className="rounded-sm border border-border bg-surface-2 p-3">
            <dt className="text-[11px] text-ink-subtle uppercase tracking-wide">DSP CPU</dt>
            <dd className="m-0 mt-1 font-mono text-[13px] text-ink tabular-nums">
              {typeof cpuLoad === "number" ? `${cpuLoad.toFixed(1)}%` : "—"}
            </dd>
          </div>
        </dl>
      </section>
    </div>
  );
}

function SoundInspector() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <div className="flex flex-col gap-3">
      <h2 className="m-0 text-[13px] font-semibold text-ink">{t("view.sound")}</h2>
      <p className="m-0 text-[12px] text-ink-muted">{t("ui5.inspectorPlaceholder")}</p>
    </div>
  );
}

export function buildSoundViewSlots(): ViewSlots {
  return {
    stage: <SoundStage />,
    inspector: <SoundInspector />,
  };
}
