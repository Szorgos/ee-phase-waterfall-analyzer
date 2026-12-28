import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Save, Sparkles, Trash2, X } from "lucide-react";
import { sortProfileNames } from "@/dsp/profileList";
import { profileOptionText } from "@/views/sound/ProfileChainUi";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import type { AutoProfileConfig } from "@/ws/protocol";

/**
 * Automatikus profilváltó dialógus (F-069, B-05 megoldva: 100% 23 nyelvű i18n,
 * B-14 megoldva: nulla hardkódolt gyártónév).
 */
export function AutoProfileDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);

  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const outputSinks = useDspStore((s) => s.outputSinks);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const saveAutoProfileConfig = useToolsStore((s) => s.saveAutoProfileConfig);

  const [draft, setDraft] = useState<AutoProfileConfig>(autoProfile);

  const open = activeModal === "autoProfile";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (open) {
      setDraft({
        enabled: autoProfile.enabled,
        mappings: { ...autoProfile.mappings },
        devices: { ...autoProfile.devices },
      });
    }
  }, [open, autoProfile]);

  const presetNames = sortProfileNames(Object.keys(presetsDoc.presets), lang);

  // Eszközönkénti bejegyzések: a felirat a nyelő leírása (ha a listában van), különben maga a kulcs. Windowson egy
  // eszközhöz két kulcs is tartozhat (azonosító + név): ugyanazzal a felirattal és profillal egy sorként jelenik meg.
  const deviceRows: { label: string; profile: string; keys: string[] }[] = [];
  for (const [key, profile] of Object.entries(draft.devices)) {
    const sink = outputSinks.find((s) => s.name === key && s.name !== "default");
    const label = sink ? sink.desc || sink.label || sink.name : key;
    const row = deviceRows.find((r) => r.label === label && r.profile === profile);
    if (row) row.keys.push(key);
    else deviceRows.push({ label, profile, keys: [key] });
  }

  const categories = [
    { key: "headphones", label: t("profile.headphonesLabel"), testId: "sel-autoprofile-headphones" },
    { key: "speakers", label: t("profile.speakersLabel"), testId: "sel-autoprofile-speakers" },
    { key: "usb_dac", label: t("profile.usbDacLabel"), testId: "sel-autoprofile-usbdac" },
    { key: "bluetooth", label: t("profile.bluetoothLabel"), testId: "sel-autoprofile-bluetooth" },
  ] as const;

  const handleSave = (e: React.FormEvent) => {
    e.preventDefault();
    // A „Mentve” üzenet a motor válaszára (auto_profile_config) jelenik meg: toolsStore
    saveAutoProfileConfig(draft, { confirm: true });
    closeModal();
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-autoprofile">
          <div className="flex items-center justify-between gap-2 mb-2">
            <div className="flex items-center gap-2">
              <Sparkles size={15} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("profile.autoTitle")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-4">
            {t("profile.autoDesc")}
          </Dialog.Description>

          <form className="flex flex-col gap-3 text-[12px]" onSubmit={handleSave}>
            <label className="flex items-center gap-2.5 cursor-pointer font-medium text-ink">
              <input
                type="checkbox"
                checked={draft.enabled}
                onChange={(e) => setDraft((prev) => ({ ...prev, enabled: e.target.checked }))}
                data-testid="chk-autoprofile-enabled"
              />
              <span>{t("profile.enableLabel")}</span>
            </label>

            {categories.map((c) => (
              <label key={c.key} className="flex flex-col gap-1">
                <span className="text-ink-muted">{c.label}</span>
                <select
                  className="aq-select w-full"
                  value={draft.mappings[c.key]}
                  onChange={(e) =>
                    setDraft((prev) => ({
                      ...prev,
                      mappings: { ...prev.mappings, [c.key]: e.target.value },
                    }))
                  }
                  data-testid={c.testId}
                >
                  <option value="">{t("profile.unassigned")}</option>
                  {presetNames.map((n) => (
                    <option key={n} value={n}>
                      {profileOptionText(t, presetsDoc, n)}
                    </option>
                  ))}
                </select>
              </label>
            ))}

            <div className="flex flex-col gap-1.5 pt-2 border-t border-border" data-testid="autoprofile-devices">
              <span className="font-medium text-ink">{t("profile.devicesTitle")}</span>
              <span className="text-[11px] text-ink-subtle">{t("profile.devicesHint")}</span>
              {deviceRows.length === 0 ? (
                <span className="text-ink-muted">{t("profile.devicesEmpty")}</span>
              ) : (
                <ul className="flex flex-col gap-1 m-0 p-0 list-none">
                  {deviceRows.map((row) => (
                    <li
                      key={row.keys.join("\n")}
                      className="flex items-center gap-2 justify-between"
                      data-testid="autoprofile-device-row"
                    >
                      <span className="min-w-0 truncate" title={row.keys.join("\n")}>
                        <span className="text-ink">{row.label}</span>
                        <span className="text-ink-muted"> → {row.profile}</span>
                      </span>
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost px-1.5"
                        aria-label={`${t("profile.deviceRemove")}: ${row.label}`}
                        title={t("profile.deviceRemove")}
                        onClick={() =>
                          setDraft((prev) => {
                            const devices = { ...prev.devices };
                            for (const k of row.keys) delete devices[k];
                            return { ...prev, devices };
                          })
                        }
                      >
                        <Trash2 size={13} aria-hidden="true" />
                      </button>
                    </li>
                  ))}
                </ul>
              )}
            </div>

            <div className="flex items-center justify-end gap-2 aq-actions pt-3 border-t border-border">
              <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
              <button
                type="submit"
                className="aq-btn aq-btn-primary"
                data-testid="btn-autoprofile-save"
              >
                <Save size={13} aria-hidden="true" />
                <span>{t("lib.save")}</span>
              </button>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
