import { ChevronRight, X } from "lucide-react";
import { Fragment, useLayoutEffect, useRef, type ReactNode } from "react";
import { COMPRESSOR_CAP } from "@/dsp/compressor";
import { HARMONICS_CAP } from "@/dsp/harmonics";
import { isPhaseSmoothOn } from "@/dsp/phaseSmooth";
import { isSubsonicOn } from "@/dsp/subsonic";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import type { ChainModuleId } from "@/ws/protocol";
import { SoundQualityCard } from "./SoundQualityCard";

interface ChainGroupDef {
  titleKey: string;
  modules: ReadonlyArray<{ id: ChainModuleId; labelKey: string }>;
}

const CHAIN_GROUPS: readonly ChainGroupDef[] = [
  {
    titleKey: "chain.grpTone",
    modules: [
      { id: "eq", labelKey: "mod.eq" },
      { id: "convolver", labelKey: "mod.convolver" },
      { id: "loudness", labelKey: "mod.loudness" },
      { id: "magic", labelKey: "mod.magic" },
    ],
  },
  {
    titleKey: "chain.grpSpace",
    modules: [
      { id: "crossfeed", labelKey: "mod.crossfeed" },
      { id: "stereo", labelKey: "mod.stereo" },
      { id: "bass", labelKey: "mod.bass" },
      { id: "harmonics", labelKey: "mod.harmonics" },
      { id: "compressor", labelKey: "mod.compressor" },
      { id: "mono", labelKey: "mod.mono" },
      { id: "subsonic", labelKey: "ctl.monoSubsonic" },
    ],
  },
  {
    titleKey: "chain.grpDyn",
    modules: [
      { id: "autogain", labelKey: "mod.autogain" },
      { id: "limiter", labelKey: "mod.limiter" },
      { id: "outstage", labelKey: "os.tab" },
      { id: "outputs", labelKey: "mo.tab" },
    ],
  },
] as const;

/**
 * A lenyitott beállításrész. Ha becsukáskor (vagy modulváltáskor) a fókusz benne volt, a fókusz
 * a modul nevének gombjára kerül vissza, hogy ne vesszen el (a cleanup még a DOM eltávolítása előtt fut).
 */
function ModuleParamsRegion({
  id,
  labelledBy,
  detailMode = false,
  children,
}: {
  id: ChainModuleId;
  labelledBy: string;
  detailMode?: boolean;
  children: ReactNode;
}) {
  const ref = useRef<HTMLDivElement>(null);
  useLayoutEffect(() => {
    const el = ref.current;
    return () => {
      if (el && el.contains(document.activeElement)) {
        document.getElementById(labelledBy)?.focus();
      }
    };
  }, [labelledBy]);
  return (
    <div
      ref={ref}
      id={`dsp-params-${id}`}
      role="region"
      aria-labelledby={labelledBy}
      className={
        detailMode
          ? "e2-chain-detail-scroll min-w-0"
          : "ms-1 me-0.5 mt-1 mb-2 ps-2.5 border-s-2 border-border-strong min-w-0"
      }
      data-dsp-params={id}
    >
      {children}
    </div>
  );
}

/**
 * DSP-lánc az inspektorban (DESIGN.md 2. pont, 3 csoport).
 * - A modul nevére kattintás nem kapcsol: más modulnál kijelöl és lenyitja a beállításait,
 *   a kijelöltnél nyit/csuk (harmonika, egyszerre egy; induláskor becsukva, 5.1.1).
 * - A beállítás tartalmát a szülő adja (`renderParams`), a lánc nem importálja a paneleket (DESIGN 2.1).
 * - A jobb szélen külön szemantikus role="switch" BE/KI gomb LED-del (R13, R15).
 * - G2: a bekapcsolt modul neve erős, a kikapcsolté halvány (az állapotot a kapcsoló BE/KI felirata is kiírja, a szín
 *   csak segít); a három csoport címe alatt halvány vonal választja el a blokkokat.
 */
export function DspChainInspector({
  renderParams,
}: {
  renderParams?: (id: ChainModuleId) => ReactNode;
} = {}) {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const modules = useDspStore((s) => s.modules);
  const caps = useDspStore((s) => s.caps);
  const multiout = useDspStore((s) => s.multiout);
  // A Mélyvágás a Mono kapcsolójától függetlenül szól, ezért saját sora van; az állása a `set_mono` értékéből jön
  const subsonicOn = useDspStore(isSubsonicOn);
  const phaseSmoothOn = useDspStore(isPhaseSmoothOn);
  const selectedModule = useDspStore((s) => s.selectedModule);
  const paramsOpen = useDspStore((s) => s.moduleParamsOpen);
  const toggleModuleParams = useDspStore((s) => s.toggleModuleParams);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const dock = useInspectorDockStore((s) => s.dock);
  const isDrawer = useInspectorDockStore((s) => s.isDrawer);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const offline = phase !== "connected";
  const hasMultiout = caps.includes("multiout") || Boolean(multiout);
  /** Csak az a modul látszik, amelyet ez a motor ismer. */
  const known = (id: ChainModuleId) => (id === "outputs" ? hasMultiout : id === "harmonics" ? caps.includes(HARMONICS_CAP) : id === "compressor" ? caps.includes(COMPRESSOR_CAP) : true);
  // Alul (nem fiók): a megnyitott modul a jobb oldali részletpanelben jelenik meg; oldalt/fiókban marad a harmonika.
  const useSideDetail = Boolean(renderParams) && dock === "bottom" && !isDrawer;
  const openMod =
    useSideDetail && paramsOpen
      ? CHAIN_GROUPS.flatMap((g) => g.modules).find(
          (m) => m.id === selectedModule && known(m.id)
        ) ?? null
      : null;

  const isOn = (id: ChainModuleId): boolean =>
    id === "outputs" ? Boolean(multiout?.enabled) : id === "subsonic" ? subsonicOn : Boolean(modules[id]);

  const activeCount =
    Object.values(modules).filter(Boolean).length + (subsonicOn ? 1 : 0) + (phaseSmoothOn ? 1 : 0) + (hasMultiout && multiout?.enabled ? 1 : 0);

  const closeDetail = () => {
    if (!openMod) return;
    const btnId = `dsp-name-${openMod.id}`;
    toggleModuleParams(openMod.id);
    document.getElementById(btnId)?.focus();
  };

  return (
    <>
    <div className="e2-sound-header-bar">
      <SoundQualityCard />
      <div className="flex items-center justify-between gap-2 e2-chain-head">
        <h2 className="m-0 text-[11px] font-semibold uppercase tracking-wider text-ink-subtle">
          {t("chain.title")}
        </h2>
        {/* A közös fázissimításnak nincs sora a láncban (a Mérés nézetben állítható), ezért a neve a szám mellett áll */}
        {hasEngineState && phaseSmoothOn && (
          <span
            className="min-w-0 flex-1 truncate text-end text-[11px] text-ink-muted"
            title={t("phase.smooth.enable")}
            data-testid="dsp-chain-phase-smooth"
          >
            {t("phase.smooth.enable")}
          </span>
        )}
        <span
          className="shrink-0 font-mono text-[11px] text-ink-muted tabular-nums"
          data-testid="dsp-chain-status"
        >
          {hasEngineState
            ? t("chain.activeCount", { n: activeCount })
            : phase === "disconnected"
              ? t("ui5.stateUnavailable")
              : t("ui5.stateLoading")}
        </span>
      </div>
    </div>
    <section
      className="flex flex-col gap-2 pb-3 border-b border-border e2-chain-sec"
      data-bottom-detail={openMod ? "true" : "false"}
      aria-label={t("chain.title")}
    >
      <div className="e2-chain-body">
      <div className="flex flex-col gap-2 e2-chain-groups">
        {CHAIN_GROUPS.map((grp) => {
          const visibleMods = grp.modules.filter((m) => known(m.id));
          return (
            <div key={grp.titleKey} className="flex flex-col gap-0.5 min-w-0 e2-chain-group">
              <div className="text-[10px] font-semibold uppercase tracking-wide text-ink-subtle px-1 pt-0.5 e2-chain-group-title">
                {t(grp.titleKey)}
              </div>
              {visibleMods.map((mod) => {
                const active = isOn(mod.id);
                const selected = selectedModule === mod.id;
                const label = t(mod.labelKey);
                const expandable = Boolean(renderParams);
                const expanded = expandable && selected && paramsOpen;
                const nameId = `dsp-name-${mod.id}`;
                return (
                  <Fragment key={mod.id}>
                  <div
                    className={`flex items-center justify-between gap-2 rounded-sm px-1.5 py-1 border transition-colors ${
                      selected
                        ? "bg-surface-2 border-border-strong"
                        : "bg-transparent border-transparent hover:bg-surface-2/60"
                    }`}
                    data-dsp-row={mod.id}
                    data-on={active ? "true" : "false"}
                  >
                    <button
                      type="button"
                      id={nameId}
                      className={`flex flex-1 min-w-0 items-center gap-1 text-start bg-transparent border-0 p-0 cursor-pointer text-[12px] e2-chain-name ${
                        active ? "font-semibold text-ink" : "font-medium text-ink-muted"
                      }`}
                      onClick={() => toggleModuleParams(mod.id)}
                      aria-pressed={selected}
                      aria-expanded={expandable ? expanded : undefined}
                      aria-controls={expanded ? `dsp-params-${mod.id}` : undefined}
                      title={label}
                    >
                      {expandable && (
                        <ChevronRight
                          aria-hidden="true"
                          size={14}
                          className={`shrink-0 text-ink-subtle transition-transform duration-[90ms] rtl:-scale-x-100 ${
                            expanded && !useSideDetail ? "rotate-90 rtl:-rotate-90" : ""
                          }`}
                        />
                      )}
                      <span className="min-w-0 truncate">{label}</span>
                    </button>
                    <button
                      type="button"
                      role="switch"
                      aria-checked={active}
                      aria-label={`${label} – ${active ? t("mod.on") : t("mod.off")}`}
                      className="aq-led-switch"
                      disabled={offline}
                      aria-disabled={offline || undefined}
                      data-dsp-switch={mod.id}
                      onClick={() => setModuleEnabled(mod.id, !active)}
                    >
                      <span className="aq-led-dot" aria-hidden="true" />
                      <span>{hasEngineState ? (active ? t("mod.btnOn") : t("mod.btnOff")) : "—"}</span>
                    </button>
                  </div>
                  {expanded && renderParams && !useSideDetail && (
                    <ModuleParamsRegion id={mod.id} labelledBy={nameId}>
                      {renderParams(mod.id)}
                    </ModuleParamsRegion>
                  )}
                  </Fragment>
                );
              })}
            </div>
          );
        })}
      </div>

      {openMod && renderParams && (
        <div className="e2-chain-detail" data-testid="dsp-detail-pane">
          <div className="e2-chain-detail-head">
            <span className="text-[12px] font-semibold text-ink truncate">
              {t(openMod.labelKey)}
            </span>
            <button
              type="button"
              className="aq-btn aq-btn-ghost e2-chain-detail-close"
              onClick={closeDetail}
              aria-label={t("np.close")}
              title={t("np.close")}
              data-testid="btn-dsp-detail-close"
            >
              <X size={13} aria-hidden="true" />
            </button>
          </div>
          <ModuleParamsRegion id={openMod.id} labelledBy={`dsp-name-${openMod.id}`} detailMode>
            {renderParams(openMod.id)}
          </ModuleParamsRegion>
        </div>
      )}
      </div>
    </section>
    </>
  );
}
