import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { isControllable, streamerLabels } from "@/utils/streamers";
import { SetRow } from "./SettingsRows";

/**
 * Beállítások → Hangkimenet, „Hálózat” kártya: a helyi hálózaton felismert lejátszók; a vezérelhetőkre innen is át
 * lehet váltani. Sorokat ad vissza, a kártyát a hívó adja.
 */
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
    <div className="aq-set-group" data-testid="section-streamers">
      <SetRow label={t("ao.streamers")} hint={t("streamer.help")}>
        <button
          type="button"
          className="aq-btn min-w-[110px]"
          disabled={loading}
          onClick={search}
          data-testid="btn-streamers-search"
        >
          {t("ao.streamersSearch")}
        </button>
      </SetRow>

      <div role="status" data-testid="streamers-status" className={status ? "aq-set-note" : "sr-only"}>
        {status}
      </div>

      {devices.length > 0 && (
        <ul className="aq-set-list" data-testid="streamers-list">
          {devices.map((d) => {
            const addr = d.addrs.join(", ");
            const name = d.name || d.model || addr;
            const maker = [d.manufacturer, d.model].filter(Boolean).join(" · ");
            return (
              <li
                key={d.id}
                className="aq-set-list-item"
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
    </div>
  );
}
