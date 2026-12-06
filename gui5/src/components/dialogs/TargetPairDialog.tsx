import { useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Radio, RefreshCw, Trash2, X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { changeTargetAndReconnect } from "@/ws/session";

/**
 * Távoli gép párosítása és mentett célgépek kezelése (F-007, F-070).
 */
export function TargetPairDialog() {
  const lang = useAppStore((s) => s.lang);
  const targets = useAppStore((s) => s.targets);
  const activeTargetId = useAppStore((s) => s.activeTargetId);

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const discovered = useSystemStore((s) => s.discoveredEngines);
  const feedback = useSystemStore((s) => s.targetPairFeedback);
  const requestDiscover = useSystemStore((s) => s.requestDiscover);
  const pairTarget = useSystemStore((s) => s.pairTarget);
  const forgetTarget = useSystemStore((s) => s.forgetTarget);

  const [host, setHost] = useState("");
  const [port, setPort] = useState("47810");
  const [code, setCode] = useState("");
  const [name, setName] = useState("");
  const [validationErr, setValidationErr] = useState<string | null>(null);

  const open = activeModal === "targetPair";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const handleSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    const h = host.trim();
    const c = code.trim();
    const p = Number.parseInt(port, 10) || 47810;
    if (!h || !/^\d{6}$/.test(c)) {
      setValidationErr(t("target.errEnterHostCode"));
      return;
    }
    setValidationErr(null);
    pairTarget(h, p, c, name.trim() || undefined);
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide"
          data-testid="dialog-target-pair"
        >
          <div className="flex items-center justify-between gap-2 mb-3">
            <div className="flex items-center gap-2">
              <Radio size={16} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("target.modalTitle")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <div className="flex flex-col gap-4">
            {/* Felfedezett helyi motorok */}
            <div className="flex flex-col gap-1.5">
              <div className="flex items-center justify-between gap-2">
                <span className="text-[12px] font-semibold text-ink">
                  {t("target.discoveredEngines")}
                </span>
                <button
                  type="button"
                  className="aq-btn h-[26px] text-[11px]"
                  onClick={requestDiscover}
                >
                  <RefreshCw size={12} aria-hidden="true" />
                  <span>{t("upd.checkNow")}</span>
                </button>
              </div>
              {discovered.length === 0 ? (
                <div className="text-[12px] text-ink-muted">{t("target.noEngines")}</div>
              ) : (
                <div className="rounded-sm border border-border bg-surface-0 overflow-hidden">
                  {discovered.map((eng, idx) => {
                    const addr = eng.host || eng.addrs?.[0] || "";
                    return (
                      <div
                        key={`${eng.name}-${idx}`}
                        className="flex items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 text-[12px]"
                      >
                        <div className="min-w-0">
                          <div className="font-medium text-ink truncate">{eng.name}</div>
                          <div className="font-mono text-[11px] text-ink-muted">
                            {addr}:{eng.port ?? 47810}
                          </div>
                        </div>
                        <button
                          type="button"
                          className="aq-btn h-[26px] text-[11px]"
                          onClick={() => {
                            setHost(addr);
                            setPort(String(eng.port ?? 47810));
                            setName(eng.name);
                          }}
                        >
                          {t("target.select")}
                        </button>
                      </div>
                    );
                  })}
                </div>
              )}
            </div>

            {/* Mentett célgépek */}
            {targets.length > 0 && (
              <div className="flex flex-col gap-1.5">
                <span className="text-[12px] font-semibold text-ink">{t("ui5.targetLabel")}</span>
                <div className="rounded-sm border border-border bg-surface-0 overflow-hidden">
                  {targets.map((tgt) => (
                    <div
                      key={tgt.id}
                      className="flex items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 text-[12px]"
                    >
                      <div className="min-w-0">
                        <div className="font-medium text-ink truncate">{tgt.name || tgt.id}</div>
                        <div className="font-mono text-[11px] text-ink-muted">
                          {tgt.host}:{tgt.port ?? 47810}
                        </div>
                      </div>
                      <div className="flex items-center gap-1.5">
                        <button
                          type="button"
                          className={`aq-btn h-[26px] text-[11px] ${
                            activeTargetId === tgt.id ? "aq-btn-active" : ""
                          }`}
                          onClick={() => {
                            changeTargetAndReconnect(tgt.id);
                            closeModal();
                          }}
                        >
                          {t("target.select")}
                        </button>
                        <button
                          type="button"
                          className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                          onClick={() => forgetTarget(tgt.id)}
                          title={t("target.btnForget")}
                        >
                          <Trash2 size={12} aria-hidden="true" />
                          <span>{t("target.forget")}</span>
                        </button>
                      </div>
                    </div>
                  ))}
                </div>
              </div>
            )}

            {/* Kézi párosítás */}
            <form
              className="flex flex-col gap-2.5 pt-2 border-t border-border"
              onSubmit={handleSubmit}
            >
              <span className="text-[12px] font-semibold text-ink">{t("target.manualConnect")}</span>
              <p className="m-0 text-[11px] text-ink-muted">{t("target.pairHint")}</p>

              <div className="grid grid-cols-1 sm:grid-cols-[1fr_100px] gap-2">
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("target.hostLabel")}</span>
                  <input
                    type="text"
                    className="aq-text-input w-full font-mono"
                    value={host}
                    onChange={(e) => setHost(e.target.value)}
                    placeholder="192.168.1.50"
                  />
                </label>
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("target.portLabel")}</span>
                  <input
                    type="number"
                    className="aq-num-input w-full"
                    value={port}
                    onChange={(e) => setPort(e.target.value)}
                  />
                </label>
              </div>

              <div className="grid grid-cols-1 sm:grid-cols-2 gap-2">
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("target.codeLabel")}</span>
                  <input
                    type="text"
                    inputMode="numeric"
                    maxLength={6}
                    className="aq-text-input w-full font-mono tracking-widest"
                    value={code}
                    onChange={(e) => setCode(e.target.value.replace(/\D/g, "").slice(0, 6))}
                    placeholder="123456"
                  />
                </label>
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("target.nameLabel")}</span>
                  <input
                    type="text"
                    className="aq-text-input w-full"
                    value={name}
                    onChange={(e) => setName(e.target.value)}
                  />
                </label>
              </div>

              {validationErr && <div className="text-[12px] text-danger">{validationErr}</div>}
              {feedback && !feedback.ok && (
                <div className="text-[12px] text-danger">
                  {t("target.pairingFailed", { reason: feedback.error || "?" })}
                </div>
              )}

              <div className="flex justify-end gap-2 pt-2">
                <Dialog.Close className="aq-btn">{t("lib.cancel")}</Dialog.Close>
                <button
                  type="submit"
                  className="aq-btn aq-btn-primary"
                  data-testid="btn-target-pair-submit"
                >
                  {t("target.btnPair")}
                </button>
              </div>
            </form>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
