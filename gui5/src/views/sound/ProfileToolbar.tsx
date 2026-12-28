import { useState } from "react";
import { Popover } from "@base-ui/react/popover";
import {
  Activity,
  AudioWaveform,
  Check,
  Download,
  Gauge,
  Headphones,
  Layers,
  Link,
  MoreHorizontal,
  Pencil,
  Save,
  Search,
  Sliders,
  Sparkles,
  Speaker,
  Trash2,
  Unlink,
  Waves,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { PromptDialog } from "@/components/PromptDialog";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { useProfileChoice } from "@/components/useProfileChoice";
import { buildApoExport, triggerTextDownload } from "@/dsp/presets";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useQuickProfiles, type QuickRole } from "@/store/quickProfilesStore";
import { useSystemStore } from "@/store/systemStore";
import { openMeasureView } from "@/views/measure/navigation";
import { eqHeaderOnStage, ListenSwitch } from "@/views/sound/ListenSwitch";
import {
  ChainNotice,
  SaveProfileDialog,
  useChainBlockedKey,
} from "@/views/sound/ProfileChainUi";
import { ProfilePicker } from "@/views/sound/ProfilePicker";
import { useModuleView } from "@/views/sound/useModuleView";
import { useToolsStore } from "@/store/toolsStore";
import { assignedDeviceProfile, effectiveOutputSink } from "@/utils/sinkUtils";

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
  const savePresetAs = useDspStore((s) => s.savePresetAs);
  const renameActivePreset = useDspStore((s) => s.renameActivePreset);
  const deleteActivePreset = useDspStore((s) => s.deleteActivePreset);
  const saveChainToActive = useDspStore((s) => s.saveChainToActive);
  const removeChainFromActive = useDspStore((s) => s.removeChainFromActive);
  const chainBlocked = useChainBlockedKey();
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const preamp = useDspStore((s) => s.preamp);

  // P1: a „Hallod” váltó az EQ-fejléc sorában van, ha az látszik; különben itt, az eszköztárban
  const selectedModule = useDspStore((s) => s.selectedModule);

  const multiout = useDspStore((s) => s.multiout);
  const editZone = useDspStore((s) => s.editZone);
  const setEditZone = useDspStore((s) => s.setEditZone);

  const stageMode = useDspStore((s) => s.stageMode);
  const setStageMode = useDspStore((s) => s.setStageMode);
  const spectrogramTab = useDspStore((s) => s.spectrogramTab);
  const setSpectrogramTab = useDspStore((s) => s.setSpectrogramTab);
  // A modul saját nézetében (A terv) a hely a képé; a „‹ DSP-lánc” gomb visszahozza a profil- és a nézetsort
  const moduleView = useModuleView() === "docked" && stageMode === "curve";

  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const assignProfileToDevice = useToolsStore((s) => s.assignProfileToDevice);

  const quickSpeaker = useQuickProfiles((s) => s.speaker);
  const quickHeadphone = useQuickProfiles((s) => s.headphone);
  const setQuickProfile = useQuickProfiles((s) => s.setQuickProfile);

  const [menuOpen, setMenuOpen] = useState(false);
  const [saveDialogOpen, setSaveDialogOpen] = useState(false);
  const [renameDialogOpen, setRenameDialogOpen] = useState(false);
  const [deleteDialogOpen, setDeleteDialogOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const activePreset = presetsDoc.active;
  // P15: ha nem az aktív profil szól, a választó kimondja, és mellette ott a mentés
  const profile = useProfileChoice();
  const unsaved = profile.mismatch?.unsaved === true;
  const activeEntry = activePreset ? presetsDoc.presets[activePreset] : undefined;
  const hasChain = activeEntry?.chain !== undefined;
  const playingIrName = useDspStore((s) => s.ir?.name);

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
      <div className={`flex items-center gap-2 flex-wrap w-full${moduleView ? " hidden" : ""}`}>
        {/* Profilválasztó lenyíló lista kis EQ-görbékkel (F-026) */}
        <ProfilePicker profile={profile} />

        {unsaved && (
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            title={t("preset.saveAs")}
            onClick={() => setSaveDialogOpen(true)}
            data-testid="btn-preset-save-playing"
          >
            <Save size={13} aria-hidden="true" />
            <span>{t("preset.savePlaying")}</span>
          </button>
        )}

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
                {/* A9: a szóló hanglánc az aktív profilhoz, illetve le róla. Levenni régebbi motornál is lehet */}
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  disabled={offline || !activePreset || (!hasChain && chainBlocked !== null)}
                  aria-disabled={offline || !activePreset || (!hasChain && chainBlocked !== null) || undefined}
                  title={
                    hasChain ? t("chainp.removeTitle") : chainBlocked ? t(chainBlocked) : t("chainp.addTitle")
                  }
                  onClick={() => {
                    setMenuOpen(false);
                    if (hasChain) removeChainFromActive();
                    else saveChainToActive();
                  }}
                  data-testid="btn-preset-chain"
                >
                  <Layers size={13} aria-hidden="true" />
                  <span>{t(hasChain ? "chainp.remove" : "chainp.add")}</span>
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
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost justify-start w-full"
                  aria-pressed={spectrogramTab}
                  title={t("sgram.menuTitle")}
                  onClick={() => {
                    setMenuOpen(false);
                    setSpectrogramTab(!spectrogramTab);
                  }}
                  data-testid="btn-spectrogram-tab"
                >
                  {spectrogramTab ? <Check size={13} aria-hidden="true" /> : <AudioWaveform size={13} aria-hidden="true" />}
                  <span>{t("sgram.menu")}</span>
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
                  aria-pressed={exists && activePreset === q.name && !profile.mismatch}
                  disabled={offline || !exists}
                  aria-disabled={offline || !exists || undefined}
                  title={exists ? t("quick.title", { name: q.name }) : t("quick.missing", { name: q.name })}
                  onClick={() => profile.choose(q.name!)}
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
            {
              value: "visual",
              testId: "btn-stage-visual",
              title: t("vis.tab"),
              label: (
                <>
                  <Sparkles size={13} aria-hidden="true" />
                  <span>{t("vis.tab")}</span>
                </>
              ),
            },
            // Alapból rejtett; a súgóból megnyitva is látszik a füle, amíg a nézet nyitva van
            ...(spectrogramTab || stageMode === "spectrogram"
              ? [
                  {
                    value: "spectrogram" as const,
                    testId: "btn-stage-spectrogram",
                    title: t("meas.view.spectrogram"),
                    label: (
                      <>
                        <AudioWaveform size={13} aria-hidden="true" />
                        <span>{t("meas.view.spectrogram")}</span>
                      </>
                    ),
                  },
                ]
              : []),
          ]}
        />

        {/* A/B összehasonlító („Hallod: Feldolgozott / Eredeti”). P1: ha a színpadon az EQ-fejléc látszik, a váltó
            annak a sorában van (EqHeaderControls); itt csak akkor, ha nincs EQ-fejléc */}
        {!eqHeaderOnStage(stageMode, selectedModule) && <ListenSwitch place="toolbar" />}
      </div>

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

      <ChainNotice />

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
      <SaveProfileDialog
        open={saveDialogOpen}
        onOpenChange={setSaveDialogOpen}
        initialName={
          unsaved && profile.mismatch!.playing === "ir" && playingIrName
            ? playingIrName.replace(/\.(wav|irs)$/i, "")
            : activePreset
              ? `${activePreset}${t("preset.copySuffix")}`
              : ""
        }
        onSubmit={(name, withChain) => savePresetAs(name, withChain)}
      />

      <PromptDialog
        open={renameDialogOpen}
        onOpenChange={setRenameDialogOpen}
        title={t("preset.rename")}
        initialValue={activePreset ?? ""}
        onSubmit={(name) => {
          // A gyorsváltó, az eszközhöz rendelés és az automatikus váltás hivatkozásait a dspStore követi
          renameActivePreset(name);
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

      {profile.dialog}
    </div>
  );
}
