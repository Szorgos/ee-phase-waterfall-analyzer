import { useRef, type DragEvent } from "react";
import { AlertTriangle, Upload, X } from "lucide-react";
import { ParamGroup } from "@/components/ParamControls";
import type { OwnChannel, OwnCurveFile, OwnFileError } from "@/dsp/ownMeasurement";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";

const ACCEPT = ".txt,.csv,.xlsx";

/** A fájlhiba igaz, érthető szövege (sorszámmal, ha az elemző adott). */
export function ownFileErrorText(lang: LangCode, e: OwnFileError): string {
  const body = translate(lang, `hpc.fe.${e.code}`);
  const line = e.line !== undefined ? ` ${translate(lang, "hpc.fe.line", { line: e.line })}` : "";
  return `${e.fileName}: ${body}${line}`;
}

export function FileErrorBox({ text, testId }: { text: string; testId: string }) {
  return (
    <div
      role="alert"
      className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink"
      data-testid={testId}
    >
      <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
      <span className="min-w-0 break-words">{text}</span>
    </div>
  );
}

/** Behúzott fájlok kezelője; a böngésző alapműveletét (a fájl megnyitását) mindig letiltja. */
export function fileDropProps(onFiles: (files: File[]) => void) {
  return {
    onDragOver: (e: DragEvent) => {
      e.preventDefault();
    },
    onDrop: (e: DragEvent) => {
      e.preventDefault();
      e.stopPropagation();
      const files = Array.from(e.dataTransfer?.files ?? []);
      if (files.length > 0) onFiles(files);
    },
  };
}

/** Egy görbefájl mezője: tallózás, behúzás, a betöltött fájl neve és eltávolítása. */
export function CurveFileSlot({
  label,
  file,
  emptyText,
  onFiles,
  onClear,
  testId,
}: {
  label: string;
  file: OwnCurveFile | null;
  emptyText: string;
  onFiles: (files: File[]) => void;
  onClear: () => void;
  testId: string;
}) {
  const lang = useAppStore((s) => s.lang);
  const inputRef = useRef<HTMLInputElement | null>(null);
  return (
    <div
      className="flex-1 min-w-[220px] flex flex-col gap-1 px-2.5 py-2 rounded-sm border border-dashed border-border bg-surface-0"
      data-testid={testId}
      {...fileDropProps(onFiles)}
    >
      <span className="text-[12px] text-ink-muted">{label}</span>
      <input
        ref={inputRef}
        type="file"
        accept={ACCEPT}
        multiple
        className="hidden"
        data-testid={`${testId}-input`}
        onChange={(e) => {
          const files = Array.from(e.target.files ?? []);
          e.target.value = ""; // ugyanaz a fájl javítás után újra kiválasztható
          if (files.length > 0) onFiles(files);
        }}
      />
      <div className="flex items-center gap-2 min-w-0">
        <button type="button" className="aq-btn h-[28px] w-[120px] justify-center text-[12px] shrink-0" onClick={() => inputRef.current?.click()}>
          <Upload size={12} aria-hidden="true" />
          <span className="truncate">{translate(lang, "hpc.pickFile")}</span>
        </button>
        <span className="flex-1 min-w-0 truncate text-[11px] text-ink-subtle" title={file?.fileName} data-testid={`${testId}-name`}>
          {file ? `${file.fileName} · ${translate(lang, "hpc.points", { n: file.curve.freq.length })}` : emptyText}
        </span>
        {file && (
          <button
            type="button"
            className="aq-btn aq-btn-ghost shrink-0"
            onClick={onClear}
            aria-label={`${translate(lang, "hpc.removeFile")}: ${label}`}
            data-testid={`${testId}-clear`}
          >
            <X size={12} aria-hidden="true" />
          </button>
        )}
      </div>
    </div>
  );
}

export type OwnFiles = Record<OwnChannel, OwnCurveFile | null>;

/**
 * Rövid, összecsukható útmutató a saját mérési fájlok mentéséhez és a mérőfej kiválasztásához.
 * Nem tartalmaz új külső URL-t: a forrásoldalak linkjeire hivatkozik (C lépés).
 */
export function OwnMeasurementGuide() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);
  return (
    <div data-testid="hpc-own-guide">
      <ParamGroup title={t("hpc.guideTitle")} defaultOpen={false}>
        <ul className="m-0 ps-4 flex flex-col gap-1.5 text-[11px] leading-snug text-ink-muted list-disc">
          <li>{t("hpc.guideSquig")}</li>
          <li>{t("hpc.guideRew")}</li>
          <li>{t("hpc.guideCsv")}</li>
          <li>{t("hpc.guideRig")}</li>
          <li>{t("hpc.guideTargetNote")}</li>
        </ul>
        <p className="m-0 text-[11px] leading-snug text-ink-subtle" data-testid="hpc-own-guide-links-note">
          {t("hpc.guideLinksNote")}
        </p>
      </ParamGroup>
    </div>
  );
}
