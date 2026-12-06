import { useMemo } from "react";
import qrcode from "@qrcode";

export interface QrCodeSvgProps {
  value: string;
  size?: number;
  label: string;
}

/**
 * 100%-ban offline, tiszta React SVG QR-kód generátor a repóban lévő MIT-licencű
 * `third_party/qrcode-generator` könyvtárral (nulla CDN, nulla innerHTML).
 */
export function QrCodeSvg({ value, size = 180, label }: QrCodeSvgProps) {
  const qrData = useMemo(() => {
    if (!value) return null;
    try {
      const q = qrcode(0, "M");
      q.addData(value);
      q.make();
      const count = q.getModuleCount();
      const margin = 4;
      const total = count + margin * 2;
      let path = "";
      for (let r = 0; r < count; r++) {
        for (let c = 0; c < count; c++) {
          if (q.isDark(r, c)) {
            path += `M${c + margin},${r + margin}h1v1h-1z`;
          }
        }
      }
      return { total, path };
    } catch {
      return null;
    }
  }, [value]);

  if (!qrData) return null;

  return (
    <svg
      width={size}
      height={size}
      viewBox={`0 0 ${qrData.total} ${qrData.total}`}
      role="img"
      aria-label={label}
      className="rounded-sm border border-border bg-white shrink-0"
      shapeRendering="crispEdges"
    >
      <rect width={qrData.total} height={qrData.total} fill="#ffffff" />
      <path d={qrData.path} fill="#111111" />
    </svg>
  );
}
