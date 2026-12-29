import { Popover } from "@base-ui/react/popover";
import { Bookmark, ChevronLeft, ChevronRight, List, MoreHorizontal, Repeat, Square, Timer, X } from "lucide-react";
import { type ReactNode, useEffect, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { keyActionOf, keyLabel, useKeysStore } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { askMarks, loopFits, stepLoop, useVideoStore, videoVisible, whatPlays } from "@/store/videoStore";
import { MarkRow, minutesLeft, SLEEP_MINUTES } from "@/views/nowplaying/VideoPanels";
import { sendEngineMessage } from "@/ws/session";
import "@/styles/views/zene-tobb.css";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** Mi vezérelhető most: csak a saját lejátszónk (más program hangja nem), és csak amit a motor jelez. */
function useExtras() {
  const caps = useDspStore((s) => s.caps);
  const media = usePlayerStore((s) => s.media);
  const queueItem = usePlayerStore((s) => (s.queueIndex >= 0 ? s.queueItems[s.queueIndex] : undefined));
  const engine = useVideoStore((s) => s.engine);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const activeView = useAppStore((s) => s.activeView);
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const now = connected ? whatPlays(engine, media, queueItem) : null;
  const track = now !== null && now.kind !== "radio" && now.duration > 0;
  return {
    now,
    /** A film saját lapja látszik: ott a kép „Több” gombja tudja ugyanezt, itt nem ismétlődik */
    filmPage: activeView === "cover" && videoVisible(engine, media.available),
    stop: now !== null && caps.includes("stop_after"),
    loop: track && !streaming && media.can.seek && loopFits(caps, engine),
    marks: track && now.id !== "" && caps.includes("marks"),
  };
}

const chosen = { minutes: 0 };   // melyik perc gombja volt az utolsó; a motor csak a hátralévő időt mondja
const setTimer = (minutes: number) => {
  chosen.minutes = minutes;
  sendEngineMessage(minutes > 0 ? { type: "stop_after", mode: "time", minutes } : { type: "stop_after", mode: "off" });
};

/** A lejátszósáv „három pont” gombja és menüje (rajz: _eszkozok/rajzok-2026-12-29-zene), az R és a J billentyűvel. */
export function PlayExtras() {
  const lang = useAppStore((s) => s.lang);
  const t: T = (key, vars) => translate(lang, key, vars);
  const x = useExtras();
  const status = useSystemStore((s) => s.lastStatus);
  const keys = useKeysStore((s) => s.keys);
  const marks = useVideoStore((s) => s.marks?.items);
  const addMark = useVideoStore((s) => s.addMark);
  const [open, setOpen] = useState(false);
  const [page, setPage] = useState<"main" | "marks">("main");
  const { filmPage, loop: canLoop, marks: canMark } = x;
  // Az élő adásnak nincs vége: a „Megállás a szám végén” ott nem teljesülne, a később indított zenét viszont megállítaná
  const radio = x.now?.kind === "radio", endless = radio && x.stop && status?.stopAfter?.mode === "item";
  useEffect(() => { if (endless) setTimer(0); }, [endless]);
  const id = x.now?.id ?? "";
  useEffect(() => askMarks(), [id, canMark]);   // számváltáskor az új szám jelölései kellenek

  // A film lapján ugyanezt a VideoStage kezeli
  useEffect(() => {
    if (filmPage || (!canLoop && !canMark)) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.defaultPrevented || e.repeat) return;
      const action = keyActionOf(e, true);
      const run = action === "loop" && canLoop ? stepLoop : action === "mark" && canMark ? addMark : null;
      if (!run || document.querySelector(':is([role="dialog"], [role="alertdialog"]):not([data-closed])')) return;
      e.preventDefault();
      run();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [filmPage, canLoop, canMark, addMark]);

  if (filmPage || !(x.stop || x.loop || x.marks)) return null;
  const stop = x.stop ? status?.stopAfter : undefined;
  const timed = stop?.mode === "time";
  const left = minutesLeft(stop?.left);
  const film = x.now!.kind === "video";
  const active = (stop !== undefined && stop.mode !== "off") || (x.loop && status?.loop !== undefined);
  const name = timed ? `${t("np.extras")}: ${t("np.stopsIn", { n: left })}` : t("np.extras");
  const kbd = (combo: string) => combo && <kbd>{keyLabel(combo, t("key.space"))}</kbd>;
  const row = (id: string, Icon: typeof Repeat, label: string, run: () => void, end: ReactNode) => (
    <button type="button" className="aq-px-row" onClick={run} data-testid={`btn-px-${id}`}>
      <Icon size={15} aria-hidden="true" /><span>{label}</span>{end}
    </button>
  );
  const pick = timed ? (chosen.minutes * 60 >= (stop.left ?? 0) ? chosen.minutes : -1) : 0;
  return (
    <Popover.Root open={open} onOpenChange={(o, d) => {
      // az átnevezés mezőjéből az Esc csak a mezőt hagyja el
      if (!o && d.reason === "escape-key" && (d.event.target as HTMLElement | null)?.tagName === "INPUT") return;
      setOpen(o);
      if (o) setPage("main");
    }}>
      <Popover.Trigger className="aq-btn aq-btn-ghost aq-pb-btn aq-px-btn" data-on={active} aria-label={name} title={name} data-testid="player-extras">
        {timed ? <><Timer size={15} aria-hidden="true" /><b>{t("np.minShort", { n: left })}</b></> : <MoreHorizontal size={16} aria-hidden="true" />}
      </Popover.Trigger>
      <Popover.Portal>
        <Popover.Positioner className="aq-popover-positioner" sideOffset={9} align="center" side="top" collisionPadding={8}>
          <Popover.Popup className="aq-px-menu" aria-label={t("np.extras")} data-testid="px-menu">
            {page === "marks" && x.marks ? (
              <>
                <div className="aq-px-head">
                  <button type="button" className="aq-btn aq-btn-ghost" aria-label={t("rw.navBack")} title={t("rw.navBack")} onClick={() => setPage("main")} data-testid="btn-px-back"><ChevronLeft size={16} className="rtl:rotate-180" aria-hidden="true" /></button>
                  <strong>{t("video.myMarks")}</strong>
                </div>
                {marks?.length ? (
                  <ul className="aq-px-marks">{marks.map((m, i) => <MarkRow key={m.n} t={t} mark={m} index={i} duration={x.now!.duration} here={false} plain />)}</ul>
                ) : (
                  <p data-testid="px-no-marks">{t(film ? "video.noMarks" : "np.noMarks")}</p>
                )}
                <hr />
                {row("mark-here", Bookmark, t("video.markHere"), addMark, kbd(keys.mark))}
              </>
            ) : (
              <>
                {x.stop && (
                  <>
                    <div className="aq-px-row"><Timer size={15} aria-hidden="true" /><span>{t("video.sleep")}</span><small data-testid="px-left">{timed ? t("video.sleepLeft", { n: left }) : t("video.subOff")}</small></div>
                    <div className="aq-px-times" role="radiogroup" aria-label={t("video.sleep")}>
                      {[0, ...SLEEP_MINUTES].map((n) => (
                        <button key={n} type="button" role="radio" aria-checked={pick === n} aria-label={n ? t("video.sleepMin", { n }) : t("video.subOff")} onClick={() => { if (n || timed) setTimer(n); }} data-testid={`btn-px-time-${n}`}>
                          {n ? t("np.minShort", { n }) : t("video.subOff")}
                        </button>
                      ))}
                    </div>
                    {!radio && (
                      <label className="aq-px-row">
                        <Square size={15} aria-hidden="true" /><span>{t(film ? "video.stopAtEnd" : "np.stopAtEnd")}</span>
                        <input type="checkbox" className="aq-set-switch" data-on={t("mod.btnOn")} data-off={t("mod.btnOff")} checked={stop?.mode === "item"}
                          onChange={(e) => sendEngineMessage({ type: "stop_after", mode: e.target.checked ? "item" : "off" })} data-testid="px-stop-end" />
                      </label>
                    )}
                  </>
                )}
                {x.stop && (x.loop || x.marks) && <hr />}
                {x.loop && row("loop", Repeat, status?.loop ? `${t("video.loop")}: ${t(status.loop.b === undefined ? "video.loopEndHere" : "video.loopStop")}` : t("video.loop"), stepLoop, kbd(keys.loop))}
                {x.marks && row("mark", Bookmark, t("video.markHere"), addMark, kbd(keys.mark))}
                {x.marks && row("marks", List, t("video.myMarks"), () => setPage("marks"), <><small>{marks?.length || ""}</small><ChevronRight size={14} className="rtl:rotate-180" aria-hidden="true" /></>)}
              </>
            )}
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}

/** Ami be van kapcsolva, az a Most szól lapon a cím alatt látszik, és ott ki is kapcsolható; különben semmi. */
export function ActiveExtras() {
  const lang = useAppStore((s) => s.lang);
  const t: T = (key, vars) => translate(lang, key, vars);
  const x = useExtras();
  const status = useSystemStore((s) => s.lastStatus);
  const stop = x.stop && status?.stopAfter?.mode !== "off" ? status?.stopAfter : undefined;
  const loop = x.loop ? status?.loop : undefined;
  if (!stop && !loop) return null;
  const off = (label: string, run: () => void, id: string) => (
    <button type="button" aria-label={`${t("np.turnOff")}: ${label}`} title={t("np.turnOff")} onClick={run} data-testid={id}><X size={13} aria-hidden="true" /></button>
  );
  const stopText = stop && (stop.mode === "time" ? t("np.stopsIn", { n: minutesLeft(stop.left) }) : t("np.stopAtEnd"));
  const loopText = loop && (loop.b === undefined ? t("video.loopFrom", { a: formatDuration(loop.a) }) : t("video.loopRange", { a: formatDuration(loop.a), b: formatDuration(loop.b) }));
  return (
    <div className="aq-px-active" data-testid="px-active">
      {stopText && <span data-testid="px-active-stop"><Timer size={14} aria-hidden="true" />{stopText}{off(stopText, () => setTimer(0), "btn-px-stop-off")}</span>}
      {loop && loopText && (
        <span data-testid="px-active-loop">
          <Repeat size={14} aria-hidden="true" />{loopText}
          {loop.b === undefined && <button type="button" className="aq-px-here" onClick={stepLoop} data-testid="btn-px-loop-end">{t("video.loopEndHere")}</button>}
          {off(loopText, () => sendEngineMessage({ type: "loop_set", a: -1 }), "btn-px-loop-off")}
        </span>
      )}
    </div>
  );
}

/** Egy perccel a megállás előtt, bármelyik lapon; a film lapján a kép sarkában szól. */
export function StopSoon() {
  const lang = useAppStore((s) => s.lang);
  const x = useExtras();
  const left = useSystemStore((s) => (s.lastStatus?.stopAfter?.mode === "time" ? s.lastStatus.stopAfter.left : undefined));
  const show = x.stop && !x.filmPage && left !== undefined && left <= 60;
  return (
    <div className="aq-px-soon" role="status">
      {show && (
        <div data-testid="px-soon">
          <Timer size={16} aria-hidden="true" />
          <span>{translate(lang, "video.sleepSoon")}</span>
          <button type="button" onClick={() => setTimer(minutesLeft(left) + 15)} data-testid="btn-px-soon-more">{translate(lang, "video.sleepMore")}</button>
        </div>
      )}
    </div>
  );
}
