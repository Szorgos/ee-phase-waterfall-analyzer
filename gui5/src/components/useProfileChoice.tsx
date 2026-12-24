import { type ReactNode, useState } from "react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { type ProfileMismatch, useProfileMismatch } from "@/store/profileMatch";

/** A „(módosítva) …” sor értéke a választóban: nem profil, kiválasztani nem lehet. A jel elöl áll: hosszú névnél is látszik. */
const MODIFIED = ":modositva:";

/**
 * A profilválasztók közös viselkedése (Hangzás eszköztára, Beállítások → Eszköz). Ha nem az aktív profil szól, a választó
 * „(módosítva) …” sort mutat, így maga a profil újra kiválasztható. Ha ami szól, sehová nincs mentve, a betöltés előtt kérdez.
 */
export function useProfileChoice(): {
  mismatch: ProfileMismatch | null;
  value: string;
  modifiedOption: ReactNode;
  choose: (name: string) => void;
  dialog: ReactNode;
} {
  const lang = useAppStore((s) => s.lang);
  const active = useDspStore((s) => s.presetsDoc.active);
  const irName = useDspStore((s) => s.ir?.name);
  const selectPreset = useDspStore((s) => s.selectPreset);
  const mismatch = useProfileMismatch();
  const [asked, setAsked] = useState<string | null>(null);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  return {
    mismatch,
    value: mismatch ? MODIFIED : (active ?? ""),
    modifiedOption: mismatch && <option value={MODIFIED}>{t("preset.modifiedName", { name: active! })}</option>,
    choose: (name) => {
      if (!name || name === MODIFIED) return;
      if (mismatch && mismatch.owner === null) setAsked(name);
      else selectPreset(name);
    },
    dialog: (
      <ConfirmDialog
        open={asked !== null}
        onOpenChange={(open) => !open && setAsked(null)}
        title={t("preset.unsavedTitle")}
        description={t("preset.unsavedDesc", {
          what: (mismatch?.playing === "ir" && irName) || t("mod.eq"),
          name: asked ?? "",
        })}
        confirmLabel={t("preset.unsavedLoad")}
        danger={false}
        onConfirm={() => {
          if (asked) selectPreset(asked);
          setAsked(null);
        }}
      />
    ),
  };
}
