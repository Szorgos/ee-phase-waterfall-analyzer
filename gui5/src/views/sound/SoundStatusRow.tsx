import { useEffect } from "react";
import { getBuiltinTarget } from "@/dsp/builtinTargets";
import { EQ_GLOBAL_MODES } from "@/dsp/eqMath";
import { readProfileChain } from "@/dsp/profileChain";
import { readProfileTarget } from "@/dsp/profileTarget";
import { autoEqTargetKind } from "@/dsp/rigMap";
import { targetKindFromMeta, type TargetKind } from "@/dsp/targetLibrary";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useProfileMismatch } from "@/store/profileMatch";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { ChainTag, useChainBlockedKey } from "@/views/sound/ProfileChainUi";
import { autoEqTargetLabel } from "@/views/sound/targetOptions";

/**
 * Állapotsor a Hangzás nézet eszköztára alatt (G3c): mi alakítja most a hangot (Equalizer, Convolver, mindkettő vagy
 * egyik sem), melyik célgörbe van a grafikonon (névvel és fajtával: szobai, fejhallgatós, fülhallgatós), és melyik
 * profil az aktív. Ez az egyetlen hely, ahol a „mi szól most” mondatként olvasható; a modulok
 * kapcsolói (EQ-fejléc, DSP-lánc) csak kapcsolnak.
 *
 * Csak a store meglévő állapotát mutatja, vezérlő nincs benne.
 */
export function SoundStatusRow() {
  const lang = useAppStore((s) => s.lang);
  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const eqOn = useDspStore((s) => s.modules.eq);
  const convOn = useDspStore((s) => s.modules.convolver);
  const eqMode = useDspStore((s) => s.eqMode);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const nL = useDspStore((s) => s.bands.length);
  const nR = useDspStore((s) => s.bandsR.length);
  const ir = useDspStore((s) => s.ir);
  const activeProfile = useDspStore((s) => s.presetsDoc.active);
  const editZone = useDspStore((s) => s.editZone);
  const irProfile = useDspStore((s) => s.presetsDoc.active !== null && s.presetsDoc.presets[s.presetsDoc.active]?.kind === "ir");
  const chained = useDspStore((s) => readProfileChain(s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined) !== null);
  const chainBlocked = useChainBlockedKey();
  const mismatch = useProfileMismatch();
  const profileTargetKind = useDspStore(
    (s) => readProfileTarget(s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined)?.kind ?? null
  );
  const slots = useTargetOverlayStore((s) => s.slots);
  const activeSlot = useTargetOverlayStore((s) => s.activeSlot);
  const libItems = useTargetLibrary((s) => s.items);
  const libLoaded = useTargetLibrary((s) => s.loaded);
  const targetId = slots[activeSlot] ?? slots.find(Boolean) ?? null;

  // Saját célgörbe nevéhez a céltár kell (egyszer, a felület saját tárolójából)
  useEffect(() => {
    if (targetId?.startsWith("lib:") && !libLoaded) useTargetLibrary.getState().reload();
  }, [targetId, libLoaded]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  if (!hasEngineState) return null;

  const mode = EQ_GLOBAL_MODES.find((m) => m.value === eqMode)?.label ?? "";
  const eqText = eqSplit ? t("st.eqSplit", { mode, l: nL, r: nR }) : t("st.eq", { mode, n: nL });
  // A célgörbe neve és fajtája: ugyanaz az azonosító-séma, mint a "Cél" menüben (builtin: / autoeq: / lib:)
  let target: { name: string; kind: TargetKind } | null = null;
  if (targetId?.startsWith("builtin:")) {
    const def = getBuiltinTarget(targetId.slice("builtin:".length));
    if (def) target = { name: t(def.labelKey), kind: def.kind };
  } else if (targetId?.startsWith("autoeq:")) {
    const name = targetId.slice("autoeq:".length);
    target = { name: autoEqTargetLabel(t, name), kind: autoEqTargetKind(name) };
  } else if (targetId?.startsWith("lib:")) {
    const doc = libItems.find((d) => d.id === targetId.slice("lib:".length));
    if (doc) target = { name: doc.meta.name, kind: targetKindFromMeta(doc.meta) };
    // G3d: a profil saját célgörbéje ezen a gépen nincs meg (a céltár a felület saját tárolója); a fajtája tudható
    else if (libLoaded && profileTargetKind) target = { name: t("st.targetMissing"), kind: profileTargetKind };
  }
  const kindKey = target?.kind === "room" ? "st.kindRoom" : target?.kind === "iem" ? "st.kindIem" : "st.kindHp";

  // P15: a „ide mentődik” csak akkor igaz, ha az aktív profil szól; szűrőprofilba a hangszínből semmi nem mentődik magától,
  // a láncos szűrőprofilba (A9) a modulok állása igen
  const profileNote = mismatch
    ? mismatch.owner !== null
      ? t("st.filterOfOther", { name: mismatch.owner })
      : mismatch.unsaved
        ? t(mismatch.playing === "ir" ? "st.filterUnsaved" : "st.eqUnsaved")
        : null
    : editZone > 0
      ? t("st.zoneNote")
      : irProfile
        ? chained && !chainBlocked
          ? t("chainp.statusIr")
          : null
        : t("st.autosave");
  const profileName = activeProfile && mismatch ? t("preset.modifiedName", { name: activeProfile }) : activeProfile;

  const convText = ir?.name ? t("st.conv", { name: ir.name }) : t("st.convNoIr");
  // P12: széles ablakban a sor egy sorban marad, a hosszú részek „…”-tal; a teljes szöveg a buborékban olvasható
  const nowText = [eqOn ? eqText : null, convOn ? convText : null].filter(Boolean).join(" + ") || t("st.none");
  const abText = t("ab.scope", {
    name: [eqOn ? t("mod.eq") : null, convOn ? t("mod.convolver") : null].filter(Boolean).join(" + "),
  });

  return (
    <div className="aq-sound-status" role="status" aria-label={t("st.title")} data-testid="sound-status-row">
      <div className="aq-sound-status-cell" data-live={eqOn || convOn || undefined} data-testid="sound-status-now">
        <span className="aq-sound-status-key">{t("st.now")}</span>
        <span className="aq-sound-status-val" title={nowText}>
          {!eqOn && !convOn && <span data-testid="sound-status-none">{t("st.none")}</span>}
          {eqOn && <span data-testid="sound-status-eq">{eqText}</span>}
          {eqOn && convOn && <span aria-hidden="true"> + </span>}
          {convOn && <span data-testid="sound-status-conv">{convText}</span>}
        </span>
      </div>
      {!eqOn && (nL > 0 || nR > 0) && (
        <div className="aq-sound-status-cell" data-testid="sound-status-eq-off">
          <span className="aq-sound-status-key">{t("mod.eq")}</span>
          <span className="aq-sound-status-val aq-sound-status-muted" title={t("st.eqOff")}>
            <span>{t("st.eqOff")}</span>
          </span>
        </div>
      )}
      {(eqOn || convOn) && (
        <div className="aq-sound-status-cell" data-testid="sound-status-ab">
          <span className="aq-sound-status-key">{t("ab.hear").replace(/[:：]\s*$/, "")}</span>
          <span className="aq-sound-status-val aq-sound-status-muted" data-testid="ab-scope-note" title={abText}>
            <span>{abText}</span>
          </span>
        </div>
      )}
      {target && (
        <div className="aq-sound-status-cell" data-testid="sound-status-target" data-kind={target.kind}>
          <span className="aq-sound-status-key">{t("st.target")}</span>
          <span className="aq-sound-status-val">
            <span className="aq-sound-status-name" title={target.name}>
              {target.name}
            </span>
            <span className="aq-sound-status-muted">{t(kindKey)}</span>
          </span>
        </div>
      )}
      {!target && activeProfile && editZone === 0 && (
        <div className="aq-sound-status-cell" data-testid="sound-status-target-none">
          <span className="aq-sound-status-key">{t("st.target")}</span>
          <span className="aq-sound-status-val aq-sound-status-muted" title={t("st.targetNone")}>
            <span>{t("st.targetNone")}</span>
          </span>
        </div>
      )}
      <div className="aq-sound-status-cell" data-testid="sound-status-profile">
        <span className="aq-sound-status-key">{t("st.profile")}</span>
        <span className="aq-sound-status-val">
          {activeProfile ? (
            <>
              <span className="aq-sound-status-name" title={profileName!}>
                {profileName}
              </span>
              {chained && <ChainTag testId="chain-tag-status" />}
              {profileNote && (
                <span className="aq-sound-status-muted" title={profileNote} data-testid="sound-status-profile-note">
                  {profileNote}
                </span>
              )}
            </>
          ) : (
            <span className="aq-sound-status-muted">{t("st.noProfile")}</span>
          )}
        </span>
      </div>
    </div>
  );
}
