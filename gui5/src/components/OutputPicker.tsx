import { useState } from "react";
import { Popover } from "@base-ui/react/popover";
import { Check, Cast } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { isControllable, sinkMaxKhz } from "@/utils/streamers";
import type { StreamerDevice } from "@/ws/protocol";

const choiceClass =
  "flex items-center gap-2 w-full min-w-0 text-start rounded-sm border px-2.5 py-1.5 cursor-pointer text-ink";

/**
 * „Hol szóljon?”: ez a gép vagy egy hálózati lejátszó (lejátszósáv). Csak akkor látszik, ha a motor küldött
 * `streamer_target`-et, és ezt a gépet vezéreljük (távoli gépen a motor a váltást elutasítja).
 */
export function OutputPicker() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const remote = useAppStore((s) => s.activeTargetId !== "local");
  const target = useStreamerStore((s) => s.target);
  const select = useStreamerStore((s) => s.select);
  const { devices, loading, error, searched } = useSystemStore((s) => s.streamers);
  const search = useSystemStore((s) => s.searchStreamers);
  const [open, setOpen] = useState(false);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  if (!connected || remote || !target) return null;

  const streaming = isStreaming(target);
  const controllable = devices.filter((d) => isControllable(d.protocols));
  const others = devices.filter((d) => !isControllable(d.protocols));

  const status = loading
    ? t("ao.streamersSearching")
    : error === "remote"
      ? t("ao.streamersRemote")
      : error === "failed"
        ? t("ao.streamersFailed")
        : !searched
          ? ""
          : devices.length === 0
            ? t("ao.streamersEmpty")
            : controllable.length === 0
              ? t("streamer.noneControllable")
              : "";

  const choose = (id: string) => {
    setOpen(false);
    select(id);
  };

  const name = (d: StreamerDevice) => d.name || d.model || d.addrs.join(", ");

  const choice = (id: string, title: string, detail: string) => {
    const on = target.id === id;
    return (
      <button
        key={id || "local"}
        type="button"
        className={`${choiceClass} ${on ? "border-accent bg-accent/12" : "border-border bg-surface-0 hover:border-border-strong"}`}
        aria-pressed={on}
        onClick={() => choose(id)}
        data-testid="output-choice"
        data-output-id={id}
      >
        <span className="min-w-0 flex-1">
          <span className="block text-[12px] font-medium truncate">{title}</span>
          {detail && <span className="block text-[11px] text-ink-muted truncate">{detail}</span>}
        </span>
        {on && <Check size={13} className="text-accent shrink-0" aria-hidden="true" />}
      </button>
    );
  };

  return (
    <Popover.Root
      open={open}
      onOpenChange={(next) => {
        setOpen(next);
        // Az első megnyitáskor magától keres.
        if (next && !searched && !loading) search();
      }}
    >
      <Popover.Trigger
        className={`aq-btn h-[28px] px-1.5 shrink-0 ${streaming ? "aq-btn-active" : "aq-btn-ghost"}`}
        aria-label={t("streamer.where")}
        title={streaming ? t("streamer.playingOn", { name: target.name || target.id }) : t("streamer.where")}
        data-testid="btn-output-picker"
      >
        <Cast size={15} aria-hidden="true" />
      </Popover.Trigger>
      <Popover.Portal>
        {/* A réteg a pozicionálón van (R1, --z-popover), különben a felugró a törzs (.e2-body) alá kerül (L9) */}
        <Popover.Positioner className="aq-popover-positioner" sideOffset={8} align="end" side="top" collisionPadding={8}>
          <Popover.Popup
            className="aq-popover-panel p-2 w-[min(320px,calc(100vw-16px))] max-h-[var(--available-height)] overflow-y-auto flex flex-col gap-1.5"
            data-testid="output-picker"
          >
            <Popover.Title className="m-0 px-0.5 text-[12px] font-semibold">{t("streamer.where")}</Popover.Title>
            {choice("", t("streamer.thisDevice"), "")}
            {controllable.map((d) => {
              const khz = sinkMaxKhz(d.protocols);
              const maker = [d.manufacturer, d.model].filter(Boolean).join(" · ");
              const rate = khz ? t("streamer.rateMax", { khz }) : t("streamer.rateUnknown");
              return choice(d.id, name(d), maker ? `${maker} · ${rate}` : rate);
            })}
            {/* A kiválasztott lejátszó akkor is látszik, ha a legutóbbi keresés nem találta meg. */}
            {streaming && !controllable.some((d) => d.id === target.id) && choice(target.id, target.name || target.id, "")}
            {others.map((d) => (
              <div
                key={d.id}
                className="rounded-sm border border-border px-2.5 py-1.5 opacity-60"
                data-testid="output-uncontrollable"
              >
                <div className="text-[12px] truncate">{name(d)}</div>
                <div className="text-[11px] text-ink-muted">{t("streamer.discoveryOnly")}</div>
              </div>
            ))}
            <div role="status" className={status ? "px-0.5 text-[11px] text-ink-muted" : "sr-only"}>
              {status}
            </div>
            <ReasonButton
              className="aq-btn h-[28px] justify-center text-[12px]"
              reason={loading ? t("why.searching") : null}
              onClick={search}
              data-testid="btn-output-search"
            >
              {t("ao.streamersSearch")}
            </ReasonButton>
            <Popover.Description className="m-0 px-0.5 pt-1.5 border-t border-border text-[11px] leading-snug text-ink-muted">
              {t("streamer.help")}
            </Popover.Description>
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}
