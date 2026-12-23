import { useState } from "react";
import { SoundStatusRow } from "./SoundStatusRow";
import { Popover } from "@base-ui/react/popover";
import {
  Activity,
  Download,
  Gauge,
  Headphones,
  Link,
  MoreHorizontal,
  Pencil,
  Save,
  Search,
  Sliders,
  Speaker,
  Trash2,
  Unlink,
  Waves,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { PromptDialog } from "@/components/PromptDialog";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { buildApoExport, triggerTextDownload } from "@/dsp/presets";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useQuickProfiles, type QuickRole } from "@/store/quickProfilesStore";
import { useSystemStore } from "@/store/systemStore";
import { openMeasureView } from "@/views/measure/navigation";
import { useToolsStore } from "@/store/toolsStore";
import { assignedDeviceProfile, effectiveOutputSink } from "@/utils/sinkUtils";

/** Ennyi profil fölött jelenik meg a kereső a profilválasztó előtt. */
const PRESET_SEARCH_MIN = 8;

/**
 * A Hangzás munkaterület felső eszközsora (F-026, F-027, F-028 + színpad nézetváltó).
 */
export function ProfileToolbar() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const openModal = useSystemStore((s) => s.openModal);
  const showToast = useSystemStore((s) => s.showToast);

  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const presetNotice = useDspStore((s) => s.presetNotice);
  const clearPresetNotice = useDspStore((s) => s.clearPresetNotice);
  const selectPreset = useDspStore((s) => s.selectPreset);
  const savePresetAs = useDspStore((s) => s.savePresetAs);
  const renameActivePreset = useDspStore((s) => s.renameActivePreset);
  const deleteActivePreset = useDspStore((s) => s.deleteActivePreset);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const preamp = useDspStore((s) => s.preamp);

  const eqOn = useDspStore((s) => s.modules.eq);
  const eqCompare = useDspStore((s) => s.ab.eq);
  // G3c: egyetlen „Feldolgozott / Eredeti” kapcsoló, ami arra hat, ami éppen szól (Equalizer és / vagy Convolver)
  const convOn = useDspStore((s) => s.modules.convolver);
  const convCompare = useDspStore((s) => s.ab.conv);
  const abTargets = [eqOn ? ("eq" as const) : null, convOn ? ("conv" as const) : null].filter(
    (m): m is "eq" | "conv" => m !== null
  );
  const abActive = abTargets.length > 0;
  const abOriginal = abActive && abTargets.every((m) => (m === "eq" ? eqCompare : convCompare));
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);

  const multiout = useDspStore((s) => s.multiout);
  const editZone = useDspStore((s) => s.editZone);
  const setEditZone = useDspStore((s) => s.setEditZone);

  const stageMode = useDspStore((s) => s.stageMode);
  const setStageMode = useDspStore((s) => s.setStageMode);

  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const assignProfileToDevice = useToolsStore((s) => s.assignProfileToDevice);

  const quickSpeaker = useQuickProfiles((s) => s.speaker);
  const quickHeadphone = useQuickProfiles((s) => s.headphone);
  const setQuickProfile = useQuickProfiles((s) => s.setQuickProfile);
  const [query, setQuery] = useState("");

  const [menuOpen, setMenuOpen] = useState(false);
  const [saveDialogOpen, setSaveDialogOpen] = useState(false);
  const [renameDialogOpen, setRenameDialogOpen] = useState(false);
  const [deleteDialogOpen, setDeleteDialogOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const presetNames = Object.keys(presetsDoc.presets);
  const activePreset = presetsDoc.active;

  // G3d: kereső a profillistában. A találatok a választóban maradnak; az aktív profil akkor is, ha nem találat.
  const needle = query.trim().toLocaleLowerCase();
  const matches = needle ? presetNames.filter((n) => n.toLocaleLowerCase().includes(needle)) : presetNames;
  const listed =
    needle && activePreset && !matches.includes(activePreset) ? [activePreset, ...matches] : matches;

  // G3d: Hangfal / Fejhallgató gyorsváltó (gépenkénti beállítás, a „Profil” menüből)
  const quick: { role: QuickRole; name: string | null; label: string }[] = [
    { role: "speaker", name: quickSpeaker, label: t("quick.speaker") },
    { role: "headphone", name: quickHeadphone, label: t("quick.headphone") },
  ];
  const toggleQuick = (role: QuickRole, label: string) => {
    setMenuOpen(false);
    if (!activePreset) return;
    const current = role === "speaker" ? quickSpeaker : quickHeadphone;
    if (current === activePreset) {
      setQuickProfile(role, null);
      showToast(t("quick.unsetToast", { role: label }), "info");
    } else {
      setQuickProfile(role, activePreset);
      showToast(t("quick.setToast", { role: label, name: activePreset }), "ok");
    }
  };

  const showZones =
    Boolean(multiout?.enabled) &&
    multiout?.mode === "zones" &&
    (multiout.outputs?.length ?? 0) > 1;

  // „Ehhez az eszközhöz”: a ténylegesen szóló kimenet (az „Alapértelmezett” választásnál is a valódi eszköz)
  const deviceSink = effectiveOutputSink(currentSink, outputSinks);
  const deviceLabel = deviceSink ? deviceSink.desc || deviceSink.label || deviceSink.name : "";
  const assignedProfile = deviceSink ? assignedDeviceProfile(autoProfile.devices, deviceSink) : "";
  const assignedHere = Boolean(activePreset) && assignedProfile === activePreset;
  // A motor a fő láncra tölt be: zóna szerkesztése közben nem rendelhető hozzá
  const canAssign = !offline && Boolean(deviceSink) && Boolean(activePreset) && editZone === 0;

  const handleAssignDevice = () => {
    setMenuOpen(false);
    if (!deviceSink || !activePreset) return;
    if (assignedHere) {
      assignProfileToDevice(deviceSink, "");
      showToast(t("preset.deviceUnassigned", { device: deviceLabel }), "info");
    } else {
      assignProfileToDevice(deviceSink, activePreset);
      showToast(t("preset.deviceAssigned", { name: activePreset, device: deviceLabel }), "ok");
    }
  };

  const handleExportApo = () => {
    const res = buildApoExport({ preamp, bands, bandsR, eqSplit });
    triggerTextDownload("aqulify_eq_apo.txt", res.text);
    // Amit az APO-szöveg nem tud pontosan visszaadni, azt kimondjuk (nem csendes közelítés)
    const first = res.inexact[0];
    if (first) {
      showToast(t("eq.exportInexact", { n: res.inexact.length, freq: Math.round(first.freq) }), "warn");
    }
    setMenuOpen(false);
  };

  return (
    <div className="flex flex-col gap-2 w-full aq-sound-toolbar">
      <div className="flex items-center gap-2 flex-wrap w-full">
        {/* G3d: kereső a profillistában (sok profilnál) */}
        {presetNames.length > PRESET_SEARCH_MIN && (
          <span className="aq-preset-search">
            <input
              type="search"
              className="aq-num-input"
              value={query}
              disabled={offline}
              aria-disabled={offline || undefined}
              placeholder={t("preset.searchPh")}
              aria-label={t("preset.search")}
              title={t("preset.searchTitle")}
              onChange={(e) => setQuery(e.target.value)}
              onKeyDown={(e) => {
                if (e.key === "Enter" && needle && matches[0]) {
                  selectPreset(matches[0]);
                  setQuery("");
                } else if (e.key === "Escape" && query) {
                  e.stopPropagation();
                  setQuery("");
                }
              }}
              data-testid="input-preset-search"
            />
            {needle && (
              <span className="aq-preset-search-count" role="status" data-testid="preset-search-count">
                {t("preset.searchCount", { n: matches.length, total: presetNames.length })}
              </span>
            )}
          </span>
        )}

        {/* Profilválasztó (F-026) */}
        <select
          className="aq-select max-w-[220px] truncate"
          value={activePreset ?? ""}
          disabled={offline}
          aria-disabled={offline || undefined}
          onChange={(e) => {
            if (e.target.value) selectPreset(e.target.value);
          }}
          aria-label={t("preset.default")}
          title={activePreset ? t("preset.activeTitle", { name: activePreset }) : t("preset.barTitle")}
          data-testid="select-preset"
        >
          <option value="">{t("preset.default")}</option>
          {listed.map((name) => (
            <option key={name} value={name}>
              {name}
            </option>
          ))}
        </select>

        {/* Profil „⋯” továbbiak menü (F-027) */}
        <Popover.Root open={menuOpen} onOpenChange={setMenuOpen}>
          <Popover.Trigger
            className="aq-btn"
            aria-label={t("preset.moreTitle")}
            title={t("preset.moreTitle")}
            data-testid="btn-preset-more"
          >
            <MoreHorizontal size={14} aria-hidden="true" />
          </Popover.Trigger>
          <Popover.Portal>
            <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="start">
              <Popover.Popup className="aq-popover-panel p-1.5 min-w-[210px] flex flex-col gap-0.5">
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  disabled={offline}
                  aria-disabled={offline || undefined}
                  onClick={() => {
                    setMenuOpen(false);
                    setSaveDialogOpen(true);
                  }}
                >
                  <Save size={13} aria-hidden="true" />
                  <span>{t("preset.saveAs")}</span>
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  disabled={offline || !activePreset}
                  aria-disabled={offline || !activePreset || undefined}
                  onClick={() => {
                    setMenuOpen(false);
                    setRenameDialogOpen(true);
                  }}
                >
                  <Pencil size={13} aria-hidden="true" />
                  <span>{t("preset.rename")}</span>
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full aq-btn-danger-led"
                  disabled={offline || !activePreset}
                  aria-disabled={offline || !activePreset || undefined}
                  onClick={() => {
                    setMenuOpen(false);
                    setDeleteDialogOpen(true);
                  }}
                >
                  <Trash2 size={13} aria-hidden="true" />
                  <span>{t("preset.delete")}</span>
                </button>
                {/* „Ehhez az eszközhöz” (BT-EQ A2): az aktív profil a ténylegesen szóló kimenethez; a motor tölti be */}
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  disabled={!canAssign}
                  aria-disabled={!canAssign || undefined}
                  title={
                    !deviceSink
                      ? t("preset.deviceAssignNoSink")
                      : activePreset
                        ? t("preset.deviceAssignTitle", { name: activePreset })
                        : undefined
                  }
                  onClick={handleAssignDevice}
                  data-testid="btn-preset-device"
                >
                  {assignedHere ? <Unlink size={13} aria-hidden="true" /> : <Link size={13} aria-hidden="true" />}
                  <span className="truncate">
                    {!deviceSink
                      ? t("preset.deviceAssignPlain")
                      : assignedHere
                        ? t("preset.deviceUnassign", { device: deviceLabel })
                        : t("preset.deviceAssign", { device: deviceLabel })}
                  </span>
                </button>
                {/* G3d: a gyorsváltó két szerepének beállítása (az aktív profilra) */}
                {quick.map((q) => (
                  <button
                    key={q.role}
                    type="button"
                    className="aq-btn aq-btn-ghost justify-start w-full"
                    disabled={!activePreset}
                    aria-disabled={!activePreset || undefined}
                    onClick={() => toggleQuick(q.role, q.label)}
                    data-testid={`btn-quick-set-${q.role}`}
                  >
                    {q.role === "speaker" ? (
                      <Speaker size={13} aria-hidden="true" />
                    ) : (
                      <Headphones size={13} aria-hidden="true" />
                    )}
                    <span className="truncate">
                      {q.name && q.name === activePreset
                        ? t("quick.unset", { role: q.label })
                        : t("quick.set", { role: q.label })}
                    </span>
                  </button>
                ))}
                <div className="my-1 border-t border-border" />
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  onClick={handleExportApo}
                >
                  <Download size={13} aria-hidden="true" />
                  <span>{t("eq.exportApo")}</span>
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  onClick={() => {
                    setMenuOpen(false);
                    // F3: a szobakorrekció az Eszközök › Mérés nézet Frekvenciamenet nézetében (EQ-rész)
                    openMeasureView("response");
                  }}
                >
                  <Sliders size={13} aria-hidden="true" />
                  <span>{t("room.wizardBtn")}</span>
                </button>
              </Popover.Popup>
            </Popover.Positioner>
          </Popover.Portal>
        </Popover.Root>

        {/* G3d: Hangfal / Fejhallgató gyorsváltó; csak a beállított szerep gombja látszik */}
        {quick.some((q) => q.name) && (
          <div className="aq-quick-profiles" role="group" aria-label={t("quick.group")}>
            {quick.map((q) => {
              if (!q.name) return null;
              const exists = q.name in presetsDoc.presets;
              const Icon = q.role === "speaker" ? Speaker : Headphones;
              return (
                <button
                  key={q.role}
                  type="button"
                  className="aq-btn"
                  aria-pressed={exists && activePreset === q.name}
                  disabled={offline || !exists}
                  aria-disabled={offline || !exists || undefined}
                  title={exists ? t("quick.title", { name: q.name }) : t("quick.missing", { name: q.name })}
                  onClick={() => selectPreset(q.name!)}
                  data-testid={`btn-quick-${q.role}`}
                >
                  <Icon size={13} aria-hidden="true" />
                  <span>{q.label}</span>
                </button>
              );
            })}
          </div>
        )}

        {/* AutoEq & Import gyorsgomb (a dialógus belseje az OPRA-munkáé) */}
        <button
          type="button"
          className="aq-btn"
          disabled={offline}
          aria-disabled={offline || undefined}
          title={t("eq.importTitle")}
          onClick={() => openModal("importAutoEq")}
          data-testid="btn-toolbar-import"
        >
          <Search size={13} aria-hidden="true" />
          <span className="hidden 2xl:inline">{t("eq.importBtn")}</span>
        </button>

        {/* Színpad nézetváltó (R19 SegmentedControl, 3 szegmens: Görbe / 3D vízesés / Analóg); telefonon ikonos */}
        <SegmentedControl
          className="ms-auto aq-seg-phone-icons"
          ariaLabel={t("ui5.stageCurve")}
          value={stageMode}
          onChange={setStageMode}
          options={[
            {
              value: "curve",
              testId: "btn-stage-curve",
              title: t("ui5.stageCurve"),
              label: (
                <>
                  <Activity size={13} aria-hidden="true" />
                  <span>{t("ui5.stageCurve")}</span>
                </>
              ),
            },
            {
              value: "waterfall",
              testId: "btn-stage-waterfall",
              title: t("ui5.stageWaterfall"),
              label: (
                <>
                  <Waves size={13} aria-hidden="true" />
                  <span>{t("ui5.stageWaterfall")}</span>
                </>
              ),
            },
            {
              value: "analog",
              testId: "btn-stage-analog",
              title: t("analog.tab"),
              label: (
                <>
                  <Gauge size={13} aria-hidden="true" />
                  <span>{t("analog.tab")}</span>
                </>
              ),
            },
          ]}
        />

        {/* A/B összehasonlító (F-026, R19 SegmentedControl); G3c: arra hat, ami szól, a meglévő
            set_eq_compare / set_conv_compare üzenetekkel (modulonként azonos hangerőre igazít a motor) */}
        <div
          className={`flex items-center gap-1.5 ${!abActive ? "opacity-55" : ""}`}
          title={abActive ? t("mt.abTitle") : t("ab.needAny")}
        >
          <span className="text-[11px] text-ink-subtle hidden lg:inline">{t("ab.hear")}</span>
          <SegmentedControl
            ariaLabel={t("mt.abTitle")}
            value={abOriginal ? "original" : "processed"}
            disabled={offline || !abActive}
            onChange={(v) => abTargets.forEach((m) => setModuleCompare(m, v === "original"))}
            options={[
              { value: "processed", label: t("ab.processed"), testId: "btn-eq-ab-processed" },
              { value: "original", label: t("ab.original"), testId: "btn-eq-ab-original" },
            ]}
          />
        </div>
      </div>

      <SoundStatusRow />

      {/* Zónaválasztó sáv (F-028, csak független zónák módban) */}
      {showZones && multiout && (
        <div
          className="flex items-center gap-2 flex-wrap px-2.5 py-1.5 rounded-[var(--r-ctl)] border border-border bg-surface-2 text-[12px]"
          data-testid="zone-bar"
        >
          <span className="text-ink-muted font-medium">{t("mo.editing")}</span>
          <div className="aq-seg" role="group" aria-label={t("mo.editing")}>
            {multiout.outputs.map((_, idx) => (
              <button
                key={idx}
                type="button"
                disabled={offline}
                aria-disabled={offline || undefined}
                aria-pressed={editZone === idx}
                onClick={() => setEditZone(idx)}
                data-testid={`btn-zone-${idx}`}
              >
                {t("mo.out", { n: idx + 1 })}
              </button>
            ))}
          </div>
          {editZone > 0 && (
            <span className="text-[11px] text-accent-text">
              {t("mo.editingNote", { n: editZone + 1 })}
            </span>
          )}
        </div>
      )}

      {/* Profil figyelmeztetés (pl. >32 sávos profilnál, i18n) */}
      {presetNotice && (
        <div
          role="status"
          className="flex items-center justify-between gap-2 px-2.5 py-1.5 rounded-[var(--r-ctl)] border border-warn/50 bg-warn/10 text-[12px] text-warn-text"
          data-testid="preset-notice"
        >
          <span>{presetNotice}</span>
          <button
            type="button"
            className="aq-btn aq-btn-ghost px-1.5"
            aria-label={t("common.close")}
            onClick={clearPresetNotice}
          >
            <X size={13} aria-hidden="true" />
          </button>
        </div>
      )}

      {/* Dialógusok (Base UI, R11 + R12) */}
      <PromptDialog
        open={saveDialogOpen}
        onOpenChange={setSaveDialogOpen}
        title={t("preset.saveAs")}
        initialValue={activePreset ? `${activePreset}${t("preset.copySuffix")}` : ""}
        onSubmit={(name) => savePresetAs(name)}
      />

      <PromptDialog
        open={renameDialogOpen}
        onOpenChange={setRenameDialogOpen}
        title={t("preset.rename")}
        initialValue={activePreset ?? ""}
        onSubmit={(name) => {
          const old = activePreset;
          renameActivePreset(name);
          // A gyorsváltó az átnevezett profilt követi
          const now = useDspStore.getState().presetsDoc.active;
          if (old && now && now !== old) useQuickProfiles.getState().renameQuickProfile(old, now);
        }}
      />

      <ConfirmDialog
        open={deleteDialogOpen}
        onOpenChange={setDeleteDialogOpen}
        title={t("preset.delete")}
        description={t("preset.confirmDelete", { name: activePreset ?? "" })}
        confirmLabel={t("band.delete")}
        danger
        onConfirm={() => deleteActivePreset()}
      />
    </div>
  );
}
