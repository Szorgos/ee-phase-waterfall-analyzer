import { useId, useRef, useState } from "react";
import { Popover } from "@base-ui/react/popover";
import { ChevronRight, CircleHelp, X } from "lucide-react";
import { openHelp } from "@/help/helpStore";
import { QuietResults } from "@/help/quietResults";
import "@/help/help.css";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { quietStatusText } from "@/utils/quietStatus";
import "@/styles/views/quiet.css";
import { SetRow, SetSwitch } from "./SettingsRows";

export const QUIET_ARTICLE = "audiofil-huncutsag";

/** A kérdőjel: kis ablak a lényeggel, onnan a teljes cikk. */
function QuietHelp({ name }: { name: string }) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const trigger = useRef<HTMLButtonElement | null>(null);
  // Az ablak a Beállítások területén belül marad: a fejlécre és a lejátszósávra hosszú szövegnél sem lóg rá
  const [area, setArea] = useState<Element | null>(null);
  return (
    <Popover.Root onOpenChange={(open) => { if (open) setArea(trigger.current?.closest(".aq-set") ?? null); }}>
      <Popover.Trigger ref={trigger} className="aq-quiet-help" aria-label={t("help.linkTitle", { title: name })} data-testid="btn-quiet-help">
        <CircleHelp size={15} aria-hidden="true" />
      </Popover.Trigger>
      <Popover.Portal>
        <Popover.Positioner className="aq-popover-positioner" sideOffset={8} align="start" collisionBoundary={area ?? undefined} collisionPadding={area ? 0 : 8}>
          <Popover.Popup className="aq-popover-panel aq-quiet-pop" data-testid="quiet-help">
            <header>
              <Popover.Title className="m-0 text-[15px] font-semibold text-ink">{name}</Popover.Title>
              <Popover.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
                <X size={14} aria-hidden="true" />
              </Popover.Close>
            </header>
            <div className="aq-help-article">
              <p>{t("quiet.p.short")}</p>
              <ul>
                <li>{t("quiet.p.ram")}</li>
                <li>{t("quiet.p.lock")}</li>
                <li>{t("quiet.p.pause")}</li>
              </ul>
              <QuietResults />
              <h3>{t("quiet.p.why")}</h3>
              <p>{t("quiet.p.whyText")}</p>
              <div className="aq-help-related">
                <Popover.Close className="aq-help-link" onClick={() => openHelp(QUIET_ARTICLE)} data-testid="btn-quiet-article">
                  <span>{t("quiet.p.full")}</span>
                  <ChevronRight size={13} className="rtl:rotate-180" aria-hidden="true" />
                </Popover.Close>
              </div>
            </div>
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}

/** „Audiofil úri huncutság”: a Lejátszó lap legutolsó sora. Csak olyan motornál jelenik meg, amelyik tudja. */
export function QuietRow({ name, disabled }: { name: string; disabled: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const on = useSystemStore((s) => Boolean(s.audioOpts.quietPlayback));
  const status = useSystemStore((s) => s.lastStatus);
  const updateAudioOpts = useSystemStore((s) => s.updateAudioOpts);
  const id = useId();
  const state = on ? quietStatusText(lang, status?.quiet, status?.preload) : null;
  return (
    <SetRow
      testId="row-quiet"
      label={
        <span className="aq-quiet-name">
          <label htmlFor={id}>{name}</label>
          <QuietHelp name={name} />
        </span>
      }
      hint={
        <>
          <span id={`${id}-hint`}>{translate(lang, "quiet.hint")}</span>
          {state && (
            <span className="aq-set-state" data-testid="quiet-status">
              {state}
            </span>
          )}
        </>
      }
    >
      <SetSwitch
        id={id}
        aria-describedby={`${id}-hint`}
        disabled={disabled}
        checked={on}
        onChange={(e) => updateAudioOpts({ quietPlayback: e.target.checked })}
        data-testid="ao-quiet"
      />
    </SetRow>
  );
}