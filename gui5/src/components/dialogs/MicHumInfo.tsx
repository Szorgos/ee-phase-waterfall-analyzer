import type { MicFxState, MicRawState } from "@/ws/protocol";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** S3 (D4): a felület ekkora hatástól kínálja fel a brumm kivonását (a motor `hum::kOfferDb`-jével egyezik). */
export const HUM_OFFER_DB = 0.5;

/**
 * S3: a mikrofon nyers (RAW) felvételi módjának sora (`mic_raw`, `mic_fx`; csak Windowson, helyi mikrofonnál).
 * Azt mondja ki, amit a motor tud: a nyers mód be van-e kapcsolva, és ha nincs, a hangjavítások állapotát. Mező
 * nélkül (más platform, telefon, régi motor) null.
 */
export function micRawText(t: T, raw: MicRawState | null | undefined, fx: MicFxState | null | undefined): string | null {
  if (raw !== "active" && raw !== "unsupported" && raw !== "failed") return null;
  if (raw === "active") return t("micraw.active");
  const fxKey = fx === "on" || fx === "off" ? fx : "unknown";
  return `${t(`micraw.${raw}`)} ${t(`micraw.fx.${fxKey}`)}`;
}

export interface HumFields {
  hum_hz?: number;
  hum_effect_db?: number;
  hum_removed?: boolean;
  hum_rejected?: boolean;
}

/**
 * S3: a hálózati brumm sora a mérés eredményénél és a „Brumm kivonása a következő méréseknél” kapcsoló.
 * - Brumm nélkül (nincs `hum_hz`) semmi, kivéve ha a kapcsoló be van kapcsolva: akkor ki is kapcsolható.
 * - Kivonva: kimondja. Elvetve (nem állandó): kimondja, miért nem vonható ki; kapcsoló nincs.
 * - Elvetve, de a hatás 0,5 dB alatt: nincs szöveg. A mért görbét nem érinti, és a jelzés az 50 Hz körüli
 *   szobarezonancia lecsengéséből is jöhet, ezért a felület nem állít brummot.
 * - Egyébként a hatás: 0,5 dB-től felkínálja a kivonást, alatta csak tájékoztat.
 */
export function HumResultInfo({
  t,
  result,
  removeHum,
  disabled,
  onToggle,
}: {
  t: T;
  result: HumFields;
  removeHum: boolean;
  disabled?: boolean;
  onToggle: (on: boolean) => void;
}) {
  const hz = result.hum_hz;
  const hasHum = hz === 50 || hz === 60;
  const effect = typeof result.hum_effect_db === "number" && Number.isFinite(result.hum_effect_db) ? result.hum_effect_db : null;
  const removed = hasHum && result.hum_removed === true;
  const small = effect !== null && effect < HUM_OFFER_DB;
  const rejectedSmall = hasHum && !removed && result.hum_rejected === true && small;
  const rejected = hasHum && result.hum_rejected === true && !rejectedSmall;
  const offer = hasHum && !removed && !rejected && effect !== null && !small;
  const showToggle = removeHum || offer;
  const showText = hasHum && !rejectedSmall;
  if (!showText && !showToggle) return null;

  const parts: string[] = [];
  if (showText) {
    parts.push(t("hum.found", { hz: hz as number }));
    if (removed) parts.push(t("hum.removed"));
    else if (rejected) parts.push(t("hum.rejected"));
    else if (effect !== null) parts.push(small ? t("hum.small") : t("hum.effect", { db: effect.toFixed(1) }));
  }
  return (
    <div className="flex flex-col gap-1.5 text-[11px]" data-testid="room-hum">
      {parts.length > 0 && (
        <span className={rejected ? "text-ink" : "text-ink-muted"} data-testid="room-hum-text" role={rejected ? "status" : undefined}>
          {parts.join(" ")}
        </span>
      )}
      {showText && (
        <span className="text-ink-muted" data-testid="room-hum-touch">
          {t("hum.touchTest")}
        </span>
      )}
      {showToggle && (
        <label className="flex items-start gap-2 cursor-pointer">
          <input
            type="checkbox"
            className="mt-0.5"
            checked={removeHum}
            disabled={disabled}
            onChange={(e) => onToggle(e.target.checked)}
            data-testid="chk-room-remove-hum"
          />
          <span>
            <span className="text-ink">{t("hum.toggle")}</span>
            <span className="block text-ink-muted">{t("hum.toggleHint")}</span>
          </span>
        </label>
      )}
    </div>
  );
}
