import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Save, Sparkles, X } from "lucide-react";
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
  const showToast = useSystemStore((s) => s.showToast);

  const presetsDoc = useDspStore((s) => s.presetsDoc);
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
      });
    }
  }, [open, autoProfile]);

  const presetNames = Object.keys(presetsDoc.presets);

  const handleSave = (e: React.FormEvent) => {
    e.preventDefault();
    saveAutoProfileConfig(draft);
    showToast(t("lib.saved", { name: t("profile.autoSwitch") }), "ok");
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

            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("profile.headphonesLabel")}</span>
              <select
                className="aq-select w-full"
                value={draft.mappings.headphones}
                onChange={(e) =>
                  setDraft((prev) => ({
                    ...prev,
                    mappings: { ...prev.mappings, headphones: e.target.value },
                  }))
                }
                data-testid="sel-autoprofile-headphones"
              >
                <option value="">{t("profile.unassigned")}</option>
                {presetNames.map((n) => (
                  <option key={n} value={n}>
                    {n}
                  </option>
                ))}
              </select>
            </label>

            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("profile.speakersLabel")}</span>
              <select
                className="aq-select w-full"
                value={draft.mappings.speakers}
                onChange={(e) =>
                  setDraft((prev) => ({
                    ...prev,
                    mappings: { ...prev.mappings, speakers: e.target.value },
                  }))
                }
                data-testid="sel-autoprofile-speakers"
              >
                <option value="">{t("profile.unassigned")}</option>
                {presetNames.map((n) => (
                  <option key={n} value={n}>
                    {n}
                  </option>
                ))}
              </select>
            </label>

            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("profile.usbDacLabel")}</span>
              <select
                className="aq-select w-full"
                value={draft.mappings.usb_dac}
                onChange={(e) =>
                  setDraft((prev) => ({
                    ...prev,
                    mappings: { ...prev.mappings, usb_dac: e.target.value },
                  }))
                }
                data-testid="sel-autoprofile-usbdac"
              >
                <option value="">{t("profile.unassigned")}</option>
                {presetNames.map((n) => (
                  <option key={n} value={n}>
                    {n}
                  </option>
                ))}
              </select>
            </label>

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
