import { Check, Copy, ExternalLink } from "lucide-react";
import { useEffect, useRef, useState } from "react";
import { copyText, openExternalUrl } from "@/ws/nativeBridge";

/**
 * Fedora: a rendszer csomagjaiból szándékosan kimaradó dekóderek pótlása (elfogadott rajz: kodeklap-rajz-2026-12-28). A lap csak
 * megmutatja a parancsokat; az Aqulify egyiket sem futtatja le.
 */
export const RPMFUSION_GUIDE_URL = "https://rpmfusion.org/Howto/Multimedia";
export const FEDORA_COMMANDS = [
  "sudo dnf install https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm",
  "sudo dnf swap ffmpeg-free ffmpeg --allowerasing",
] as const;
/** Amit a Fedora kihagy, és a teljes készlet pótol; más hiányzó dekódernél a lap nem segítene. */
const FILLABLE = new Set(["h264", "hevc", "vc1"]);
export const guideFits = (guide: string, error: string | undefined, codec: string | undefined) =>
  guide === "fedora" && error === "no_decoder" && FILLABLE.has(codec ?? "");

/** A hangformátumok közül csak ez hiányzik; a többit (AC-3, DTS, TrueHD, AAC) a Fedora csomagja is tudja. */
export const soundFillable = (guide: string, codecs: string[]) => guide === "fedora" && codecs.includes("eac3");

type T = (key: string, vars?: Record<string, string | number>) => string;

function Command({ n, title, text, t }: { n: number; title: string; text: string; t: T }) {
  const [state, setState] = useState<"" | "ok" | "failed">("");
  const code = useRef<HTMLElement | null>(null);
  useEffect(() => {
    if (state !== "ok") return;
    const timer = setTimeout(() => setState(""), 4000);
    return () => clearTimeout(timer);
  }, [state]);
  const copy = async () => {
    const ok = await copyText(text);
    setState(ok ? "ok" : "failed");
    if (!ok && code.current) window.getSelection()?.selectAllChildren(code.current);   // kézzel még másolható
  };
  return (
    <li>
      <b>{`${n}. ${title}`}</b>
      <div className="aq-vid-cmd">
        <code ref={code} dir="ltr" data-testid={`codec-cmd-${n}`}>{text}</code>
        <button type="button" className="aq-btn" onClick={() => void copy()} data-testid={`btn-codec-copy-${n}`}>
          {state === "ok" ? <Check size={13} aria-hidden="true" /> : <Copy size={13} aria-hidden="true" />}
          <span role="status">{t(state === "ok" ? "upd.copied" : "upd.copy")}</span>
        </button>
      </div>
      {state === "failed" && <p role="alert">{t("video.fed.copyFailed")}</p>}
    </li>
  );
}

/** Miért kell a lap: a képhez hiányzik a dekóder, csak a hanghoz hiányzik, vagy megvan, de lassú (a szűkített H.264). */
export type GuideReason = "picture" | "sound" | "slow";
export const GUIDE_TITLE: Record<GuideReason, string> = { picture: "video.fed.title", sound: "video.fed.titleSound", slow: "video.fed.titleSlow" };

export function CodecGuide({ codec, t, onBack, reason = "picture" }: { codec: string; t: T; onBack: () => void; reason?: GuideReason }) {
  const title = t(GUIDE_TITLE[reason], { codec });
  return (
    <section className="aq-vid-guide" aria-label={title} data-testid="codec-guide">
      <h3>{title}</h3>
      <p>{t(reason === "sound" ? "video.fed.introSound" : "video.fed.intro")}</p>
      <ol>
        <Command n={1} title={t("video.fed.step1")} text={FEDORA_COMMANDS[0]} t={t} />
        <Command n={2} title={t("video.fed.step2")} text={FEDORA_COMMANDS[1]} t={t} />
      </ol>
      <p className="aq-vid-guide-note">{t("video.fed.note")}</p>
      <div className="aq-vid-guide-row">
        <button type="button" className="aq-btn" onClick={() => openExternalUrl(RPMFUSION_GUIDE_URL)} data-testid="btn-codec-page">
          <ExternalLink size={13} aria-hidden="true" />
          <span>{t("video.fed.page")}</span>
        </button>
        <button type="button" className="aq-btn" onClick={onBack} data-testid="btn-codec-back">{t("lib.back")}</button>
      </div>
    </section>
  );
}
