import { useState } from "react";
import { Popover } from "@base-ui/react/popover";
import {
  Activity,
  Download,
  Gauge,
  Link,
  MoreHorizontal,
  Pencil,
  Save,
  Search,
  Sliders,
  Trash2,
  Unlink,
  Waves,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { PromptDialog } from "@/components/PromptDialog";
import { buildApoExport, triggerTextDownload } from "@/dsp/presets";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { openMeasureView } from "@/views/measure/navigation";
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

  const [menuOpen, setMenuOpen] = useState(false);
  const [saveDialogOpen, setSaveDialogOpen] = useState(false);
  const [renameDialogOpen, setRenameDialogOpen] = useState(false);
  const [deleteDialogOpen, setDeleteDialogOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const presetNames = Object.keys(presetsDoc.presets);
  const activePreset = presetsDoc.active;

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
    <div className="flex flex-col gap-2 w-full">
      <div className="flex items-center gap-2 flex-wrap w-full">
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
          {presetNames.map((name) => (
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
            <Popover.Positioner sideOffset={6} align="start">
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

        {/* AutoEq & Import gyorsgomb */}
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
          <span className="hidden xl:inline">{t("eq.importBtn")}</span>
        </button>

        {/* Színpad nézetváltó: Görbe + élő spektrum | 3D vízesés | Analóg */}
        <div className="aq-seg ms-auto" role="group" aria-label={t("ui5.stageCurve")}>
          <button
            type="button"
            aria-pressed={stageMode === "curve"}
            onClick={() => setStageMode("curve")}
            data-testid="btn-stage-curve"
          >
            <Activity size={13} aria-hidden="true" />
            <span>{t("ui5.stageCurve")}</span>
          </button>
          <button
            type="button"
            aria-pressed={stageMode === "waterfall"}
            onClick={() => setStageMode("waterfall")}
            data-testid="btn-stage-waterfall"
          >
            <Waves size={13} aria-hidden="true" />
            <span>{t("ui5.stageWaterfall")}</span>
          </button>
          <button
            type="button"
            aria-pressed={stageMode === "analog"}
            onClick={() => setStageMode("analog")}
            data-testid="btn-stage-analog"
          >
            <Gauge size={13} aria-hidden="true" />
            <span>{t("analog.tab")}</span>
          </button>
        </div>

        {/* EQ A/B összehasonlító (F-026, 4b #3 + #5) */}
        <div
          className={`flex items-center gap-1.5 ${!eqOn ? "opacity-55" : ""}`}
          title={eqOn ? t("mt.abTitle") : t("ab.needModule")}
        >
          <span className="text-[11px] text-ink-subtle hidden lg:inline">{t("ab.hear")}</span>
          <div className="aq-seg" role="group" aria-label={t("mt.abTitle")}>
            <button
              type="button"
              disabled={offline || !eqOn}
              aria-disabled={offline || !eqOn || undefined}
              aria-pressed={eqOn && !eqCompare}
              onClick={() => setModuleCompare("eq", false)}
              data-testid="btn-eq-ab-processed"
            >
              {t("ab.processed")}
            </button>
            <button
              type="button"
              disabled={offline || !eqOn}
              aria-disabled={offline || !eqOn || undefined}
              aria-pressed={eqOn && eqCompare}
              onClick={() => setModuleCompare("eq", true)}
              data-testid="btn-eq-ab-original"
            >
              {t("ab.original")}
            </button>
          </div>
        </div>
      </div>

      {/* Zónaválasztó sáv (F-028, csak független zónák módban) */}
      {showZones && multiout && (
        <div
          className="flex items-center gap-2 flex-wrap px-2.5 py-1.5 rounded-sm border border-border bg-surface-2 text-[12px]"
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

      {/* Profil figyelmeztetés (pl. >32 sávos profilnál) */}
      {presetNotice && (
        <div
          role="status"
          className="flex items-center justify-between gap-2 px-2.5 py-1.5 rounded-sm border border-warn/50 bg-warn/10 text-[12px] text-warn-text"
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
        onSubmit={(name) => renameActivePreset(name)}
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
