/**
 * A9: teljes hanglánc a profilban, a felület részei (terv-hanglanc-profil 3. és 7. pont; rajz: hanglanc-mentes.png,
 * hanglanc-allapot.png): a mentési ablak a két választással, a „Teljes lánc” jelölés, és a „csak hangszín” sáv.
 */
import { useEffect, useId, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { ReasonButton } from "@/components/ReasonButton";
import { Info, TriangleAlert, X } from "lucide-react";
import {
  PROFILE_CHAIN_CAP,
  activeChainLabels,
  buildProfileChain,
  chainBoostsWithoutLimiter,
  readProfileChain,
  sameChain,
} from "@/dsp/profileChain";
import type { PresetsDoc } from "@/dsp/presets";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** A profil neve a natív választó listájában: a láncos profilnál szövegként ott a jelölés is. */
export function profileOptionText(t: T, doc: PresetsDoc, name: string): string {
  return readProfileChain(doc.presets[name]) ? `${name} · ${t("chainp.tag")}` : name;
}

/** Miért nem menthető most lánc; `null`: menthető. */
export function useChainBlockedKey(): "chainp.blockedEngine" | "chainp.blockedZone" | null {
  const hasCap = useDspStore((s) => s.caps.includes(PROFILE_CHAIN_CAP));
  const zone = useDspStore((s) => s.editZone > 0);
  return !hasCap ? "chainp.blockedEngine" : zone ? "chainp.blockedZone" : null;
}

/** A kis színes „Teljes lánc” címke. */
export function ChainTag({ hidden = false, testId }: { hidden?: boolean; testId?: string }) {
  const lang = useAppStore((s) => s.lang);
  return (
    <span className="aq-chain-tag" aria-hidden={hidden || undefined} data-testid={testId}>
      {translate(lang, "chainp.tag")}
    </span>
  );
}

/** „Mentés új profilként”: név, és hogy csak a hangszín vagy a teljes lánc kerüljön-e a profilba. */
export function SaveProfileDialog({
  open,
  onOpenChange,
  initialName,
  onSubmit,
}: {
  open: boolean;
  onOpenChange: (open: boolean) => void;
  initialName: string;
  onSubmit: (name: string, withChain: boolean) => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const t: T = (key, vars) => translate(lang, key, vars);
  const [value, setValue] = useState(initialName);
  const [withChain, setWithChain] = useState(false);
  const modules = useDspStore((s) => s.modules);
  const monoBass = useDspStore((s) => s.monoBass);
  const boosts = useDspStore(chainBoostsWithoutLimiter);
  const blocked = useChainBlockedKey();
  const id = useId();

  useEffect(() => {
    if (!open) return;
    setValue(initialName);
    setWithChain(false);
  }, [open, initialName]);

  const full = withChain && !blocked;
  const active = activeChainLabels({ modules, monoBass }).map((k) => t(k));

  return (
    <Dialog.Root open={open} onOpenChange={onOpenChange}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="save-profile-dialog">
          <div className="flex items-center justify-between gap-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("preset.saveAs")}</Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>
          <form
            className="mt-3 flex flex-col gap-4"
            onSubmit={(e) => {
              e.preventDefault();
              if (!value.trim()) return;
              onSubmit(value.trim(), full);
              onOpenChange(false);
            }}
          >
            <input
              type="text"
              value={value}
              autoFocus
              aria-label={t("preset.promptNew")}
              onChange={(e) => setValue(e.target.value)}
              className="aq-text-input w-full"
              data-testid="input-profile-name"
            />
            <fieldset className="aq-chain-choice">
              <legend>{t("chainp.what")}</legend>
              <label data-on={!full || undefined}>
                <input
                  type="radio"
                  name={`${id}-what`}
                  checked={!full}
                  onChange={() => setWithChain(false)}
                  data-testid="radio-profile-tone"
                />
                <span>
                  <b>{t("chainp.toneOnly")}</b>
                  <span>{t("chainp.toneOnlyDesc")}</span>
                </span>
              </label>
              <label data-on={full || undefined} data-off={blocked ? "true" : undefined}>
                <input
                  type="radio"
                  name={`${id}-what`}
                  checked={full}
                  disabled={blocked !== null}
                  onChange={() => setWithChain(true)}
                  aria-describedby={blocked ? `${id}-why` : undefined}
                  data-testid="radio-profile-chain"
                />
                <span>
                  <b>{t("chainp.tag")}</b>
                  {blocked ? (
                    <span id={`${id}-why`} data-testid="chain-blocked-why">
                      {t(blocked)}
                    </span>
                  ) : (
                    <>
                      <span>{t(active.length > 0 ? "chainp.fullDesc" : "chainp.fullDescNone")}</span>
                      {active.length > 0 && <strong data-testid="chain-active-modules">{active.join(" · ")}</strong>}
                      <small>{t("chainp.common")}</small>
                    </>
                  )}
                </span>
              </label>
            </fieldset>
            {full && boosts && (
              <p className="aq-chain-warn" role="status" data-testid="chain-limiter-warning">
                <TriangleAlert size={14} aria-hidden="true" />
                <span>{t("chainp.limiterWarning")}</span>
              </p>
            )}
            <div className="flex items-center justify-end gap-2 aq-actions">
              <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
              <ReasonButton type="submit" className="aq-btn aq-btn-primary" reason={!value.trim() ? t("why.nameEmpty") : null}>
                {t("lib.ok")}
              </ReasonButton>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}

/**
 * Lánc nélküli profil aktív egy láncos után: kimondja, hogy a modulok nem ezzel a profillal váltottak. A láncos profil nevét
 * csak addig mondja, amíg a modulok tényleg az ő beállításával szólnak. Ha egy modul sincs bekapcsolva, nincs mit mondani.
 */
export function ChainNotice() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const open = useDspStore((s) => s.chainNoticeOpen);
  const name = useDspStore((s) => s.presetsDoc.active);
  const owner = useDspStore((s) => s.chainOwner);
  const zone = useDspStore((s) => s.editZone > 0);
  const anyOn = useDspStore((s) => activeChainLabels(s).length > 0);
  const asOwner = useDspStore((s) => {
    const chain = s.chainOwner ? readProfileChain(s.presetsDoc.presets[s.chainOwner]) : null;
    return chain !== null && sameChain(chain, buildProfileChain(s));
  });
  const saveChain = useDspStore((s) => s.saveChainToActive);
  const close = useDspStore((s) => s.closeChainNotice);
  const blocked = useChainBlockedKey();
  const t: T = (key, vars) => translate(lang, key, vars);
  if (!open || !name || !owner || !anyOn || zone) return null;

  return (
    <div className="aq-chain-notice" role="status" data-testid="chain-notice">
      <Info size={15} aria-hidden="true" />
      <span className="aq-chain-notice-text">
        <b>{name}:</b> {asOwner ? t("chainp.noticeOwner", { owner }) : t("chainp.noticeOther")}
      </span>
      <button
        type="button"
        className="aq-btn"
        disabled={offline || blocked !== null}
        aria-disabled={offline || blocked !== null || undefined}
        title={blocked ? t(blocked) : undefined}
        onClick={saveChain}
        data-testid="btn-chain-notice-save"
      >
        {t("chainp.noticeSave")}
      </button>
      <button
        type="button"
        className="aq-btn aq-btn-ghost"
        aria-label={t("common.close")}
        onClick={close}
        data-testid="btn-chain-notice-close"
      >
        <X size={14} aria-hidden="true" />
      </button>
    </div>
  );
}
