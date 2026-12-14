import { useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { X } from "lucide-react";
import { canvasToPng, renderChartImage, type ChartImageSpec, type ImageSize, readThemeColors } from "@/components/chart/chartImage";
import { saveBlob } from "@/utils/saveFile";

/** A kép adatai a grafikonról; a többit (téma, méret, megjegyzés) az ablak adja. */
export type ChartImageSource = Omit<ChartImageSpec, "size" | "colors" | "comment" | "date" | "watermark">;

const canCopyImage = () => typeof navigator.clipboard?.write === "function" && typeof ClipboardItem !== "undefined";

export function ChartImageDialog({
  open,
  onOpenChange,
  source,
  fileName,
  allowDbDecade,
  lang,
  t,
  testId,
}: {
  open: boolean;
  onOpenChange: (open: boolean) => void;
  /** A mentés pillanatában kérdezzük le, hogy a friss görbék kerüljenek a képre. */
  source: () => ChartImageSource;
  fileName: string;
  /** Csak dB-skálás frekvenciagrafikonon van „25 dB/dekád” méret. */
  allowDbDecade: boolean;
  lang: string;
  t: (key: string) => string;
  testId: string;
}) {
  const [comment, setComment] = useState("");
  const [withDate, setWithDate] = useState(true);
  const [watermark, setWatermark] = useState(true);
  const [variant, setVariant] = useState<"light" | "dark">("light");
  const [size, setSize] = useState<ImageSize>("wide");
  const [status, setStatus] = useState<string | null>(null);
  const effectiveSize: ImageSize = size === "dbdec" && !allowDbDecade ? "wide" : size;

  const png = () =>
    canvasToPng(
      renderChartImage({
        ...source(),
        size: effectiveSize,
        colors: readThemeColors(variant),
        comment,
        date: withDate ? new Date().toLocaleString(lang) : null,
        watermark,
      })
    );

  const save = async () => {
    setStatus(null);
    try {
      const res = await saveBlob(fileName, await png());
      if (res === "saved") setStatus("chart.image.saved");
      else if (res === "started") setStatus("chart.image.started");
      else if (res === "error") setStatus("chart.image.failed");
    } catch {
      setStatus("chart.image.failed");
    }
  };

  const copy = async () => {
    setStatus(null);
    try {
      // A `ClipboardItem` ígéretet kap, hogy a WebKit a kattintáson belül lássa a másolást
      await navigator.clipboard.write([new ClipboardItem({ "image/png": png() })]);
      setStatus("chart.image.copied");
    } catch {
      setStatus("chart.image.copyFailed");
    }
  };

  const check = (label: string, value: boolean, set: (v: boolean) => void, id: string) => (
    <label className="flex items-center gap-2 cursor-pointer">
      <input
        type="checkbox"
        className="h-3.5 w-3.5 accent-accent"
        checked={value}
        onChange={(e) => set(e.target.checked)}
        data-testid={`${testId}-image-${id}`}
      />
      <span>{t(label)}</span>
    </label>
  );

  const seg = <V extends string>(label: string, value: V, options: ReadonlyArray<[V, string]>, set: (v: V) => void) => (
    <div className="flex flex-wrap items-center gap-2">
      <span className="text-ink-muted w-[56px]">{t(label)}</span>
      <div className="aq-seg" role="group" aria-label={t(label)}>
        {options.map(([v, text]) => (
          <button key={v} type="button" aria-pressed={value === v} onClick={() => set(v)} data-testid={`${testId}-image-${v}`}>
            {text}
          </button>
        ))}
      </div>
    </div>
  );

  return (
    <Dialog.Root open={open} onOpenChange={onOpenChange}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid={`${testId}-image-dialog`}>
          <div className="flex items-center justify-between gap-2 mb-3">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("chart.image.title")}</Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>
          <div className="flex flex-col gap-2.5 text-[12px] text-ink">
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("chart.image.comment")}</span>
              <textarea
                className="w-full px-2 py-1.5 rounded-sm border border-border bg-surface-0 text-ink resize-y"
                rows={3}
                maxLength={600}
                value={comment}
                onChange={(e) => setComment(e.target.value)}
                data-testid={`${testId}-image-comment`}
              />
            </label>
            {seg(
              "chart.image.theme",
              variant,
              [
                ["light", t("chart.image.light")],
                ["dark", t("chart.image.dark")],
              ],
              setVariant
            )}
            {seg<ImageSize>(
              "chart.image.size",
              effectiveSize,
              [
                ["wide", "1600×900"],
                ["classic", "1200×900"],
                ...(allowDbDecade ? ([["dbdec", t("chart.image.dbDecade")]] as Array<[ImageSize, string]>) : []),
              ],
              setSize
            )}
            {check("chart.image.date", withDate, setWithDate, "date")}
            {check("chart.image.watermark", watermark, setWatermark, "watermark")}
          </div>
          <div className="mt-2 min-h-[18px] text-[11px] text-ink-muted" role="status" data-testid={`${testId}-image-status`}>
            {status ? t(status) : ""}
          </div>
          <div className="flex justify-end gap-2">
            {canCopyImage() && (
              <button type="button" className="aq-btn h-[30px] px-3 text-[12px]" onClick={copy} data-testid={`${testId}-image-copy`}>
                {t("chart.image.copy")}
              </button>
            )}
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[30px] px-3 text-[12px]"
              onClick={save}
              data-testid={`${testId}-image-save`}
            >
              {t("chart.image.save")}
            </button>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
