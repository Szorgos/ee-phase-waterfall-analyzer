import { useMemo, type ReactNode } from "react";
import { BUILTIN_HP_TARGETS, BUILTIN_ROOM_TARGETS, getBuiltinTarget } from "@/dsp/builtinTargets";
import { readProfileMeasurement, readProfileTarget } from "@/dsp/profileTarget";
import {
  autoEqTargetKind,
  classifyIndexItem,
  FLAT_TARGET_ID,
  isFileTargetName,
  targetsForRig,
} from "@/dsp/rigMap";
import { targetKindFromMeta, type TargetCurveDoc, type TargetKind } from "@/dsp/targetLibrary";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { RESEARCH_HP_TARGETS, RESEARCH_IEM_TARGETS, useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { useEqFor } from "./useEqFor";

type T = (key: string, vars?: Record<string, string | number>) => string;

interface SelectOption {
  value: string;
  label: string;
  kind: TargetKind;
  group: "rig" | "room" | "hpBuiltin" | "hpResearch" | "iemBuiltin" | "iemResearch" | "library";
}

/** Egy AutoEq-cél kiírt neve (az `autoeq:` előtag nélküli névből). */
export function autoEqTargetLabel(t: T, name: string): string {
  return isFileTargetName(name) ? t("eqTarget.fileTarget") : name;
}

/** Egy célazonosító kiírt neve; ismeretlen vagy ezen a gépen hiányzó célnál null. */
export function targetLabel(t: T, id: string, libItems: readonly TargetCurveDoc[]): string | null {
  if (id.startsWith("builtin:")) {
    const def = getBuiltinTarget(id.slice("builtin:".length));
    return def ? t(def.labelKey) : null;
  }
  if (id.startsWith("autoeq:")) return autoEqTargetLabel(t, id.slice("autoeq:".length));
  if (id.startsWith("lib:")) return libItems.find((d) => d.id === id.slice("lib:".length))?.meta.name ?? null;
  return null;
}

/**
 * A választható célok csoportosítva: a „Cél” menü és a grafikon fölötti célválasztó közös listája. Az aktív profil
 * mérőfejéhez illő célok elöl állnak.
 */
export function useTargetOptions(): { preferredKind: TargetKind; renderOptions: (slotValue: string | null) => ReactNode } {
  const lang = useAppStore((s) => s.lang);
  const roomResult = useToolsStore((s) => s.room.result);
  const libItems = useTargetLibrary((s) => s.items);
  const showAllKinds = useTargetOverlayStore((s) => s.showAllKinds);
  const ownHeadphone = useTargetOverlayStore((s) => s.ownHeadphone);
  const slots = useTargetOverlayStore((s) => s.slots);
  const entry = useDspStore((s) => (s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined));
  const t: T = (key, vars) => translate(lang, key, vars);

  // Alapértelmezett használati fajta (G3d): a profilé. Ha a profilnak van célja, annak a fajtája; fejhallgató-
  // adatbázisból készült profilnál fejhallgatós (vagy fülhallgatós). Csak ezek után dönt a szobamérés megléte:
  // korábban egy memóriában maradt szobamérés a fejhallgató-profilnál is a szobai célokat hozta előre.
  const measurement = readProfileMeasurement(entry);
  const madeFor = useEqFor();
  const madeForId = madeFor?.state === "ok" ? madeFor.id : undefined;
  const profileKind = readProfileTarget(entry)?.kind ?? (entry?.kind === "autoeq" || measurement ? "hp" : null);
  const preferredKind: TargetKind = (() => {
    if (profileKind && profileKind !== "hp") return profileKind;
    if (!profileKind && roomResult) return "room";
    if (ownHeadphone) {
      const form = classifyIndexItem(ownHeadphone).form;
      if (form === "in-ear" || form === "earbud") return "iem";
    }
    return "headphone";
  })();

  // Összes választható cél felépítése
  const allOptions = useMemo<SelectOption[]>(() => {
    const list: SelectOption[] = [];
    // A mérőfejhez illő célok: előbb az, amelyikre az AutoEq az EQ-t készítette
    const rigIds: string[] = [];
    if (madeForId?.startsWith("autoeq:")) rigIds.push(madeForId);
    if (measurement?.target) rigIds.push(measurement.target);
    if (ownHeadphone) {
      const { rig, form } = classifyIndexItem(ownHeadphone);
      if (rig !== "unknown") {
        for (const n of targetsForRig(rig, form)) if (n !== FLAT_TARGET_ID) rigIds.push(`autoeq:${n}`);
      }
    }
    for (const id of slots) if (id?.startsWith("autoeq:")) rigIds.push(id);
    const research = new Set<string>([...RESEARCH_HP_TARGETS, ...RESEARCH_IEM_TARGETS].map((n) => `autoeq:${n}`));
    const inRig = new Set(ownHeadphone ? rigIds : rigIds.filter((id) => !research.has(id)));
    for (const id of inRig) {
      const name = id.slice("autoeq:".length);
      list.push({ value: id, label: autoEqTargetLabel(t, name), kind: autoEqTargetKind(name), group: "rig" });
    }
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
      if (inRig.has(`autoeq:${name}`)) continue;
      list.push({
        value: `autoeq:${name}`,
        label: `${name} (${t("eqTarget.sourceAutoEq")})`,
        kind: "headphone",
        group: "hpResearch",
      });
    }
    for (const name of RESEARCH_IEM_TARGETS) {
      if (inRig.has(`autoeq:${name}`)) continue;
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
  }, [lang, libItems, measurement?.target, madeForId, ownHeadphone, slots]);

  const visible = new Set<TargetKind>(showAllKinds ? ["room", "headphone", "iem"] : [preferredKind]);

  const renderOptions = (slotValue: string | null): ReactNode => {
    const groups: Array<{ key: SelectOption["group"]; label: string; items: SelectOption[] }> = [
      { key: "rig", label: t("eqTarget.grpRig"), items: [] },
      { key: "room", label: t("eqTarget.grpRoom"), items: [] },
      { key: "hpBuiltin", label: t("eqTarget.grpHpBuiltin"), items: [] },
      { key: "hpResearch", label: t("eqTarget.grpHpResearch"), items: [] },
      { key: "iemBuiltin", label: t("eqTarget.grpIemBuiltin"), items: [] },
      { key: "iemResearch", label: t("eqTarget.grpIemResearch"), items: [] },
      { key: "library", label: t("eqTarget.grpLibrary"), items: [] },
    ];
    const byKey = new Map(groups.map((g) => [g.key, g]));
    for (const opt of allOptions) {
      if (opt.group !== "rig" && !visible.has(opt.kind) && opt.value !== slotValue) continue;
      byKey.get(opt.group)?.items.push(opt);
    }
    return groups
      .filter((g) => g.items.length > 0)
      .map((g) => (
        <optgroup key={g.key} label={g.label}>
          {g.items.map((opt) => (
            <option key={opt.value} value={opt.value}>
              {opt.value === madeForId ? t("eqFor.mark", { name: opt.label }) : opt.label}
            </option>
          ))}
        </optgroup>
      ));
  };

  return { preferredKind, renderOptions };
}
