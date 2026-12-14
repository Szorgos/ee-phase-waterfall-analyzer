import { Network } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { isControllable, streamerLabels } from "@/utils/streamers";

/** Beállítások → Hangkimenet: a helyi hálózaton felismert lejátszók; a vezérelhetőkre innen is át lehet váltani. */
export function StreamerList() {
  const lang = useAppStore((s) => s.lang);
  const { devices, loading, error, searched } = useSystemStore((s) => s.streamers);
  const search = useSystemStore((s) => s.searchStreamers);
  const remote = useAppStore((s) => s.activeTargetId !== "local");
  const target = useStreamerStore((s) => s.target);
  const select = useStreamerStore((s) => s.select);
  const t = (key: string) => translate(lang, key);

  const status = loading
    ? t("ao.streamersSearching")
    : error === "remote"
      ? t("ao.streamersRemote")
      : error === "failed"
        ? t("ao.streamersFailed")
        : searched && devices.length === 0
          ? t("ao.streamersEmpty")
          : "";

  return (
    <section
      className="rounded-md border border-border bg-surface-1 p-4 flex flex-col gap-3 text-[12px]"
      data-testid="section-streamers"
    >
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <Network size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ao.streamers")}</h3>
        </div>
        <button
          type="button"
          className="aq-btn h-[30px] min-w-[110px] text-[12px]"
          disabled={loading}
          onClick={search}
          data-testid="btn-streamers-search"
        >
          {t("ao.streamersSearch")}
        </button>
      </div>

      <div className="text-[11px] text-ink-muted">{t("streamer.help")}</div>

      <div role="status" data-testid="streamers-status" className={status ? "text-ink-muted" : "sr-only"}>
        {status}
      </div>

      {devices.length > 0 && (
        <ul className="m-0 p-0 list-none flex flex-col gap-2" data-testid="streamers-list">
          {devices.map((d) => {
            const addr = d.addrs.join(", ");
            const name = d.name || d.model || addr;
            const maker = [d.manufacturer, d.model].filter(Boolean).join(" · ");
            return (
              <li
                key={d.id}
                className="rounded-sm border border-border bg-surface-0 p-2.5 flex flex-wrap items-center justify-between gap-2"
                data-testid="streamer-row"
              >
                <div className="min-w-0 flex-1 basis-48">
                  <div className="font-medium text-ink truncate" title={name}>
                    {name}
                  </div>
                  {maker && (
                    <div className="text-[11px] text-ink-muted truncate" title={maker}>
                      {maker}
                    </div>
                  )}
                  <div className="text-[11px] text-ink-subtle font-mono break-all">{addr}</div>
                </div>
                <div className="flex flex-wrap items-center gap-1">
                  {streamerLabels(d.protocols).map((l) => (
                    <span
                      key={l.id}
                      className="rounded-sm border border-border px-1.5 py-0.5 text-[11px] text-ink-muted"
                      data-testid="streamer-label"
                    >
                      {l.key ? t(l.key) : l.text}
                    </span>
                  ))}
                  {target && !remote && isControllable(d.protocols) && (
                    <button
                      type="button"
                      className={`aq-btn h-[28px] text-[12px] ${target.id === d.id ? "aq-btn-active" : ""}`}
                      aria-pressed={target.id === d.id}
                      // Bekapcsolt állapotban a második nyomás visszavált erre a gépre (streamer_select {id:""},
                      // mint a sáv „Vissza erre a gépre” gombja)
                      onClick={() => select(target.id === d.id ? "" : d.id)}
                      data-testid="btn-streamer-play-here"
                    >
                      {t("streamer.playHere")}
                    </button>
                  )}
                </div>
              </li>
            );
          })}
        </ul>
      )}
    </section>
  );
}
