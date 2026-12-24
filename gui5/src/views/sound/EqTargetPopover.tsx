import { useEffect, useMemo, useState } from "react";
import { Popover } from "@base-ui/react/popover";
import { Crosshair, Download, GitCompareArrows, RotateCcw, SlidersHorizontal, Trash2 } from "lucide-react";
import { readProfileTarget } from "@/dsp/profileTarget";
import { useDspStore } from "@/store/dspStore";
import {
  BUILTIN_HP_TARGETS,
  BUILTIN_ROOM_TARGETS,
  getBuiltinTarget,
  isBuiltinRoomTarget,
} from "@/dsp/builtinTargets";
import { classifyIndexItem } from "@/dsp/rigMap";
import type { TargetNormOption, TolerancePreset } from "@/dsp/targetBand";
import { targetKindFromMeta, type TargetKind } from "@/dsp/targetLibrary";
import { HelpLink } from "@/help/HelpLink";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import {
  RESEARCH_HP_TARGETS,
  RESEARCH_IEM_TARGETS,
  useTargetOverlayStore,
} from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { openCompareView } from "@/views/tools/compare/CompareView";

interface SelectOption {
  value: string;
  label: string;
  kind: TargetKind;
  group: "room" | "hpBuiltin" | "hpResearch" | "iemBuiltin" | "iemResearch" | "library";
}

/**
 * J4 / J4b – „Cél” gomb és felugró panel az EQ-vászon fejlécében.
 * - Legfeljebb 3 célsáv (`select-eq-target-0..2`) és aktív sáv választása (`radio-eq-target-active-0..2`).
 * - Fajtaszűrő: a használathoz illő lista + „Minden cél” (`chk-eq-target-all`).
 * - Tűrés (`select-eq-target-tol`), normalizálás (`select-eq-target-norm`), dőlés (`input-eq-target-tilt`).
 * - „Használat a szobakorrekció céljaként” (`btn-eq-target-use-room`): csak beépített szobacélnál és meglévő
 *   szobamérésnél látszik (egyetlen `measurement_recompute` üzenetet küld).
 * - A `btn-eq-open-compare` a 3b-2 lépésig nem jelenik meg.
 */
export function EqTargetPopover() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const showToast = useSystemStore((s) => s.showToast);

  const roomResult = useToolsStore((s) => s.room.result);
  const applyRoomTargetParams = useToolsStore((s) => s.applyRoomTargetParams);

  const libLoaded = useTargetLibrary((s) => s.loaded);
  const libItems = useTargetLibrary((s) => s.items);

  const slots = useTargetOverlayStore((s) => s.slots);
  const activeSlot = useTargetOverlayStore((s) => s.activeSlot);
  const showAllKinds = useTargetOverlayStore((s) => s.showAllKinds);
  const tolerance = useTargetOverlayStore((s) => s.tolerance);
  const norm = useTargetOverlayStore((s) => s.norm);
  const tiltDbPerOct = useTargetOverlayStore((s) => s.tiltDbPerOct);
  const ownHeadphone = useTargetOverlayStore((s) => s.ownHeadphone);
  const ownHpCurve = useTargetOverlayStore((s) => s.ownHpCurve);
  const ownHpLoading = useTargetOverlayStore((s) => s.ownHpLoading);
  const ownHpError = useTargetOverlayStore((s) => s.ownHpError);
  const remoteLoading = useTargetOverlayStore((s) => s.remoteLoading);
  const remoteErrors = useTargetOverlayStore((s) => s.remoteErrors);

  const setSlotTarget = useTargetOverlayStore((s) => s.setSlotTarget);
  const setActiveSlot = useTargetOverlayStore((s) => s.setActiveSlot);
  const setShowAllKinds = useTargetOverlayStore((s) => s.setShowAllKinds);
  const setTolerance = useTargetOverlayStore((s) => s.setTolerance);
  const setNorm = useTargetOverlayStore((s) => s.setNorm);
  const setTiltDbPerOct = useTargetOverlayStore((s) => s.setTiltDbPerOct);
  const clearTargets = useTargetOverlayStore((s) => s.clearTargets);
  const loadOwnHeadphoneMeasurement = useTargetOverlayStore((s) => s.loadOwnHeadphoneMeasurement);

  const [open, setOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Saját céltár betöltése megnyitáskor (egyszer, localStorage-ból)
  useEffect(() => {
    if (open && !libLoaded) {
      useTargetLibrary.getState().reload();
    }
  }, [open, libLoaded]);

  // Alapértelmezett használati fajta (G3d): a profilé. Ha a profilnak van célja, annak a fajtája; fejhallgató-
  // adatbázisból készült profilnál fejhallgatós (vagy fülhallgatós). Csak ezek után dönt a szobamérés megléte:
  // korábban egy memóriában maradt szobamérés a fejhallgató-profilnál is a szobai célokat hozta előre.
  const profileKind = useDspStore((s) => {
    const entry = s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined;
    return readProfileTarget(entry)?.kind ?? (entry?.kind === "autoeq" ? "hp" : null);
  });
  const preferredKind: TargetKind = useMemo(() => {
    if (profileKind && profileKind !== "hp") return profileKind;
    if (!profileKind && roomResult) return "room";
    if (ownHeadphone) {
      const form = classifyIndexItem(ownHeadphone).form;
      if (form === "in-ear" || form === "earbud") return "iem";
    }
    return "headphone";
  }, [profileKind, roomResult, ownHeadphone]);

  // Összes választható cél felépítése
  const allOptions = useMemo<SelectOption[]>(() => {
    const list: SelectOption[] = [];
    for (const r of BUILTIN_ROOM_TARGETS) {
      list.push({
        value: `builtin:${r.id}`,
        label: t(r.labelKey),
        kind: "room",
        group: "room",
      });
    }
    for (const h of BUILTIN_HP_TARGETS) {
      list.push({
        value: `builtin:${h.id}`,
        label: t(h.labelKey),
        kind: h.kind,
        group: h.kind === "iem" ? "iemBuiltin" : "hpBuiltin",
      });
    }
    for (const name of RESEARCH_HP_TARGETS) {
      list.push({
        value: `autoeq:${name}`,
        label: `${name} (${t("eqTarget.sourceAutoEq")})`,
        kind: "headphone",
        group: "hpResearch",
      });
    }
    for (const name of RESEARCH_IEM_TARGETS) {
      list.push({
        value: `autoeq:${name}`,
        label: `${name} (${t("eqTarget.sourceAutoEq")})`,
        kind: "iem",
        group: "iemResearch",
      });
    }
    for (const doc of libItems) {
      list.push({
        value: `lib:${doc.id}`,
        label: doc.meta.name,
        kind: targetKindFromMeta(doc.meta),
        group: "library",
      });
    }
    return list;
  }, [lang, libItems]);

  const visibleKinds = useMemo<Set<TargetKind>>(() => {
    if (showAllKinds) return new Set<TargetKind>(["room", "headphone", "iem"]);
    return new Set<TargetKind>([preferredKind]);
  }, [showAllKinds, preferredKind]);

  const filledCount = slots.filter(Boolean).length;
  const activeId = slots[activeSlot] ?? slots.find(Boolean) ?? null;

  // Aktív cél metaadatai a súgókhoz és a „Használat a szobakorrekció céljaként” gombhoz
  const activeBuiltin = activeId?.startsWith("builtin:")
    ? getBuiltinTarget(activeId.slice("builtin:".length))
    : undefined;
  const activeBuiltinRoom = isBuiltinRoomTarget(activeBuiltin) ? activeBuiltin : null;
  const canUseForRoom = Boolean(activeBuiltinRoom && roomResult);

  const hasApproxSelected = slots.some((id) => {
    if (!id || !id.startsWith("builtin:")) return false;
    const def = getBuiltinTarget(id.slice("builtin:".length));
    return Boolean(def && def.kind !== "room");
  });

  const hasAutoEqSelected = slots.some((id) => Boolean(id && id.startsWith("autoeq:")));
  const anyAutoEqLoading = Object.values(remoteLoading).some(Boolean);
  const autoEqErrorEntry = Object.entries(remoteErrors).find(
    ([name, err]) => Boolean(err) && slots.includes(`autoeq:${name}`)
  );

  // Sávátlag felirata a tényleges használat szerint
  const activeKind: TargetKind = useMemo(() => {
    if (activeBuiltin) return activeBuiltin.kind;
    if (activeId?.startsWith("lib:")) {
      const doc = libItems.find((d) => d.id === activeId.slice("lib:".length));
      if (doc) return targetKindFromMeta(doc.meta);
    }
    if (activeId?.startsWith("autoeq:")) {
      return activeId.toLowerCase().includes("in-ear") ? "iem" : "headphone";
    }
    return preferredKind;
  }, [activeBuiltin, activeId, libItems, preferredKind]);

  const normBandLabel =
    activeKind === "room" ? t("eqTarget.normBandRoom") : t("eqTarget.normBandHp");

  const handleUseForRoom = () => {
    if (!activeBuiltinRoom || !roomResult) return;
    const ok = applyRoomTargetParams({
      target: activeBuiltinRoom.roomParams.model,
      bassDb: activeBuiltinRoom.roomParams.bassDb,
      trebleDb: activeBuiltinRoom.roomParams.trebleDb,
      kneeHz: activeBuiltinRoom.roomParams.kneeHz,
    });
    if (ok) {
      showToast(t("eqTarget.roomApplied", { name: t(activeBuiltinRoom.labelKey) }), "ok");
    }
  };

  const renderGroupedOptions = (slotValue: string | null) => {
    const groups: Array<{ key: SelectOption["group"]; label: string; items: SelectOption[] }> = [
      { key: "room", label: t("eqTarget.grpRoom"), items: [] },
      { key: "hpBuiltin", label: t("eqTarget.grpHpBuiltin"), items: [] },
      { key: "hpResearch", label: t("eqTarget.grpHpResearch"), items: [] },
      { key: "iemBuiltin", label: t("eqTarget.grpIemBuiltin"), items: [] },
      { key: "iemResearch", label: t("eqTarget.grpIemResearch"), items: [] },
      { key: "library", label: t("eqTarget.grpLibrary"), items: [] },
    ];
    const byKey = new Map(groups.map((g) => [g.key, g]));
    for (const opt of allOptions) {
      if (!visibleKinds.has(opt.kind) && opt.value !== slotValue) continue;
      byKey.get(opt.group)?.items.push(opt);
    }
    return groups
      .filter((g) => g.items.length > 0)
      .map((g) => (
        <optgroup key={g.key} label={g.label}>
          {g.items.map((opt) => (
            <option key={opt.value} value={opt.value}>
              {opt.label}
            </option>
          ))}
        </optgroup>
      ));
  };

  return (
    <Popover.Root open={open} onOpenChange={setOpen}>
      <Popover.Trigger
        className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
        data-on={filledCount > 0 ? "true" : undefined}
        aria-expanded={open}
        title={t("eqTarget.btnTitle")}
        data-testid="btn-eq-target"
      >
        <Crosshair size={12} aria-hidden="true" />
        <span>{t("eqTarget.btn")}</span>
        {filledCount > 0 && (
          <span className="font-mono text-[10px] tabular-nums opacity-85" data-testid="eq-target-count">
            ({filledCount})
          </span>
        )}
      </Popover.Trigger>

      <Popover.Portal>
        <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="end">
          <Popover.Popup
            className="aq-popover-panel aq-eq-target-popover"
            data-testid="eq-target-popover"
          >
            <div className="flex items-center justify-between gap-2 pb-1.5 border-b border-border">
              <span className="text-[12px] font-semibold text-ink me-auto">{t("eqTarget.panelTitle")}</span>
                <HelpLink topic="tool.target" short />
              {filledCount > 0 && (
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
                  onClick={clearTargets}
                  title={t("eqTarget.clearTitle")}
                  data-testid="btn-eq-target-clear"
                >
                  <Trash2 size={12} aria-hidden="true" />
                  <span>{t("eqTarget.clear")}</span>
                </button>
              )}
            </div>

            {/* 3 célválasztó sor + aktív sáv rádiógomb */}
            <div className="flex flex-col gap-1.5" role="radiogroup" aria-label={t("eqTarget.activeLabel")}>
              {([0, 1, 2] as const).map((idx) => {
                const val = slots[idx] ?? "";
                const isActive = activeSlot === idx && Boolean(val);
                return (
                  <div key={idx} className="flex items-center gap-1.5">
                    <input
                      type="radio"
                      name="eq-target-active"
                      checked={isActive}
                      aria-checked={isActive}
                      disabled={!val}
                      aria-label={t("eqTarget.slotActive", { n: idx + 1 })}
                      title={t("eqTarget.slotActive", { n: idx + 1 })}
                      onChange={() => setActiveSlot(idx)}
                      data-testid={`radio-eq-target-active-${idx}`}
                      className="shrink-0 accent-[var(--accent)]"
                    />
                    <select
                      className="aq-select aq-eq-ctl-sm flex-1 min-w-0"
                      value={val}
                      aria-label={t("eqTarget.slotLabel", { n: idx + 1 })}
                      onChange={(e) => setSlotTarget(idx, e.target.value || null)}
                      data-testid={`select-eq-target-${idx}`}
                    >
                      <option value="">{t("eqTarget.none")}</option>
                      {renderGroupedOptions(slots[idx])}
                    </select>
                  </div>
                );
              })}
            </div>

            {/* Fajtaszűrő: „Minden cél” */}
            <label className="flex items-center gap-2 text-[12px] text-ink-muted cursor-pointer select-none">
              <input
                type="checkbox"
                checked={showAllKinds}
                onChange={(e) => setShowAllKinds(e.target.checked)}
                data-testid="chk-eq-target-all"
                className="accent-[var(--accent)]"
              />
              <span>{t("eqTarget.showAll")}</span>
            </label>

            {/* Tűrés és normalizálás */}
            <div className="grid grid-cols-2 gap-2">
              <label className="flex flex-col gap-1 text-[11px] text-ink-muted">
                <span>{t("eqTarget.tolerance")}</span>
                <select
                  className="aq-select aq-eq-ctl-sm w-full"
                  value={tolerance}
                  onChange={(e) => setTolerance(e.target.value as TolerancePreset)}
                  data-testid="select-eq-target-tol"
                >
                  <option value="tight">{t("eqTarget.tolTight")}</option>
                  <option value="normal">{t("eqTarget.tolNormal")}</option>
                  <option value="wide">{t("eqTarget.tolWide")}</option>
                </select>
              </label>

              <label className="flex flex-col gap-1 text-[11px] text-ink-muted">
                <span>{t("eqTarget.norm")}</span>
                <select
                  className="aq-select aq-eq-ctl-sm w-full"
                  value={norm}
                  onChange={(e) => setNorm(e.target.value as TargetNormOption)}
                  data-testid="select-eq-target-norm"
                >
                  <option value="band">{normBandLabel}</option>
                  <option value="1k">{t("eqTarget.norm1k")}</option>
                  <option value="500">{t("eqTarget.norm500")}</option>
                </select>
              </label>
            </div>

            {/* Dőlés (dB/oktáv, 1 kHz körül; csak a megjelenítést dönti) */}
            <div className="flex flex-col gap-1">
              <div className="flex items-center justify-between text-[11px] text-ink-muted">
                <label htmlFor="eq-target-tilt-input">{t("eqTarget.tilt")}</label>
                <div className="flex items-center gap-1.5">
                  <span className="font-mono tabular-nums text-ink">
                    {tiltDbPerOct > 0 ? `+${tiltDbPerOct.toFixed(1)}` : tiltDbPerOct.toFixed(1)}{" "}
                    {t("eqTarget.tiltUnit")}
                  </span>
                  {Math.abs(tiltDbPerOct) > 0.01 && (
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-icon-btn h-[20px] min-h-[20px]"
                      onClick={() => setTiltDbPerOct(0)}
                      aria-label={t("eqTarget.tiltReset")}
                      title={t("eqTarget.tiltReset")}
                      data-testid="btn-eq-target-tilt-reset"
                    >
                      <RotateCcw size={11} aria-hidden="true" />
                    </button>
                  )}
                </div>
              </div>
              <input
                id="eq-target-tilt-input"
                type="range"
                min={-3}
                max={3}
                step={0.1}
                value={tiltDbPerOct}
                onChange={(e) => setTiltDbPerOct(Number(e.target.value))}
                className="aq-range w-full"
                title={t("eqTarget.tiltHint")}
                data-testid="input-eq-target-tilt"
              />
            </div>

            {/* Saját fejhallgató mérésének állapota (7. elem: letöltés csak kattintásra) */}
            {!roomResult && ownHeadphone && !ownHpCurve && (
              <div className="flex items-center justify-between gap-2 pt-1.5 border-t border-border">
                <span className="text-[11px] text-ink-muted truncate" title={ownHeadphone.name}>
                  {t("eqTarget.ownHpCachedMissing", { name: ownHeadphone.name })}
                </span>
                <button
                  type="button"
                  className="aq-btn aq-eq-ctl-sm shrink-0"
                  disabled={ownHpLoading}
                  onClick={() => void loadOwnHeadphoneMeasurement()}
                  data-testid="btn-eq-target-load-hp"
                >
                  <Download size={12} aria-hidden="true" />
                  <span>{ownHpLoading ? t("eqTarget.loading") : t("eqTarget.loadHpMeas")}</span>
                </button>
              </div>
            )}
            {ownHpError && (
              <p className="text-[11px] text-warn m-0" role="status">
                {t("eqTarget.loadError")}
              </p>
            )}

            {/* AutoEq kutatási cél betöltés / hiba */}
            {anyAutoEqLoading && (
              <p className="text-[11px] text-ink-muted m-0" role="status">
                {t("eqTarget.loadingResearch")}
              </p>
            )}
            {autoEqErrorEntry && (
              <p className="text-[11px] text-warn m-0" role="status">
                {t("eqTarget.researchError", { name: autoEqErrorEntry[0] })}
              </p>
            )}

            {/* Megjegyzések: közelítés / AutoEq forrás */}
            {(hasApproxSelected || hasAutoEqSelected) && (
              <p className="text-[11px] text-ink-subtle leading-snug m-0" data-testid="eq-target-hint">
                {hasApproxSelected && t("eqTarget.approxHint")}
                {hasApproxSelected && hasAutoEqSelected ? " " : ""}
                {hasAutoEqSelected && t("eqTarget.autoEqHint")}
              </p>
            )}

            {/* „Használat a szobakorrekció céljaként”: csak beépített szobacélnál és meglévő mérésnél */}
            {canUseForRoom && (
              <div className="pt-1.5 border-t border-border">
                <button
                  type="button"
                  className="aq-btn aq-btn-primary aq-eq-ctl-sm w-full justify-center"
                  disabled={offline}
                  aria-disabled={offline || undefined}
                  onClick={handleUseForRoom}
                  data-testid="btn-eq-target-use-room"
                >
                  <SlidersHorizontal size={12} aria-hidden="true" />
                  <span>{t("eqTarget.useForRoom")}</span>
                </button>
              </div>
            )}

            {/* J5 – Összevetés oldal megnyitása */}
            <div className="pt-1.5 border-t border-border">
              <button
                type="button"
                className="aq-btn aq-eq-ctl-sm w-full justify-center"
                onClick={() => {
                  setOpen(false);
                  openCompareView();
                }}
                data-testid="btn-eq-open-compare"
              >
                <GitCompareArrows size={12} aria-hidden="true" />
                <span>{t("hpc.openCompare")}</span>
              </button>
            </div>
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}
