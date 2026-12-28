import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";

/** Igaz, ha a Hangzás színpadán az EQ-fejléc látszik (Görbe nézet, kijelölt Equalizer): ilyenkor a váltó ott van. */
export function eqHeaderOnStage(stageMode: string, selectedModule: string): boolean {
  return stageMode === "curve" && selectedModule === "eq";
}

/**
 * P10 (2026-12-24, a tulajdonos: „a feldolgozott/eredeti kétszer látszik”): igaz, ha a színpad fölötti váltó pontosan
 * a megadott modulra hat, vagyis a kettő közül csak az szól. Ilyenkor a modul saját, ugyanazt küldő váltója fölösleges.
 * A színpad fölötti váltó a Hangzás nézetben mindig látszik (az EQ-fejlécben vagy az eszköztárban).
 */
export function listenSwitchCoversOnly(mod: "eq" | "conv", eqOn: boolean, convOn: boolean): boolean {
  return mod === "conv" ? convOn && !eqOn : eqOn && !convOn;
}

/**
 * Most az „Eredeti” szól-e: van szóló Equalizer vagy Convolver, és mindegyik az eredetire van váltva (ugyanaz a
 * szabály, mint a váltó állása).
 */
export function useListeningOriginal(): boolean {
  return useDspStore((s) => {
    const eq = s.modules.eq;
    const conv = s.modules.convolver;
    return (eq || conv) && (!eq || s.ab.eq) && (!conv || s.ab.conv);
  });
}

/**
 * „Hallod: Feldolgozott / Eredeti” A/B váltó (F-026, R19 SegmentedControl).
 *
 * G3c: arra hat, ami éppen szól (Equalizer és / vagy Convolver), a meglévő set_eq_compare / set_conv_compare
 * üzenetekkel; modulonként azonos hangerőre igazít a motor.
 *
 * P1 (2026-12-24, a tulajdonos kérése: „ezeket tedd egy sorba”): ha a színpadon az EQ-fejléc látszik, a váltó annak
 * a sorában ül (`place="eq-header"`, kis méretben, hogy a sor egy sorban maradjon). Ahol nincs EQ-fejléc (vízesés,
 * Analóg, más modul színpada), ott az eszköztárban marad (`place="toolbar"`), hogy mindig elérhető legyen.
 *
 * P17 (2026-12-24, a tulajdonos: „Most szól oldalon a kinyitott dsp részhez kéne feldolgozott/eredeti gomb”):
 * `place="nowplaying"` a Most szól kinyitott DSP-sávjában, ugyanazzal a művelettel, állapottal és letiltással; az
 * azonosítói mások (`np-listen-switch`, `btn-np-ab-*`), hogy a két hely a leltárban külön sor legyen.
 */
export function ListenSwitch({ place }: { place: "toolbar" | "eq-header" | "nowplaying" }) {
  const np = place === "nowplaying";
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const eqOn = useDspStore((s) => s.modules.eq);
  const eqCompare = useDspStore((s) => s.ab.eq);
  const convOn = useDspStore((s) => s.modules.convolver);
  const convCompare = useDspStore((s) => s.ab.conv);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);

  const t = (key: string) => translate(lang, key);
  const abTargets = [eqOn ? ("eq" as const) : null, convOn ? ("conv" as const) : null].filter(
    (m): m is "eq" | "conv" => m !== null
  );
  const abActive = abTargets.length > 0;
  const abOriginal = abActive && abTargets.every((m) => (m === "eq" ? eqCompare : convCompare));

  return (
    <div
      className="aq-listen"
      data-place={place}
      data-active={abActive}
      title={abActive ? t("mt.abTitle") : t("ab.needAny")}
      data-testid={np ? "np-listen-switch" : "listen-switch"}
    >
      <span className="aq-listen-label">{t("ab.hear")}</span>
      <SegmentedControl
        ariaLabel={t("mt.abTitle")}
        value={abOriginal ? "original" : "processed"}
        reason={offline ? t("mcal.err.not_sent") : !abActive ? t("why.moduleOff") : null}
        onChange={(v) => abTargets.forEach((m) => setModuleCompare(m, v === "original"))}
        options={
          np
            ? [
                { value: "processed", label: t("ab.processed"), testId: "btn-np-ab-processed" },
                { value: "original", label: t("ab.original"), testId: "btn-np-ab-original" },
              ]
            : [
                { value: "processed", label: t("ab.processed"), testId: "btn-eq-ab-processed" },
                { value: "original", label: t("ab.original"), testId: "btn-eq-ab-original" },
              ]
        }
      />
    </div>
  );
}
