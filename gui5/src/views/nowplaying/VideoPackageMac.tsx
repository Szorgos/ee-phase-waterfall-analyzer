import { Dialog } from "@base-ui/react/dialog";
import { Check, Download, ExternalLink, Loader2, Search, TriangleAlert } from "lucide-react";
import { useEffect, useState } from "react";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { CopyButton, type T } from "@/views/nowplaying/VideoPackageCopy";
import { openExternalUrl } from "@/ws/nativeBridge";
import type { MacPackage, VideoPackageInfo, VideoPackageResult } from "@/ws/videoPackage";

/**
 * „Csomag a videóhoz” Macen (elfogadott rajz: _eszkozok/rajzok-2026-12-29-mac/1-csomag-beszerzese.png): a könyvtárat
 * csomagkezelő adja. A nevet, a parancsot, a címeket és hogy innen telepíthető-e, mindet az ablak mondja meg.
 */

/** Az első macOS, amelyhez a Homebrew kész csomagot ad; csak a magyarázó mondathoz. */
const READY_FROM = 15;

/** Miért nem használható, ami a gépen van: az eredményből, újranyitáskor az ablak jelzéséből. */
export function macProblem(mac: MacPackage, result: VideoPackageResult | null, t: T): string {
  if (result === "install_failed") return t("video.pkg.inFailed");
  if (result === "offline") return t("video.pkg.offline");
  const why = result === "unsafe" || result === "load_failed" ? result : mac.reason;
  return why === "unsafe" ? t("video.pkg.unsafe") : why === "load_failed" ? t("video.pkg.cantLoad") : "";
}

export const macFound = (info: VideoPackageInfo, t: T): string => (info.mac?.dir ? t("video.pkg.found", { dir: info.mac.dir, version: info.version }) : "");

function SearchButton({ primary = false, t }: { primary?: boolean; t: T }) {
  const busy = useVideoPackageStore((s) => s.busy);
  const search = useVideoPackageStore((s) => s.search);
  const on = busy === "search";
  return (
    <button type="button" className={primary ? "aq-btn aq-btn-primary" : "aq-btn"} disabled={busy !== null} onClick={() => void search()} data-testid="btn-vpk-search">
      {on ? <Loader2 size={13} className="animate-spin" aria-hidden="true" /> : <Search size={13} aria-hidden="true" />}
      <span role="status">{t(on ? "video.pkg.checking" : "video.pkg.findNow")}</span>
    </button>
  );
}

/** „Telepítés most”; közben az eltelt idő és a települő csomag neve. Százalék nincs: a csomagkezelő nem ad megbízhatót. */
function InstallNow({ info, t }: { info: VideoPackageInfo; t: T }) {
  const { busy, item, since, download, stop } = useVideoPackageStore();
  const running = busy === "download";
  const checking = busy === "check";
  const [, tick] = useState(0);
  useEffect(() => {
    if (!running) return;
    const id = window.setInterval(() => tick((n) => n + 1), 5000);
    return () => window.clearInterval(id);
  }, [running]);
  const minutes = Math.floor((Date.now() - since) / 60_000);
  // a csomag és minden függősége; kerekítve, mert változatonként más
  const size = info.bytes > 0 ? ` (${t("video.pkg.sizeAbout", { mb: Math.round(info.bytes / 1e7) * 10 })})` : "";
  const state = [minutes > 0 ? t("video.pkg.inElapsed", { n: minutes }) : "", item ? t("video.pkg.inItem", { item }) : ""].filter(Boolean).join(" · ");
  return (
    <div className="aq-vpk-dl" data-testid="vpk-install">
      <span>
        {t(running ? "video.pkg.inRunning" : checking ? "video.pkg.checking" : "video.pkg.inTitle")}
        {!checking && <small>{(running && state) || `${t("video.pkg.inHint", { source: info.source })}${size}`}</small>}
      </span>
      {checking ? (
        <Loader2 size={18} className="animate-spin" aria-hidden="true" />
      ) : running ? (
        <button type="button" className="aq-btn" onClick={stop} data-testid="btn-vpk-stop">
          {t("subalign.abort")}
        </button>
      ) : (
        <button type="button" className="aq-btn aq-btn-primary" disabled={busy !== null} onClick={() => void download()} data-testid="btn-vpk-download">
          <Download size={13} aria-hidden="true" />
          <span>{t("video.pkg.inNow")}</span>
        </button>
      )}
      {running && (
        <div className="aq-vpk-bar" data-unknown="true" role="progressbar" aria-label={t("video.pkg.inRunning")} aria-valuetext={state || undefined}>
          <i />
        </div>
      )}
    </div>
  );
}

export function MacSteps({ info, mac, result, t }: { info: VideoPackageInfo; mac: MacPackage; result: VideoPackageResult | null; t: T }) {
  const busy = useVideoPackageStore((s) => s.busy);
  const resume = useVideoPackageStore((s) => s.resume);
  const postpone = useVideoPackageStore((s) => s.postpone);
  const installing = busy === "download" || busy === "check";
  const problem = installing ? "" : macProblem(mac, result, t);
  const intel = mac.cpu === "x86_64";
  const old = !intel && mac.osMajor > 0 && mac.osMajor < READY_FROM;
  return (
    <>
      <Dialog.Description className="aq-vpk-text">
        <strong>{t("video.pkg.notOurs")}</strong> {t("video.pkg.intro")}
      </Dialog.Description>
      <p className="aq-vpk-note">{t("video.expText")}</p>
      {problem && (
        <p className="aq-vpk-result" data-ok="false" role="alert" data-testid="vpk-problem">
          <TriangleAlert size={19} aria-hidden="true" />
          <span>{problem}</span>
        </p>
      )}
      {(intel || old) && <p className="aq-vpk-note" data-strong="true" data-testid="vpk-why">{t(intel ? "video.pkg.intel" : "video.pkg.oldMac")}</p>}
      <dl className="aq-vpk-facts">
        <dt>{t("video.pkg.source")}</dt>
        <dd>
          {info.source}
          <code dir="ltr">{info.pageUrl.replace(/^https?:\/\/|\/$/g, "")}</code>
        </dd>
        {info.license && <><dt>{t("video.pkg.license")}</dt><dd>{info.license}</dd></>}
      </dl>
      {mac.canInstall && <InstallNow info={info} t={t} />}
      {mac.canInstall && !installing && <p className="aq-vpk-or">{t("video.pkg.dlOr")}</p>}
      {/* telepítés közben a kézi út nem választható, ezért nem is látszik */}
      <ol className="aq-vpk-steps" hidden={installing}>
        {!mac.manager && (
          <li>
            <span>
              {t("video.pkg.mgr", { source: info.source })}
              <small>{t(intel ? "video.pkg.mgrPorts" : "video.pkg.mgrHint")}</small>
            </span>
            <button type="button" className="aq-btn aq-btn-primary" onClick={() => openExternalUrl(mac.managerUrl)} data-testid="btn-vpk-manager">
              <ExternalLink size={13} aria-hidden="true" />
              <span>{t("video.pkg.page", { source: info.source })}</span>
            </button>
          </li>
        )}
        {mac.command && (
          <>
            <li>
              <span>
                {t("video.pkg.run")}
                <code className="aq-vpk-cmd" dir="ltr">{mac.command}</code>
              </span>
              <CopyButton text={mac.command} t={t} />
            </li>
            <li>
              <span>
                {t("video.pkg.find")}
                <small>{t("video.pkg.findHint")}</small>
              </span>
              <SearchButton t={t} />
            </li>
          </>
        )}
      </ol>
      {mac.other && !installing && (
        <p className="aq-vpk-help">
          {t("video.pkg.alt")}{" "}
          <button type="button" className="aq-vpk-link" onClick={() => openExternalUrl(mac.other!.pageUrl)} data-testid="btn-vpk-alt">
            <bdi>{mac.other.source}</bdi>
          </button>
        </p>
      )}
      {!installing && (
        <div className="aq-vpk-actions">
          <button type="button" className="aq-btn" onClick={postpone} data-testid="btn-vpk-later">{t("upd.later")}</button>
          {resume && (
            <button type="button" className="aq-btn aq-btn-primary" disabled>
              {t("video.pkg.resume")}
            </button>
          )}
        </div>
      )}
    </>
  );
}

export function MacResult({ info, ok, t }: { info: VideoPackageInfo; ok: boolean; t: T }) {
  const { resume, close } = useVideoPackageStore();
  return (
    <>
      <div className="aq-vpk-result" data-ok={ok} role={ok ? "status" : "alert"} data-testid="vpk-result" data-result={ok ? "ok" : "not_found"}>
        {ok ? <Check size={19} aria-hidden="true" /> : <TriangleAlert size={19} aria-hidden="true" />}
        <div>
          <strong>{t(ok ? "video.pkg.ok" : "video.pkg.none")}</strong>
          <span>{ok ? macFound(info, t) : t("video.pkg.noneHint")}</span>
        </div>
      </div>
      <div className="aq-vpk-actions">
        <Dialog.Close className="aq-btn">{t("common.close")}</Dialog.Close>
        {ok ? resume && (
          <button type="button" className="aq-btn aq-btn-primary" onClick={() => { close(); resume(); }} data-testid="btn-vpk-resume">
            {t("video.pkg.resume")}
          </button>
        ) : <SearchButton primary t={t} />}
      </div>
    </>
  );
}
