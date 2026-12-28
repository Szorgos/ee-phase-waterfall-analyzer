import { useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Check, Copy, Download, RefreshCw, Send, X } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { reportErrorText } from "@/utils/engineTexts";
import { useSystemStore } from "@/store/systemStore";

const SYMPTOMS = [
  "noSound",
  "crackle",
  "buttonNoEffect",
  "freeze",
  "badSound",
  "other",
] as const;

/**
 * Hibajelentés és motor-napló dialógus (F-082).
 * Adatvédelmi garancia: `error_report_send` KIZÁRÓLAG a „Küldés” gomb megnyomásakor megy ki.
 */
export function ErrorReportDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const er = useSystemStore((s) => s.errorReport);
  const setDraft = useSystemStore((s) => s.setErrorReportDraft);
  const requestPreview = useSystemStore((s) => s.requestErrorReportPreview);
  const sendNow = useSystemStore((s) => s.sendErrorReportNow);
  const saveNow = useSystemStore((s) => s.saveErrorReportNow);

  const [copiedId, setCopiedId] = useState(false);
  const [copiedLog, setCopiedLog] = useState(false);

  const open = activeModal === "errorReport";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const title =
    er.mode === "log"
      ? t("er.logTitle")
      : er.mode === "previewOnly"
        ? t("er.previewTitle")
        : t("er.modalTitle");

  const copyText = (txt: string, which: "id" | "log") => {
    navigator.clipboard?.writeText(txt).then(() => {
      if (which === "id") {
        setCopiedId(true);
        window.setTimeout(() => setCopiedId(false), 2000);
      } else {
        setCopiedLog(true);
        window.setTimeout(() => setCopiedLog(false), 2000);
      }
    }).catch(() => {});
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide"
          data-testid="dialog-error-report"
        >
          <div className="flex items-center justify-between gap-2 mb-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{title}</Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          {er.mode === "log" ? (
            <div className="flex flex-col gap-3">
              <div className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
                <span>{t("er.logHint")}</span>
                <div className="flex items-center gap-2">
                  <span className="font-mono text-[11px]">{t("er.logLines", { lines: er.logLines })}</span>
                  <ReasonButton
                    className="aq-btn h-[26px] text-[11px]"
                    reason={!er.logText ? t("why.noLog") : null}
                    onClick={() => copyText(er.logText, "log")}
                  >
                    {copiedLog ? <Check size={12} aria-hidden="true" /> : <Copy size={12} aria-hidden="true" />}
                    <span>{copiedLog ? t("er.copied") : t("er.copyLog")}</span>
                  </ReasonButton>
                </div>
              </div>
              <pre className="m-0 p-3 rounded-sm border border-border bg-surface-0 font-mono text-[11px] text-ink max-h-[380px] overflow-auto whitespace-pre-wrap break-all">
                {er.loading ? t("er.logLoading") : er.logText || t("er.logEmpty")}
              </pre>
              <div className="flex justify-end">
                <Dialog.Close className="aq-btn">{t("np.close")}</Dialog.Close>
              </div>
            </div>
          ) : (
            <div className="flex flex-col gap-3">
              {er.mode === "previous" && (
                <p className="m-0 text-[12px] text-ink-muted">{t("er.prevIntro")}</p>
              )}

              {er.mode !== "previewOnly" && (
                <>
                  <div className="flex flex-col gap-1.5">
                    <span className="text-[12px] font-medium text-ink">{t("er.pickSymptom")}</span>
                    <div className="flex flex-wrap gap-1.5">
                      {SYMPTOMS.map((sym) => {
                        const active = er.symptom === sym;
                        return (
                          <button
                            key={sym}
                            type="button"
                            className={`aq-btn aq-er-symptom h-[28px] text-[12px] ${active ? "aq-btn-active" : ""}`}
                            aria-pressed={active}
                            data-testid={`btn-er-sym-${sym}`}
                            onClick={() => setDraft({ symptom: active ? "" : sym })}
                          >
                            {t(`er.sym_${sym}`)}
                          </button>
                        );
                      })}
                    </div>
                  </div>

                  <label className="flex flex-col gap-1 text-[12px]">
                    <span className="text-ink-muted">{t("er.noteLabel")}</span>
                    <textarea
                      className="aq-text-input h-20 py-2 resize-y w-full font-sans"
                      maxLength={400}
                      value={er.note}
                      onChange={(e) => setDraft({ note: e.target.value.slice(0, 400) })}
                      placeholder={t("er.notePh")}
                    />
                  </label>
                </>
              )}

              {/* Előnézet */}
              <div className="flex flex-col gap-1.5">
                <div className="flex items-center justify-between gap-2 text-[12px]">
                  <span className="font-medium text-ink">{t("er.previewTitle")}</span>
                  <div className="flex items-center gap-2">
                    <span className="font-mono text-[11px] text-ink-subtle">
                      {t("er.previewBytes", { bytes: er.bytes })}
                    </span>
                    <button
                      type="button"
                      className="aq-btn h-[26px] text-[11px]"
                      disabled={er.loading}
                      onClick={requestPreview}
                      data-testid="btn-er-refresh-preview"
                    >
                      <RefreshCw size={12} aria-hidden="true" />
                      <span>{t("er.previewRefresh")}</span>
                    </button>
                  </div>
                </div>
                <pre className="m-0 p-2.5 rounded-sm border border-border bg-surface-0 font-mono text-[11px] text-ink max-h-[200px] overflow-auto whitespace-pre-wrap break-all">
                  {er.loading && !er.preview ? t("er.previewLoading") : er.preview || "—"}
                </pre>
              </div>

              {!er.configured && er.mode !== "previewOnly" && (
                <div className="text-[12px] text-warn">{t("er.notConfigured")}</div>
              )}

              {er.mode !== "previewOnly" && (
                <p className="m-0 text-[11px] text-ink-subtle">{t("er.oneTimeHint")}</p>
              )}

              {er.feedback && (
                <div
                  className={`flex items-center justify-between gap-2 px-3 py-2 rounded-sm border text-[12px] ${
                    er.feedback.ok
                      ? "border-ok/60 bg-ok/15 text-ink"
                      : "border-danger/60 bg-danger/15 text-ink"
                  }`}
                >
                  <span>
                    {er.feedback.ok && er.feedback.id
                      ? t("er.sentOk", { id: er.feedback.id })
                      : er.feedback.ok
                        ? t("er.savedOk", { file: er.feedback.text })
                        : reportErrorText(lang, er.feedback.text)}
                  </span>
                  {er.feedback.id && (
                    <button
                      type="button"
                      className="aq-btn h-[26px] text-[11px] shrink-0"
                      onClick={() => copyText(`AQ-${er.feedback?.id}`, "id")}
                    >
                      {copiedId ? <Check size={12} aria-hidden="true" /> : <Copy size={12} aria-hidden="true" />}
                      <span>{copiedId ? t("er.copied") : t("er.copyId")}</span>
                    </button>
                  )}
                </div>
              )}

              <div className="flex flex-wrap items-center justify-end gap-2 aq-actions pt-2 border-t border-border">
                <Dialog.Close className="aq-btn">{t("er.cancelBtn")}</Dialog.Close>
                {er.mode !== "previewOnly" && (
                  <>
                    <button
                      type="button"
                      className="aq-btn"
                      disabled={er.loading}
                      onClick={saveNow}
                      data-testid="btn-er-save"
                    >
                      <Download size={13} aria-hidden="true" />
                      <span>{t("er.saveBtn")}</span>
                    </button>
                    <ReasonButton
                      className="aq-btn aq-btn-primary"
                      reason={er.loading ? t("why.busy") : !er.configured ? t("why.reportNotConfigured") : null}
                      onClick={sendNow}
                      data-testid="btn-er-send"
                    >
                      <Send size={13} aria-hidden="true" />
                      <span>{er.loading ? t("er.sending") : t("er.sendBtn")}</span>
                    </ReasonButton>
                  </>
                )}
              </div>
            </div>
          )}
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
