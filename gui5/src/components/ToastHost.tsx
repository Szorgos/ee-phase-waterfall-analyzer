import { CheckCircle2, Info, TriangleAlert, X, XCircle } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";

/**
 * Globális nem tolakodó visszajelző értesítések (F-018).
 * 2.0 (DESIGN.md 2. pont és 7. táblázat): alul középen, a lejátszósáv fölött, tömör pirula (`--toast-bg`,
 * `--toast-ink`, ikon `--toast-icon`), áttűnés + `--toast-rise`. A fajtát az ikon alakja is mutatja (R15);
 * a kritikus hiba nem csak toastban jelenik meg (R16, változatlan).
 */
export function ToastHost() {
  const lang = useAppStore((s) => s.lang);
  const toasts = useSystemStore((s) => s.toasts);
  const dismissToast = useSystemStore((s) => s.dismissToast);

  if (toasts.length === 0) return null;

  return (
    <div className="aq-toast-host" role="status" aria-live="polite" data-testid="toast-host">
      {toasts.map((toast) => {
        const Icon =
          toast.kind === "error"
            ? XCircle
            : toast.kind === "warn"
              ? TriangleAlert
              : toast.kind === "ok"
                ? CheckCircle2
                : Info;
        return (
          <div key={toast.id} className="aq-toast" data-kind={toast.kind} data-testid={`toast-item-${toast.kind}`}>
            <Icon size={16} className="aq-toast-icon shrink-0" aria-hidden="true" />
            <span className="leading-snug break-words flex-1 min-w-0">{toast.text}</span>
            {toast.action && (
              <button
                type="button"
                className="aq-btn aq-btn-primary h-[26px] px-2.5 text-[11px] shrink-0"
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
              className="aq-toast-close shrink-0"
              onClick={() => dismissToast(toast.id)}
              aria-label={translate(lang, "np.close")}
            >
              <X size={13} aria-hidden="true" />
            </button>
          </div>
        );
      })}
    </div>
  );
}
