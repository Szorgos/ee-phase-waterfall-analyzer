import { Dialog } from "@base-ui/react/dialog";
import { AppWindow, Check, Monitor } from "lucide-react";
import { useEffect, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useVideoStore } from "@/store/videoStore";
import type { VideoScreen, VideoStateMessage } from "@/ws/protocol";

/** Ennyi ideig vár a film válaszra, ha közben senki nem nyúl a géphez (pl. telefonról indították): utána az ablakban indul. */
export const ASK_IDLE_MS = 20000;

type T = (key: string, vars?: Record<string, string | number>) => string;

export function screenName(s: VideoScreen, index: number, t: T): string {
  return s.name || t("video.scr.n", { n: index + 1 });
}

/**
 * „Melyik képernyőn menjen a videó?” Indításkor csak több kijelzőnél, és ha nincs megjegyzett válasz; később a Kép lapról.
 * Amíg kérdez, a film az első kockán áll. Nyilak: választás, Enter: lejátszás, Esc: az ablakban marad.
 */
export function ScreenChooser() {
  const ask = useVideoStore((s) => s.askScreen);
  return ask ? <Chooser key={ask.token} change={ask.change} /> : null;
}

function Chooser({ change }: { change: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const screens = useVideoStore((s) => s.screens);
  const engine = useVideoStore((s) => s.engine);
  const now = useVideoStore((s) => s.screen.id);
  const poster = useVideoStore((s) => (s.engine?.id ? s.posters[s.engine.id] : undefined));
  const askPoster = useVideoStore((s) => s.askPoster);
  const answer = useVideoStore((s) => s.answerScreen);
  const refresh = useVideoStore((s) => s.refreshScreens);
  useEffect(() => refresh(), [refresh]);   // az ablakot közben áthúzhatták másik kijelzőre
  // a valószínű válasz az a kijelző, amelyiken nem az Aqulify ablaka van
  const [sel, setSel] = useState<string>(() => (change ? now : (screens.find((s) => !(s.here ?? s.primary)) ?? screens[1])?.id) ?? "");
  const [remember, setRemember] = useState(false);
  const t: T = (key, vars) => translate(lang, key, vars);
  const id = engine?.id;
  useEffect(() => { if (id) askPoster(id); }, [id, askPoster]);
  useEffect(() => {
    if (change) return;
    let timer = 0;
    const arm = () => { window.clearTimeout(timer); timer = window.setTimeout(() => answer("", false), ASK_IDLE_MS); };
    arm();
    const evs = ["pointermove", "pointerdown", "keydown"] as const;
    evs.forEach((e) => window.addEventListener(e, arm, true));
    return () => { window.clearTimeout(timer); evs.forEach((e) => window.removeEventListener(e, arm, true)); };
  }, [change, answer]);

  const row = [...screens].sort((a, b) => (a.x ?? 0) - (b.x ?? 0));
  const total = row.reduce((s, m) => s + m.width, 0);
  const radio = (value: string) => (
    <input type="radio" name="aq-video-screen" className="sr-only" value={value} checked={sel === value} autoFocus={sel === value}
      onChange={() => setSel(value)} data-testid={`video-screen-${value || "window"}`} />
  );
  return (
    <Dialog.Root open onOpenChange={(o) => { if (!o) answer(change ? now : "", false); }}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup aq-vid-chooser" data-testid="dialog-video-screen">
          <form onSubmit={(e) => { e.preventDefault(); answer(sel, remember); }}>
            <div className="aq-vid-chooser-head">
              <Dialog.Title className="m-0 text-[16px] font-semibold text-ink">{t("video.scr.ask")}</Dialog.Title>
              <span dir="auto">{[engine?.title, engine?.duration ? formatDuration(engine.duration) : ""].filter(Boolean).join(" · ")}</span>
            </div>
            <div role="radiogroup" aria-label={t("video.scr.ask")}>
              <div className="aq-vid-monitors">
                {row.map((m) => {
                  const on = sel === m.id;
                  return (
                    <label key={m.id} data-on={on} style={{ flex: `0 1 ${Math.max(24, (100 * m.width) / total)}%` }}>
                      {radio(m.id)}
                      <span className="aq-vid-monitor" style={{ aspectRatio: `${m.width} / ${m.height}` }}>
                        {on && poster ? <img src={poster} alt="" /> : <Monitor size={18} aria-hidden="true" />}
                      </span>
                      <strong dir="auto">{screenName(m, screens.indexOf(m), t)}</strong>
                      <small>{`${m.width} × ${m.height}`}</small>
                    </label>
                  );
                })}
              </div>
              <label className="aq-vid-inwindow" data-on={sel === ""}>
                {radio("")}
                <AppWindow size={18} aria-hidden="true" />
                <span>
                  <strong>{t("video.scr.window")}</strong>
                  <small>{t("video.scr.windowHint")}</small>
                </span>
                {sel === "" && <Check size={16} aria-hidden="true" />}
              </label>
            </div>
            <label className="aq-vid-remember">
              <input type="checkbox" checked={remember} onChange={(e) => setRemember(e.target.checked)} data-testid="video-screen-remember" />
              <span>
                <strong>{t("video.scr.remember")}</strong>
                <small>{t("video.scr.rememberHint")}</small>
              </span>
            </label>
            <div className="flex items-center justify-end gap-2 aq-actions mt-4">
              <button type="submit" className="aq-btn aq-btn-primary" data-testid="btn-video-screen-ok">{t(change ? "video.scr.ok" : "np.play")}</button>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}

/** Az ablakban, amíg a film másik kijelzőn megy: hol van, és hogyan jön vissza. A kis kép (children) élő, ahol lehet. */
export function ScreenCard({ children }: { children: React.ReactNode }) {
  const lang = useAppStore((s) => s.lang);
  const screen = useVideoStore((s) => s.screen);
  const info = useVideoStore((s) => s.screens.find((x) => x.id === s.screen.id));
  const index = useVideoStore((s) => s.screens.findIndex((x) => x.id === s.screen.id));
  const set = useVideoStore((s) => s.set);
  const change = useVideoStore((s) => s.changeScreen);
  const playing = usePlayerStore((s) => s.media.playing);
  const t: T = (key, vars) => translate(lang, key, vars);
  const ratio = info ? info.width / info.height : 16 / 9;
  return (
    <div className="aq-vid-elsewhere" data-testid="video-elsewhere">
      {screen.live && <div className="aq-vid-mini" style={{ aspectRatio: String(ratio) }}>{children}</div>}
      <p>
        <i data-on={playing} aria-hidden="true" />
        {t("video.scr.here", { name: info ? screenName(info, index, t) : screen.name })}
      </p>
      {info && <small>{`${info.width} × ${info.height}`}</small>}
      <div>
        <button type="button" className="aq-btn aq-btn-primary" onClick={() => set("screen", "")} data-testid="btn-video-back">{t("video.scr.back")}</button>
        <button type="button" className="aq-btn" onClick={change} data-testid="btn-video-other-screen">{t("video.scr.other")}</button>
      </div>
    </div>
  );
}

/** Az ablakban, amíg a film a kisablakban megy. A kép itt álló: a film kis képe, ha van. */
export function MiniCard({ engine, t, children }: { engine: VideoStateMessage; t: T; children?: React.ReactNode }) {
  const id = engine.id;
  const poster = useVideoStore((s) => (id ? s.posters[id] : undefined));
  const askPoster = useVideoStore((s) => s.askPoster);
  const set = useVideoStore((s) => s.set);
  useEffect(() => { if (id) askPoster(id); }, [id, askPoster]);
  return (
    <div className="aq-vid-message aq-vid-inmini" data-testid="video-mini-card">
      {poster && <img src={poster} alt="" />}
      <p className="aq-vid-loading-title" role="status">{t("video.miniHere")}</p>
      {engine.miniTop === false && <p data-testid="video-mini-notop">{t("video.miniNoTop")}</p>}
      <button type="button" className="aq-btn aq-btn-primary" onClick={() => set("mini", false)} data-testid="btn-video-mini-back">{t("video.miniReturn")}</button>
      {children}
    </div>
  );
}
