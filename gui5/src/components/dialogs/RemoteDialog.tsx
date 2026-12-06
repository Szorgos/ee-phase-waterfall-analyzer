import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Check, Copy, RefreshCw, Shield, Smartphone, Trash2, X } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { QrCodeSvg } from "@/components/QrCodeSvg";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import type { RemoteDeviceInfo } from "@/ws/protocol";

function formatCountdown(sec: number): string {
  const s = Math.max(0, Math.floor(sec));
  const m = Math.floor(s / 60);
  const r = s % 60;
  return `${m}:${r < 10 ? "0" : ""}${r}`;
}

/**
 * Telefonos távirányító dialógus (F-080):
 * - Hálózati elérés, Bluetooth-tartalék
 * - Offline QR SVG (`aqulify://pair?v=1&h=...&p=...&c=...`) + 6 jegyű kód + lejárat + Új kód
 * - Párosított eszközök listája (admin jog, visszavonás ConfirmDialog-gal R12)
 */
export function RemoteDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const remote = useSystemStore((s) => s.remoteState);
  const lastStatus = useSystemStore((s) => s.lastStatus);

  const setRemoteEnabled = useSystemStore((s) => s.setRemoteEnabled);
  const setRemoteBluetooth = useSystemStore((s) => s.setRemoteBluetooth);
  const requestNewRemoteCode = useSystemStore((s) => s.requestNewRemoteCode);
  const setRemoteDeviceAdmin = useSystemStore((s) => s.setRemoteDeviceAdmin);
  const revokeRemoteDevice = useSystemStore((s) => s.revokeRemoteDevice);

  const [revokeTarget, setRevokeTarget] = useState<RemoteDeviceInfo | null>(null);
  const [copiedFw, setCopiedFw] = useState(false);
  const [codeSnapshot, setCodeSnapshot] = useState<{ code: string; at: number }>({
    code: "",
    at: Date.now(),
  });
  const [nowMs, setNowMs] = useState(() => Date.now());

  const open = activeModal === "remote";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (remote?.code && remote.code !== codeSnapshot.code) {
      setCodeSnapshot({ code: remote.code, at: Date.now() });
    }
  }, [remote?.code, codeSnapshot.code]);

  // Lejárati visszaszámláló csak nyitott dialógusnál fut (R5)
  useEffect(() => {
    if (!open || !remote?.code) return;
    setNowMs(Date.now());
    const id = window.setInterval(() => setNowMs(Date.now()), 1000);
    return () => window.clearInterval(id);
  }, [open, remote?.code]);

  const addresses = (remote?.addresses ?? []).slice(0, 4);
  const port = remote?.port ?? 47810;
  const code = remote?.code ?? "";
  const qrUri =
    remote?.enabled && code && addresses.length > 0
      ? `aqulify://pair?v=1&h=${encodeURIComponent(addresses.join(","))}&p=${port}&c=${encodeURIComponent(code)}`
      : "";

  const expiresInSec =
    typeof remote?.codeSeconds === "number"
      ? Math.max(0, remote.codeSeconds - Math.floor((nowMs - codeSnapshot.at) / 1000))
      : null;

  const platform = lastStatus?.platform ?? "";
  const fwCmd =
    platform === "linux"
      ? `sudo ufw allow ${port}/tcp`
      : platform === "windows"
        ? `netsh advfirewall firewall add rule name="Aqulify Remote" dir=in action=allow protocol=TCP localport=${port}`
        : "";

  const devices = remote?.devices ?? [];

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide"
          data-testid="dialog-remote"
        >
          <div className="flex items-center justify-between gap-2 mb-3">
            <div className="flex items-center gap-2">
              <Smartphone size={16} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("remote.title")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <div className="flex flex-col gap-4">
            {/* Fő kapcsoló */}
            <label className="flex items-start gap-2.5 text-[13px] cursor-pointer">
              <input
                type="checkbox"
                className="mt-0.5"
                checked={Boolean(remote?.enabled)}
                onChange={(e) => setRemoteEnabled(e.target.checked)}
                data-testid="chk-remote-enable"
              />
              <div>
                <div className="font-medium text-ink">{t("remote.enable")}</div>
                <div className="text-[11px] text-ink-muted mt-0.5">{t("remote.enableHint")}</div>
              </div>
            </label>

            {/* Bluetooth-tartalék */}
            {remote?.bluetooth !== undefined && (
              <label className="flex items-start gap-2.5 text-[13px] cursor-pointer">
                <input
                  type="checkbox"
                  className="mt-0.5"
                  checked={Boolean(remote.bluetooth.enabled)}
                  disabled={!remote.bluetooth.supported}
                  onChange={(e) => setRemoteBluetooth(e.target.checked)}
                  data-testid="chk-remote-bt"
                />
                <div>
                  <div className="font-medium text-ink">{t("remote.bluetooth")}</div>
                  <div className="text-[11px] text-ink-muted mt-0.5">
                    {remote.bluetooth.supported
                      ? t("remote.bluetoothHint")
                      : t("remote.bluetoothUnavailable")}
                  </div>
                </div>
              </label>
            )}

            {remote?.enabled && remote?.listening === false && (
              <div className="px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink">
                {t("remote.notListening")}
              </div>
            )}

            {remote?.locked && (
              <div className="px-3 py-2 rounded-sm border border-warn/60 bg-warn/15 text-[12px] text-ink">
                {t("remote.locked")}
              </div>
            )}

            {/* QR-kód és párosító kód */}
            {remote?.enabled && (
              <div className="flex flex-col sm:flex-row items-center sm:items-start gap-4 p-3.5 rounded-md border border-border bg-surface-0">
                {qrUri && (
                  <QrCodeSvg value={qrUri} size={164} label={t("remote.title")} />
                )}
                <div className="flex flex-col gap-2 flex-1 min-w-0">
                  <p className="m-0 text-[12px] text-ink-muted">{t("remote.scanHint")}</p>
                  {addresses.length > 0 && (
                    <div className="text-[12px]">
                      <span className="text-ink-muted">{t("remote.address")} </span>
                      <span className="font-mono text-ink">
                        {addresses.map((a) => `${a}:${port}`).join(", ")}
                      </span>
                    </div>
                  )}
                  <div className="flex flex-wrap items-center gap-2 mt-1">
                    <span className="text-[12px] text-ink-muted">{t("remote.code")}</span>
                    <span
                      className="px-2.5 py-1 rounded-sm border border-border-strong bg-surface-2 font-mono text-[16px] font-bold tracking-[0.18em] text-ink tabular-nums"
                      data-testid="remote-pair-code"
                    >
                      {code || "—"}
                    </span>
                    {expiresInSec !== null && (
                      <span className="font-mono text-[11px] text-ink-subtle tabular-nums">
                        {expiresInSec > 0
                          ? t("remote.codeExpires", { time: formatCountdown(expiresInSec) })
                          : t("remote.codeExpired")}
                      </span>
                    )}
                    <button
                      type="button"
                      className="aq-btn h-[28px] text-[11px]"
                      onClick={requestNewRemoteCode}
                      data-testid="btn-remote-new-code"
                    >
                      <RefreshCw size={12} aria-hidden="true" />
                      <span>{t("remote.newCode")}</span>
                    </button>
                  </div>

                  {fwCmd && (
                    <div className="mt-2 pt-2 border-t border-border text-[11px] text-ink-muted flex flex-col gap-1">
                      <span>{t("remote.firewallHint", { port })}</span>
                      <div className="flex items-center gap-1.5">
                        <code className="font-mono text-[11px] bg-surface-1 px-2 py-0.5 rounded-sm border border-border truncate flex-1">
                          {fwCmd}
                        </code>
                        <button
                          type="button"
                          className="aq-btn h-[24px] text-[10px] shrink-0"
                          onClick={() => {
                            navigator.clipboard?.writeText(fwCmd).then(() => {
                              setCopiedFw(true);
                              window.setTimeout(() => setCopiedFw(false), 2000);
                            }).catch(() => {});
                          }}
                        >
                          {copiedFw ? <Check size={11} /> : <Copy size={11} />}
                          <span>{copiedFw ? t("er.copied") : t("remote.firewallCopy")}</span>
                        </button>
                      </div>
                    </div>
                  )}
                </div>
              </div>
            )}

            {/* Párosított eszközök */}
            <div className="flex flex-col gap-2">
              <h3 className="m-0 text-[13px] font-semibold text-ink">{t("remote.devices")}</h3>
              {devices.length === 0 ? (
                <div className="text-[12px] text-ink-muted py-2">{t("remote.noDevices")}</div>
              ) : (
                <div className="rounded-md border border-border bg-surface-0 overflow-hidden">
                  {devices.map((dev) => (
                    <div
                      key={dev.id}
                      className="flex flex-wrap items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 text-[12px]"
                    >
                      <div className="min-w-0 flex-1">
                        <div className="flex items-center gap-2">
                          <span className="font-medium text-ink truncate">{dev.name}</span>
                          {dev.online && (
                            <span className="px-1.5 py-0.5 rounded-sm bg-ok/15 border border-ok/50 font-mono text-[10px] text-ink">
                              {t("remote.online")}
                            </span>
                          )}
                          {dev.ver && (
                            <span className="font-mono text-[10px] text-ink-subtle">
                              {t("remote.deviceVersion", { ver: dev.ver })}
                            </span>
                          )}
                        </div>
                        {typeof dev.last === "number" && dev.last > 0 && !dev.online && (
                          <div className="text-[11px] text-ink-muted">
                            {t("remote.lastSeen", {
                              when: new Date(dev.last * 1000).toLocaleString(),
                            })}
                          </div>
                        )}
                      </div>

                      <div className="flex items-center gap-2 shrink-0">
                        <label
                          className="flex items-center gap-1.5 text-[11px] text-ink-muted cursor-pointer"
                          title={t("remote.adminHint")}
                        >
                          <input
                            type="checkbox"
                            checked={Boolean(dev.admin)}
                            onChange={(e) => setRemoteDeviceAdmin(dev.id, e.target.checked)}
                          />
                          <Shield size={12} aria-hidden="true" />
                          <span>Admin</span>
                        </label>

                        <button
                          type="button"
                          className="aq-btn h-[26px] text-[11px]"
                          onClick={() => setRevokeTarget(dev)}
                          data-testid={`btn-remote-revoke-${dev.id}`}
                        >
                          <Trash2 size={12} aria-hidden="true" />
                          <span>{t("remote.revoke")}</span>
                        </button>
                      </div>
                    </div>
                  ))}
                </div>
              )}
            </div>

            <div className="flex justify-end pt-2 border-t border-border">
              <Dialog.Close className="aq-btn">{t("np.close")}</Dialog.Close>
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>

      {/* R12: Párosított eszköz eltávolításának megerősítése */}
      <ConfirmDialog
        open={revokeTarget !== null}
        onOpenChange={(o) => !o && setRevokeTarget(null)}
        title={t("remote.revoke")}
        description={revokeTarget?.name ?? ""}
        confirmLabel={t("remote.revoke")}
        danger
        onConfirm={() => {
          if (revokeTarget) revokeRemoteDevice(revokeTarget.id);
        }}
      />
    </Dialog.Root>
  );
}
