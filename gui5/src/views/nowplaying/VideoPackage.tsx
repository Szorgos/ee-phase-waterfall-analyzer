import { Dialog } from "@base-ui/react/dialog";
import { Check, Download, ExternalLink, FolderOpen, Loader2, TriangleAlert, X } from "lucide-react";
import { useEffect } from "react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { openExternalUrl } from "@/ws/nativeBridge";
import { MacResult, MacSteps } from "@/views/nowplaying/VideoPackageMac";
import { canDownloadVideoPackage, type VideoPackageInfo, type VideoPackageResult } from "@/ws/videoPackage";
import { CopyButton, type T } from "@/views/nowplaying/VideoPackageCopy";
import "@/styles/views/video-package.css";

function useT(): T {
  const lang = useAppStore((s) => s.lang);
  return (key, vars) => translate(lang, key, vars);
}

const BAD_KEYS: Partial<Record<VideoPackageResult, string>> = {
  offline: "video.pkg.offline",
  wrong: "video.pkg.wrong",
  truncated: "video.pkg.truncated",
  unreadable: "video.pkg.unreadable",
  write_failed: "video.pkg.writeFailed",
  load_failed: "video.pkg.loadFailed",
};

function FileName({ info, t }: { info: VideoPackageInfo; t: T }) {
  return (
    <dd className="aq-vpk-file">
      <code dir="ltr">{info.file}</code>
      <CopyButton text={info.file} t={t} />
    </dd>
  );
}

/** Letöltés vagy a letöltött fájl ellenőrzése megy (a kézzel választott fájlé nem ez). */
const useDownloadBusy = () => useVideoPackageStore((s) => s.busy === "download" || (s.busy === "check" && !s.picked));

/** „Letöltés most”: a gomb, letöltés közben a haladás és a megszakítás, utána az ellenőrzés. */
function DownloadNow({ info, t }: { info: VideoPackageInfo; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const { busy, got, download, stop } = useVideoPackageStore();
  const running = busy === "download";
  const checking = useDownloadBusy() && !running;
  const mb = (n: number) => Math.round(n / 1e6).toLocaleString(lang);
  const share = info.bytes > 0 ? Math.min(1, got / info.bytes) : 0;
  const amount = t("video.pkg.dlProgress", { got: mb(got), total: mb(info.bytes) });
  return (
    <div className="aq-vpk-dl" data-running={running} data-testid="vpk-dl">
      <span>
        {t(running ? "video.pkg.dlRunning" : checking ? "video.pkg.checking" : "video.pkg.dlTitle")}
        <small role={checking ? "status" : undefined}>{running ? amount : t(checking ? "video.pkg.checkHint" : "video.pkg.dlHint")}</small>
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
          <span>{t("video.pkg.dlNow")}</span>
        </button>
      )}
      {running && (
        <div className="aq-vpk-bar" role="progressbar" aria-label={t("video.pkg.dlRunning")} aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(share * 100)} aria-valuetext={amount}>
          <i style={{ inlineSize: `${share * 100}%` }} />
        </div>
      )}
    </div>
  );
}

function Steps({ info, t }: { info: VideoPackageInfo; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const busy = useVideoPackageStore((s) => s.busy);
  const pick = useVideoPackageStore((s) => s.pick);
  const resume = useVideoPackageStore((s) => s.resume);
  const direct = canDownloadVideoPackage();
  const downloading = useDownloadBusy();
  const rows = [
    ["version", info.version],
    ["size", info.bytes > 0 ? `${Math.round(info.bytes / 1e6).toLocaleString(lang)} MB` : ""],
    ["license", info.license],
  ].filter(([, v]) => v);
  return (
    <>
      <Dialog.Description className="aq-vpk-text">
        <strong>{t("video.pkg.notOurs")}</strong> {t("video.pkg.intro")}
      </Dialog.Description>
      {info.state === "damaged" && (
        <p className="aq-vpk-result" data-ok="false" role="status" data-testid="vpk-damaged">
          <TriangleAlert size={19} aria-hidden="true" />
          <span>{t("video.pkg.damaged")}</span>
        </p>
      )}
      <dl className="aq-vpk-facts">
        <dt>{t("video.pkg.source")}</dt>
        <dd>
          {t("video.pkg.sourceName")}
          <code dir="ltr">{info.source}</code>
        </dd>
        <dt>{t("video.pkg.file")}</dt>
        <FileName info={info} t={t} />
        {rows.map(([k, v]) => [<dt key={k}>{t(`video.pkg.${k}`)}</dt>, <dd key={`${k}-v`}>{v}</dd>])}
      </dl>
      {direct && <DownloadNow info={info} t={t} />}
      {direct && !downloading && <p className="aq-vpk-or">{t("video.pkg.dlOr")}</p>}
      {/* letöltés közben a kézi út nem választható, ezért nem is látszik */}
      <ol className="aq-vpk-steps" hidden={downloading}>
        <li>
          <span>
            {t("video.pkg.step1")}
            <small>{t("video.pkg.step1Hint")}</small>
          </span>
          <button type="button" className={direct ? "aq-btn" : "aq-btn aq-btn-primary"} onClick={() => openExternalUrl(info.pageUrl)} data-testid="btn-vpk-page">
            <ExternalLink size={13} aria-hidden="true" />
            <span>{t("video.pkg.openPage")}</span>
          </button>
        </li>
        <li>
          <span>
            {t("video.pkg.step2")}
            <small role="status" data-testid="vpk-step2-hint">{t(busy === "check" ? "video.pkg.checkHint" : "video.pkg.step2Hint")}</small>
          </span>
          <button type="button" className="aq-btn" disabled={busy !== null} onClick={() => void pick()} data-testid="btn-vpk-pick">
            {busy === "check" ? <Loader2 size={13} className="animate-spin" aria-hidden="true" /> : <FolderOpen size={13} aria-hidden="true" />}
            <span>{t(busy === "check" ? "video.pkg.checking" : "video.pkg.pick")}</span>
          </button>
        </li>
      </ol>
      {info.helpUrl && !downloading && (
        <p className="aq-vpk-help">
          {t("video.pkg.notFound")}{" "}
          <button type="button" className="aq-vpk-link" onClick={() => openExternalUrl(info.helpUrl)} data-testid="btn-vpk-help">
            <bdi dir="ltr">{info.helpUrl.replace(/^https?:\/\/|\/$/g, "")}</bdi>
          </button>
        </p>
      )}
      <div className="aq-vpk-actions">
        <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
        {resume && (
          <button type="button" className="aq-btn aq-btn-primary" disabled>
            {t("video.pkg.resume")}
          </button>
        )}
      </div>
    </>
  );
}

function Result({ info, result, t }: { info: VideoPackageInfo; result: VideoPackageResult; t: T }) {
  const { picked, busy, pick, resume, close, download } = useVideoPackageStore();
  const ok = result === "ok";
  // letöltés után nincs kiválasztott fájl: ott az újrapróbálás a fő gomb
  const again = !picked && canDownloadVideoPackage();
  return (
    <>
      <div className="aq-vpk-result" data-ok={ok} role={ok ? "status" : "alert"} data-testid="vpk-result" data-result={result}>
        {ok ? <Check size={19} aria-hidden="true" /> : <TriangleAlert size={19} aria-hidden="true" />}
        <div>
          <strong>{t(result === "ok" || result === "cancelled" ? "video.pkg.ok" : BAD_KEYS[result] ?? "video.pkg.unreadable")}</strong>
          {ok && <span>{t("video.pkg.okText", { version: info.version })}</span>}
          {picked && (result === "wrong" || result === "truncated") && (
            <>
              <small>
                {t("video.pkg.chosen")} <code dir="ltr">{picked}</code>
              </small>
              <small>
                {t("video.pkg.expected")} <code dir="ltr">{info.file}</code>
              </small>
            </>
          )}
        </div>
      </div>
      <div className="aq-vpk-actions">
        {ok ? (
          <>
            <Dialog.Close className="aq-btn">{t("common.close")}</Dialog.Close>
            {resume && (
              <button type="button" className="aq-btn aq-btn-primary" onClick={() => { close(); resume(); }} data-testid="btn-vpk-resume">
                {t("video.pkg.resume")}
              </button>
            )}
          </>
        ) : (
          <>
            <button type="button" className="aq-btn" onClick={() => openExternalUrl(info.pageUrl)} data-testid="btn-vpk-page">
              {t("video.pkg.openPage")}
            </button>
            <button type="button" className={again ? "aq-btn" : "aq-btn aq-btn-primary"} disabled={busy !== null} onClick={() => void pick()} data-testid="btn-vpk-other">
              {t(again ? "video.pkg.pick" : "video.pkg.other")}
            </button>
            {again && (
              <button type="button" className="aq-btn aq-btn-primary" disabled={busy !== null} onClick={() => void download()} data-testid="btn-vpk-again">
                {t("chart.retry")}
              </button>
            )}
          </>
        )}
      </div>
    </>
  );
}

/** Az ablak; egy példányban, az App-ban. */
export function VideoPackageDialog() {
  const t = useT();
  const { info, open, result, close, refresh, busy, stop } = useVideoPackageStore();
  useEffect(() => void refresh(), [refresh]);
  if (!info) return null;
  return (
    <Dialog.Root
      open={open}
      onOpenChange={(o, e) => {
        if (o) return;
        // egy véletlen Esc vagy mellékattintás ne dobja el a félig kész letöltést; a bezáró gombok igen
        if (busy === "download" && e.reason !== "close-press") return e.cancel();
        stop();
        close();
      }}
    >
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup aq-vpk" data-testid="dialog-video-package">
          <header>
            <div className="aq-vpk-title">
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("video.pkg.title")}</Dialog.Title>
              {info.mac && <span className="aq-sub-exp-badge" data-testid="vpk-experimental">{t("rmic.experimental")}</span>}
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </header>
          {info.mac ? (
            result === "ok" || result === "not_found" ? <MacResult info={info} ok={result === "ok"} t={t} /> : <MacSteps info={info} mac={info.mac} result={result} t={t} />
          ) : result ? <Result info={info} result={result} t={t} /> : <Steps info={info} t={t} />}
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}

/** Hiányzó lejátszókönyvtár: ahol a csomag beszerezhető, a rövid mondat és a gomb, különben az eddigi szöveg. */
export function VideoPackageNeed({ fallback, resume }: { fallback: string; resume?: () => void }) {
  const t = useT();
  const info = useVideoPackageStore((s) => s.info);
  const show = useVideoPackageStore((s) => s.show);
  if (!info) return <p className="m-0">{fallback}</p>;
  return (
    <>
      <p className="m-0">{t("video.pkg.need")}</p>
      <button type="button" className="aq-btn aq-btn-primary" onClick={() => show(resume)} data-testid="btn-vpk-get">
        {t("video.pkg.get")}
      </button>
    </>
  );
}
