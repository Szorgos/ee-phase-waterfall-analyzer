import { X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";

/**
 * Globális nem tolakodó visszajelző értesítések (F-018).
 * RTL-barát (inset-inline-end), a lejátszósáv fölött jelenik meg.
 */
export function ToastHost() {
  const lang = useAppStore((s) => s.lang);
  const toasts = useSystemStore((s) => s.toasts);
  const dismissToast = useSystemStore((s) => s.dismissToast);

  if (toasts.length === 0) return null;

  return (
    <div
      className="fixed bottom-[calc(var(--playerbar-h)+12px)] end-4 z-[var(--z-toast)] flex flex-col gap-2 max-w-[380px] pointer-events-none"
      role="status"
      aria-live="polite"
      data-testid="toast-host"
    >
      {toasts.map((toast) => {
        const borderClass =
          toast.kind === "error"
            ? "border-danger"
            : toast.kind === "warn"
              ? "border-warn"
              : toast.kind === "ok"
                ? "border-ok"
                : "border-border-strong";
        return (
          <div
            key={toast.id}
            className={`pointer-events-auto flex items-center justify-between gap-2 px-3 py-2 rounded-md border ${borderClass} bg-surface-2 text-ink text-[12px] shadow-[var(--shadow-pop)]`}
            data-testid={`toast-item-${toast.kind}`}
          >
            <span className="leading-snug break-words flex-1 min-w-0">{toast.text}</span>
            {toast.action && (
              <button
                type="button"
                className="aq-btn aq-btn-primary h-[24px] px-2 text-[11px] shrink-0"
                onClick={() => {
                  toast.action?.onClick();
                  dismissToast(toast.id);
                }}
                data-testid="toast-action-btn"
              >
                {toast.action.label}
              </button>
            )}
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-5 w-5 p-0 shrink-0"
              onClick={() => dismissToast(toast.id)}
              aria-label={translate(lang, "np.close")}
            >
              <X size={12} aria-hidden="true" />
            </button>
          </div>
        );
      })}
    </div>
  );
}
