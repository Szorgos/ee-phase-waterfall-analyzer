/**
 * Profilválasztó lenyíló lista: soronként típusjel (EQ, Convolver, EQ + Convolver) és kis EQ-görbe, elöl a Hangfal és
 * a Fejhallgató csoport, utána ABC-sorrend betűfejlécekkel; kereső, típusszűrő és helyben átnevezés (F2 vagy ceruza).
 */
import { useCallback, useEffect, useId, useMemo, useRef, useState, type KeyboardEvent } from "react";
import { Popover } from "@base-ui/react/popover";
import { Activity, ChevronDown, Pencil, SlidersVertical, X } from "lucide-react";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import { readProfileChain } from "@/dsp/profileChain";
import {
  buildMiniCurvePath,
  computeProfileMiniCurve,
  describeMiniCurve,
} from "@/dsp/profileMiniCurve";
import {
  profileBandCount,
  profileInitial,
  profileMatchesFilter,
  profileType,
  sortProfileNames,
  type ProfileTypeFilter,
  type ProfileTypeId,
} from "@/dsp/profileList";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useQuickProfiles } from "@/store/quickProfilesStore";
import { useToolsStore } from "@/store/toolsStore";
import type { AutoProfileConfig, SinkInfo } from "@/ws/protocol";
import { ChainTag } from "@/views/sound/ProfileChainUi";
import type { ProfileMismatch } from "@/store/profileMatch";

export type ProfileGroupId = "speaker" | "headphone" | "other";

export interface ProfileGroup {
  id: ProfileGroupId;
  labelKey: string;
  names: string[];
}

const ROW_HEIGHT = 52;
const HEADER_HEIGHT = 28;
const OVERSCAN = 4;
const DEFAULT_VIEWPORT_H = 420;
const CURVE_W = 84;
const CURVE_H = 30;

type TranslateFn = (key: string, vars?: Record<string, string | number>) => string;

/**
 * A profil csoportja kizárólag a program által már ismert adatokból:
 * gyorsváltó-szerep és eszközhöz / kategóriához rendelés. Névből nem találgat.
 */
export function resolveProfileGroup(
  name: string,
  quickSpeaker: string | null,
  quickHeadphone: string | null,
  autoProfile: AutoProfileConfig,
  outputSinks: readonly SinkInfo[]
): ProfileGroupId {
  if (quickSpeaker === name) return "speaker";
  if (quickHeadphone === name) return "headphone";
  if (autoProfile.mappings.speakers === name) return "speaker";
  if (autoProfile.mappings.headphones === name) return "headphone";

  for (const [sinkKey, profName] of Object.entries(autoProfile.devices)) {
    if (profName !== name) continue;
    const sink = outputSinks.find((s) => s.name === sinkKey || (s.desc && s.desc === sinkKey));
    if (!sink) continue;
    const kind = sink.name === "default" ? sink.devKind : sink.kind;
    if (kind === "speakers" || kind === "speaker") return "speaker";
    if (kind === "headphones" || kind === "headset" || kind === "headphone") return "headphone";
  }

  return "other";
}

/** Profilok csoportosítása (Hangfal, Fejhallgató, Többi); üres csoport nem kerül bele. */
export function buildProfileGroups(
  names: readonly string[],
  quickSpeaker: string | null,
  quickHeadphone: string | null,
  autoProfile: AutoProfileConfig,
  outputSinks: readonly SinkInfo[]
): ProfileGroup[] {
  const buckets: Record<ProfileGroupId, string[]> = {
    speaker: [],
    headphone: [],
    other: [],
  };
  for (const name of names) {
    const g = resolveProfileGroup(name, quickSpeaker, quickHeadphone, autoProfile, outputSinks);
    buckets[g].push(name);
  }
  const order: ReadonlyArray<{ id: ProfileGroupId; labelKey: string }> = [
    { id: "speaker", labelKey: "quick.speaker" },
    { id: "headphone", labelKey: "quick.headphone" },
    { id: "other", labelKey: "preset.groupOther" },
  ];
  return order
    .filter((g) => buckets[g.id].length > 0)
    .map((g) => ({ id: g.id, labelKey: g.labelKey, names: buckets[g.id] }));
}

/** Rövid leíró sor a profil neve alá: sávok száma, szűrőfájl, „Teljes lánc”. A típust külön jel mutatja. */
export function buildProfileSubtitle(t: TranslateFn, entry: PresetEntry | undefined): string {
  if (!entry) return "";
  const parts: string[] = [];
  const bandCount = profileBandCount(entry);
  const type = profileType(entry);
  if (bandCount > 0) parts.push(t("preset.bandsCount", { n: bandCount }));
  if (type !== "eq") parts.push(t("preset.filterFile"));
  if (parts.length === 0) parts.push(t("preset.noBands"));
  if (readProfileChain(entry)) parts.push(t("chainp.tag"));
  return parts.join(" · ");
}

export function profileTypeLabel(t: TranslateFn, type: ProfileTypeId): string {
  if (type === "eq") return "EQ";
  return type === "conv" ? t("mod.convolver") : `EQ + ${t("mod.convolver")}`;
}

/** Típusjel: ikon és felirat; a szűrőfájlos profil kerete szaggatott, így szín nélkül is elválik. */
function ProfileTypeTag({ type, t }: { type: ProfileTypeId; t: TranslateFn }) {
  return (
    <span className="aq-profile-type" data-type={type} aria-hidden="true" data-testid="preset-type">
      {type !== "conv" && <SlidersVertical size={14} className="aq-profile-type-eq" />}
      {type !== "eq" && <Activity size={14} className="aq-profile-type-conv" />}
      <span>{profileTypeLabel(t, type)}</span>
    </span>
  );
}

const TYPE_FILTERS: readonly ProfileTypeFilter[] = ["all", "eq", "conv"];

type VirtualItem =
  | { kind: "header"; id: ProfileGroupId; label: string; top: number; height: number }
  | { kind: "letter"; label: string; key: string; top: number; height: number }
  | { kind: "option"; name: string; optionIndex: number; top: number; height: number };

interface ProfilePickerProps {
  profile: {
    mismatch: ProfileMismatch | null;
    value: string;
    choose: (name: string) => void;
  };
}

function MiniCurveSvg({ entry, t }: { entry: PresetEntry; t: TranslateFn }) {
  const curve = computeProfileMiniCurve(entry);
  const pathL = buildMiniCurvePath(curve.clampedL, CURVE_W, CURVE_H, 2);
  const pathR = curve.clampedR ? buildMiniCurvePath(curve.clampedR, CURVE_W, CURVE_H, 2) : null;

  return (
    <span className="aq-profile-curve-col" aria-hidden="true">
      <span className="aq-profile-curve-box">
        <svg
          className="aq-profile-curve-svg"
          viewBox={`0 0 ${CURVE_W} ${CURVE_H}`}
          width={CURVE_W}
          height={CURVE_H}
          preserveAspectRatio="none"
          data-testid="preset-mini-curve"
        >
          <line
            x1="0"
            y1={CURVE_H / 2}
            x2={CURVE_W}
            y2={CURVE_H / 2}
            className="aq-profile-curve-zero"
          />
          {pathR && <path d={pathR} className="aq-profile-curve-path aq-profile-curve-path-r" />}
          <path d={pathL} className="aq-profile-curve-path" />
        </svg>
      </span>
      {curve.hasConvolver && (
        <span
          className="aq-profile-conv-badge"
          title={t("preset.curveConvolverTip")}
          data-testid="preset-convolver-badge"
        >
          {t("preset.curveConvolverBadge")}
        </span>
      )}
    </span>
  );
}

/** Egyetlen látható sor a listában (csak látható sornál fut le a görbe-számítás). */
function ProfileOptionRow({
  id,
  name,
  entry,
  isLiveActive,
  isHighlighted,
  optionIndex,
  totalOptions,
  top,
  height,
  renaming,
  renameDraft,
  renameError,
  renameInputRef,
  onSelect,
  onHover,
  onStartRename,
  onRenameDraftChange,
  onCommitRename,
  onCancelRename,
  t,
}: {
  id: string;
  name: string;
  entry: PresetEntry;
  isLiveActive: boolean;
  isHighlighted: boolean;
  optionIndex: number;
  totalOptions: number;
  top: number;
  height: number;
  renaming: boolean;
  renameDraft: string;
  renameError: string | null;
  renameInputRef: React.RefObject<HTMLInputElement | null>;
  onSelect: (name: string) => void;
  onHover: (idx: number) => void;
  onStartRename: (name: string) => void;
  onRenameDraftChange: (v: string) => void;
  onCommitRename: () => void;
  onCancelRename: () => void;
  t: TranslateFn;
}) {
  const curve = computeProfileMiniCurve(entry);
  const subtitle = buildProfileSubtitle(t, entry);
  const type = profileType(entry);
  // Szűrőfájlos profilnál nincs EQ-görbe: a „nem módosít” sem állna meg, a szűrő hatása itt nem látszik
  const accessibleName = [name, profileTypeLabel(t, type), subtitle, type === "conv" ? "" : describeMiniCurve(curve, t)]
    .filter(Boolean)
    .join(", ");

  return (
    <div
      id={id}
      role="option"
      aria-selected={isLiveActive}
      aria-setsize={totalOptions}
      aria-posinset={optionIndex + 1}
      aria-label={accessibleName}
      className="aq-profile-row"
      style={{ position: "absolute", top, left: 0, right: 0, height }}
      data-active={isLiveActive || undefined}
      data-highlighted={isHighlighted || undefined}
      data-preset-name={name}
      data-testid={`preset-option-${optionIndex}`}
      onMouseEnter={() => onHover(optionIndex)}
      onClick={() => {
        if (!renaming) onSelect(name);
      }}
    >
      <ProfileTypeTag type={type} t={t} />

      <span className="aq-profile-text">
        {renaming ? (
          <>
            <input
              ref={renameInputRef}
              type="text"
              className="aq-profile-rename-input"
              value={renameDraft}
              aria-label={t("preset.promptRename")}
              aria-invalid={renameError ? true : undefined}
              data-testid="input-preset-inline-rename"
              onClick={(e) => e.stopPropagation()}
              onMouseDown={(e) => e.stopPropagation()}
              onChange={(e) => onRenameDraftChange(e.target.value)}
              onKeyDown={(e) => {
                e.stopPropagation();
                if (e.key === "Enter") {
                  e.preventDefault();
                  onCommitRename();
                } else if (e.key === "Escape") {
                  e.preventDefault();
                  onCancelRename();
                }
              }}
            />
            {renameError ? (
              <span className="aq-profile-rename-err" role="alert" data-testid="preset-rename-error">
                {renameError}
              </span>
            ) : (
              <span className="aq-profile-sub" aria-hidden="true">
                {subtitle}
              </span>
            )}
          </>
        ) : (
          <>
            <span className="aq-profile-name" title={name}>
              {name}
            </span>
            <span className="aq-profile-sub" title={subtitle}>
              {subtitle}
            </span>
          </>
        )}
      </span>

      {!renaming && (
        <button
          type="button"
          tabIndex={-1}
          className="aq-profile-rename-btn"
          aria-label={t("preset.renameRow", { name })}
          title={t("preset.renameRow", { name })}
          data-testid="btn-preset-inline-rename"
          onMouseDown={(e) => e.stopPropagation()}
          onClick={(e) => {
            e.stopPropagation();
            onStartRename(name);
          }}
        >
          <Pencil size={13} aria-hidden="true" />
        </button>
      )}

      {type !== "conv" && <MiniCurveSvg entry={entry} t={t} />}
    </div>
  );
}

export function ProfilePicker({ profile }: ProfilePickerProps) {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const presetsDoc: PresetsDoc = useDspStore((s) => s.presetsDoc);
  const renamePreset = useDspStore((s) => s.renamePreset);
  const outputSinks = useDspStore((s) => s.outputSinks);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const quickSpeaker = useQuickProfiles((s) => s.speaker);
  const quickHeadphone = useQuickProfiles((s) => s.headphone);

  const t: TranslateFn = useCallback(
    (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars),
    [lang]
  );

  const listboxId = useId();
  const triggerRef = useRef<HTMLButtonElement | null>(null);
  const listRef = useRef<HTMLDivElement | null>(null);
  const searchRef = useRef<HTMLInputElement | null>(null);
  const renameInputRef = useRef<HTMLInputElement | null>(null);
  const typeaheadRef = useRef<{ buf: string; timer: ReturnType<typeof setTimeout> | null }>({
    buf: "",
    timer: null,
  });

  const [open, setOpen] = useState(false);
  const [query, setQuery] = useState("");
  const [typeFilter, setTypeFilter] = useState<ProfileTypeFilter>("all");
  const [highlightedIndex, setHighlightedIndex] = useState(0);
  const [scrollTop, setScrollTop] = useState(0);
  const [viewportH, setViewportH] = useState(DEFAULT_VIEWPORT_H);

  // Helyben átnevezés állapota
  const [renamingName, setRenamingName] = useState<string | null>(null);
  const [renameDraft, setRenameDraft] = useState("");
  const [renameError, setRenameError] = useState<string | null>(null);

  const presetNames = useMemo(
    () => sortProfileNames(Object.keys(presetsDoc.presets), lang),
    [presetsDoc.presets, lang]
  );
  const activePreset = presetsDoc.active;
  const activeEntry = activePreset ? presetsDoc.presets[activePreset] : undefined;
  const chainFace = Boolean(readProfileChain(activeEntry)) && !profile.mismatch;

  const needle = query.trim().toLocaleLowerCase();
  const foundNames = useMemo(
    () => (needle ? presetNames.filter((n) => n.toLocaleLowerCase().includes(needle)) : presetNames),
    [presetNames, needle]
  );
  /** A típusszűrők a keresés találatain belül számolnak. */
  const namesByFilter = useMemo(() => {
    const pick = (f: ProfileTypeFilter) =>
      foundNames.filter((n) => profileMatchesFilter(presetsDoc.presets[n]!, f));
    return { all: foundNames, eq: pick("eq"), conv: pick("conv") };
  }, [foundNames, presetsDoc.presets]);
  const filteredNames = namesByFilter[typeFilter];

  const groups = useMemo(
    () => buildProfileGroups(filteredNames, quickSpeaker, quickHeadphone, autoProfile, outputSinks),
    [filteredNames, quickSpeaker, quickHeadphone, autoProfile, outputSinks]
  );

  // Csak akkor jelenítjük meg a „Többi” fejlécet, ha legalább egy Hangfal / Fejhallgató csoport is látszik
  const showHeaders = groups.some((g) => g.id !== "other");

  const { items, flatOptions, totalHeight } = useMemo(() => {
    const out: VirtualItem[] = [];
    const opts: Array<{ name: string; top: number; height: number }> = [];
    let y = 0;
    for (const g of groups) {
      if (showHeaders) {
        out.push({ kind: "header", id: g.id, label: t(g.labelKey), top: y, height: HEADER_HEIGHT });
        y += HEADER_HEIGHT;
      }
      let letter = "";
      for (const name of g.names) {
        const initial = g.id === "other" ? profileInitial(name, lang) : "";
        if (initial !== letter) {
          letter = initial;
          out.push({ kind: "letter", label: initial, key: `${initial}-${opts.length}`, top: y, height: HEADER_HEIGHT });
          y += HEADER_HEIGHT;
        }
        const optionIndex = opts.length;
        out.push({ kind: "option", name, optionIndex, top: y, height: ROW_HEIGHT });
        opts.push({ name, top: y, height: ROW_HEIGHT });
        y += ROW_HEIGHT;
      }
    }
    return { items: out, flatOptions: opts, totalHeight: y };
  }, [groups, showHeaders, lang, t]);

  // Kijelölés határain belül tartása szűrés után
  useEffect(() => {
    if (flatOptions.length === 0) {
      setHighlightedIndex(-1);
    } else if (highlightedIndex < 0 || highlightedIndex >= flatOptions.length) {
      setHighlightedIndex(0);
    }
  }, [flatOptions.length, highlightedIndex]);

  const scrollOptionIntoView = useCallback(
    (idx: number) => {
      const opt = flatOptions[idx];
      const el = listRef.current;
      if (!opt || !el) return;
      const vh = el.clientHeight || DEFAULT_VIEWPORT_H;
      const curTop = el.scrollTop;
      if (opt.top < curTop) {
        el.scrollTop = opt.top;
        setScrollTop(opt.top);
      } else if (opt.top + opt.height > curTop + vh) {
        const nextTop = opt.top + opt.height - vh;
        el.scrollTop = nextTop;
        setScrollTop(nextTop);
      }
    },
    [flatOptions]
  );

  const closeAndFocusTrigger = useCallback(() => {
    setOpen(false);
    setRenamingName(null);
    setRenameError(null);
    setQuery("");
    setTypeFilter("all");
    // Fókusz visszaállítása a profilválasztó gombra
    requestAnimationFrame(() => {
      triggerRef.current?.focus();
    });
  }, []);

  const handleOpenChange = useCallback(
    (nextOpen: boolean) => {
      if (nextOpen && offline) return;
      setOpen(nextOpen);
      if (nextOpen) {
        setQuery("");
        setRenamingName(null);
        setRenameError(null);
        setScrollTop(0);
        const activeIdx = activePreset ? flatOptions.findIndex((o) => o.name === activePreset) : -1;
        setHighlightedIndex(activeIdx >= 0 ? activeIdx : flatOptions.length > 0 ? 0 : -1);
      } else {
        setRenamingName(null);
        setRenameError(null);
        setQuery("");
        setTypeFilter("all");
      }
    },
    [offline, activePreset, flatOptions]
  );

  // A felugró ablak a nyitás után kerül a lapra: a lista a felcsatolásakor áll az aktív sorra (középre)
  const openStateRef = useRef({ flatOptions, activePreset });
  openStateRef.current = { flatOptions, activePreset };
  const attachList = useCallback((el: HTMLDivElement | null) => {
    listRef.current = el;
    if (!el) return;
    const vh = el.clientHeight || DEFAULT_VIEWPORT_H;
    setViewportH(vh);
    const { flatOptions: opts, activePreset: name } = openStateRef.current;
    const opt = opts.find((o) => o.name === name);
    if (!opt) return;
    const top = Math.max(0, opt.top - (vh - opt.height) / 2);
    el.scrollTop = top;
    setScrollTop(top);
  }, []);

  // Helyben átnevezés elindításakor fókusz + szöveg kijelölése
  useEffect(() => {
    if (!renamingName) return;
    const inp = renameInputRef.current;
    if (inp) {
      inp.focus();
      inp.select();
    }
  }, [renamingName]);

  const startRename = useCallback((name: string) => {
    setRenamingName(name);
    setRenameDraft(name);
    setRenameError(null);
  }, []);

  const cancelRename = useCallback(() => {
    setRenamingName(null);
    setRenameError(null);
    requestAnimationFrame(() => {
      listRef.current?.focus({ preventScroll: true });
    });
  }, []);

  const commitRename = useCallback(() => {
    if (!renamingName) return;
    const res = renamePreset(renamingName, renameDraft);
    if (res.ok) {
      setRenamingName(null);
      setRenameError(null);
      requestAnimationFrame(() => {
        listRef.current?.focus({ preventScroll: true });
      });
      return;
    }
    if (res.reason === "same") {
      cancelRename();
      return;
    }
    if (res.reason === "empty") {
      setRenameError(t("preset.renameEmpty"));
      return;
    }
    if (res.reason === "duplicate") {
      setRenameError(t("preset.renameDuplicate"));
      return;
    }
    cancelRename();
  }, [renamingName, renameDraft, renamePreset, cancelRename, t]);

  const handleSelect = useCallback(
    (name: string) => {
      profile.choose(name);
      closeAndFocusTrigger();
    },
    [profile, closeAndFocusTrigger]
  );

  const moveHighlight = useCallback(
    (delta: number) => {
      if (flatOptions.length === 0) return;
      const next =
        highlightedIndex < 0
          ? 0
          : (highlightedIndex + delta + flatOptions.length) % flatOptions.length;
      setHighlightedIndex(next);
      scrollOptionIntoView(next);
    },
    [flatOptions.length, highlightedIndex, scrollOptionIntoView]
  );

  const handleTypeahead = useCallback(
    (ch: string) => {
      if (flatOptions.length === 0) return;
      const st = typeaheadRef.current;
      if (st.timer) clearTimeout(st.timer);
      st.buf += ch.toLocaleLowerCase();
      st.timer = setTimeout(() => {
        st.buf = "";
        st.timer = null;
      }, 600);

      const start = Math.max(0, highlightedIndex);
      for (let step = 0; step < flatOptions.length; step++) {
        const idx = (start + (st.buf.length === 1 ? step + 1 : step)) % flatOptions.length;
        if (flatOptions[idx]!.name.toLocaleLowerCase().startsWith(st.buf)) {
          setHighlightedIndex(idx);
          scrollOptionIntoView(idx);
          return;
        }
      }
    },
    [flatOptions, highlightedIndex, scrollOptionIntoView]
  );

  const handleListKeyDown = useCallback(
    (e: KeyboardEvent<HTMLDivElement>) => {
      if (renamingName) return;
      if (e.key === "ArrowDown") {
        e.preventDefault();
        moveHighlight(1);
      } else if (e.key === "ArrowUp") {
        e.preventDefault();
        moveHighlight(-1);
      } else if (e.key === "Home") {
        e.preventDefault();
        if (flatOptions.length > 0) {
          setHighlightedIndex(0);
          scrollOptionIntoView(0);
        }
      } else if (e.key === "End") {
        e.preventDefault();
        if (flatOptions.length > 0) {
          const last = flatOptions.length - 1;
          setHighlightedIndex(last);
          scrollOptionIntoView(last);
        }
      } else if (e.key === "Enter" || e.key === " ") {
        e.preventDefault();
        const opt = flatOptions[highlightedIndex];
        if (opt) handleSelect(opt.name);
      } else if (e.key === "F2") {
        e.preventDefault();
        const opt = flatOptions[highlightedIndex];
        if (opt) startRename(opt.name);
      } else if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        closeAndFocusTrigger();
      } else if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !e.altKey) {
        e.preventDefault();
        handleTypeahead(e.key);
      }
    },
    [
      renamingName,
      moveHighlight,
      flatOptions,
      highlightedIndex,
      scrollOptionIntoView,
      handleSelect,
      startRename,
      closeAndFocusTrigger,
      handleTypeahead,
    ]
  );

  const handleSearchKeyDown = useCallback(
    (e: KeyboardEvent<HTMLInputElement>) => {
      if (e.key === "ArrowDown") {
        e.preventDefault();
        moveHighlight(1);
      } else if (e.key === "ArrowUp") {
        e.preventDefault();
        moveHighlight(-1);
      } else if (e.key === "Enter") {
        e.preventDefault();
        const opt = flatOptions[highlightedIndex] ?? flatOptions[0];
        if (opt) handleSelect(opt.name);
      } else if (e.key === "F2") {
        e.preventDefault();
        const opt = flatOptions[highlightedIndex] ?? flatOptions[0];
        if (opt) startRename(opt.name);
      } else if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        if (query) setQuery("");
        else closeAndFocusTrigger();
      }
    },
    [moveHighlight, flatOptions, highlightedIndex, handleSelect, startRename, query, closeAndFocusTrigger]
  );

  // Látható tartomány (virtualizáció): 300+ profilnál is csak a látható sorok görbéi számolódnak
  const minY = Math.max(0, scrollTop - OVERSCAN * ROW_HEIGHT);
  const maxY = scrollTop + viewportH + OVERSCAN * ROW_HEIGHT;
  const visibleItems = items.filter((item) => {
    if (item.kind === "option") {
      if (item.optionIndex === highlightedIndex || item.name === renamingName) return true;
    }
    return item.top + item.height >= minY && item.top <= maxY;
  });

  const triggerText = profile.mismatch
    ? t("preset.modifiedName", { name: activePreset! })
    : activePreset || t("preset.default");
  const triggerTitle = activePreset
    ? t("preset.activeTitle", { name: activePreset })
    : t("preset.barTitle");

  const activeDescendant =
    open && highlightedIndex >= 0 && highlightedIndex < flatOptions.length
      ? `${listboxId}-opt-${highlightedIndex}`
      : undefined;

  return (
    <Popover.Root open={open} onOpenChange={handleOpenChange}>
      <Popover.Trigger
        ref={triggerRef}
        type="button"
        className="aq-profile-trigger"
        disabled={offline}
        aria-disabled={offline || undefined}
        aria-haspopup="listbox"
        aria-expanded={open}
        aria-controls={open ? listboxId : undefined}
        aria-label={t("preset.default")}
        title={triggerTitle}
        data-testid="select-preset"
        data-chain={chainFace || undefined}
        onKeyDown={(e) => {
          if (!open && (e.key === "ArrowDown" || e.key === "ArrowUp")) {
            e.preventDefault();
            handleOpenChange(true);
          }
        }}
      >
        <span className="aq-profile-trigger-text">{triggerText}</span>
        {chainFace && <ChainTag hidden testId="chain-tag-select" />}
        <ChevronDown size={13} className="aq-profile-trigger-chevron" aria-hidden="true" />
      </Popover.Trigger>

      <Popover.Portal>
        <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="start">
          <Popover.Popup
            className="aq-popover-panel aq-profile-popover"
            initialFocus={listRef}
            data-testid="profile-picker-popup"
          >
            <div className="aq-profile-search-bar">
              <input
                ref={searchRef}
                type="search"
                className="aq-profile-search-input"
                value={query}
                placeholder={t("preset.searchPh")}
                aria-label={t("preset.search")}
                title={t("preset.searchTitle")}
                data-testid="input-preset-search"
                onChange={(e) => {
                  setQuery(e.target.value);
                  setHighlightedIndex(0);
                  setScrollTop(0);
                  if (listRef.current) listRef.current.scrollTop = 0;
                }}
                onKeyDown={handleSearchKeyDown}
              />
              {query && (
                <button
                  type="button"
                  className="aq-profile-search-clear"
                  aria-label={t("common.close")}
                  onClick={() => {
                    setQuery("");
                    searchRef.current?.focus();
                  }}
                >
                  <X size={13} aria-hidden="true" />
                </button>
              )}
            </div>

            <div className="aq-profile-filters" role="group" aria-label={t("preset.filterAria")}>
              {TYPE_FILTERS.map((f) => (
                <button
                  key={f}
                  type="button"
                  className="aq-profile-filter"
                  aria-pressed={typeFilter === f}
                  data-testid={`btn-preset-filter-${f}`}
                  onClick={() => {
                    setTypeFilter(f);
                    setHighlightedIndex(0);
                    setScrollTop(0);
                    if (listRef.current) listRef.current.scrollTop = 0;
                  }}
                >
                  {f === "all" ? t("preset.filterAll") : profileTypeLabel(t, f)} {namesByFilter[f].length}
                </button>
              ))}
            </div>

            {needle && (
              <div
                className="aq-profile-search-status"
                role="status"
                data-testid="preset-search-count"
              >
                {t("preset.searchCount", { n: filteredNames.length, total: presetNames.length })}
              </div>
            )}

            <div
              ref={attachList}
              id={listboxId}
              role="listbox"
              tabIndex={0}
              aria-label={t("preset.default")}
              aria-activedescendant={activeDescendant}
              className="aq-profile-list"
              data-testid="profile-picker-listbox"
              onScroll={(e) => {
                const el = e.currentTarget;
                setScrollTop(el.scrollTop);
                if (el.clientHeight > 0 && el.clientHeight !== viewportH) {
                  setViewportH(el.clientHeight);
                }
              }}
              onKeyDown={handleListKeyDown}
            >
              {flatOptions.length === 0 ? (
                <div className="aq-profile-empty" data-testid="profile-picker-empty">
                  {presetNames.length === 0 ? t("preset.none") : t("preset.searchEmpty")}
                </div>
              ) : (
                <div className="aq-profile-list-inner" style={{ height: totalHeight }}>
                  {visibleItems.map((item) => {
                    if (item.kind === "header") {
                      return (
                        <div
                          key={`hdr-${item.id}`}
                          className="aq-profile-group-header"
                          role="presentation"
                          style={{ position: "absolute", top: item.top, left: 0, right: 0, height: item.height }}
                          data-testid={`preset-group-${item.id}`}
                        >
                          {item.label}
                        </div>
                      );
                    }
                    if (item.kind === "letter") {
                      return (
                        <div
                          key={`letter-${item.key}`}
                          className="aq-profile-letter"
                          role="presentation"
                          style={{ position: "absolute", top: item.top, left: 0, right: 0, height: item.height }}
                          data-testid="preset-letter"
                        >
                          {item.label}
                        </div>
                      );
                    }
                    const entry = presetsDoc.presets[item.name];
                    if (!entry) return null;
                    const isLiveActive = item.name === activePreset && !profile.mismatch;
                    const isHighlighted = item.optionIndex === highlightedIndex;
                    return (
                      <ProfileOptionRow
                        key={item.name}
                        id={`${listboxId}-opt-${item.optionIndex}`}
                        name={item.name}
                        entry={entry}
                        isLiveActive={isLiveActive}
                        isHighlighted={isHighlighted}
                        optionIndex={item.optionIndex}
                        totalOptions={flatOptions.length}
                        top={item.top}
                        height={item.height}
                        renaming={renamingName === item.name}
                        renameDraft={renameDraft}
                        renameError={renameError}
                        renameInputRef={renameInputRef}
                        onSelect={handleSelect}
                        onHover={setHighlightedIndex}
                        onStartRename={startRename}
                        onRenameDraftChange={(v) => {
                          setRenameDraft(v);
                          if (renameError) setRenameError(null);
                        }}
                        onCommitRename={commitRename}
                        onCancelRename={cancelRename}
                        t={t}
                      />
                    );
                  })}
                </div>
              )}
            </div>
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}
