import { Check, Copy } from "lucide-react";
import { useState } from "react";

export type T = (key: string, vars?: Record<string, string | number>) => string;

/** Másolás gomb; ha a vágólap nem megy, nem állítja, hogy sikerült. */
export function CopyButton({ text, t }: { text: string; t: T }) {
  const [copied, setCopied] = useState(false);
  return (
    <button
      type="button"
      className="aq-btn"
      onClick={() => void navigator.clipboard?.writeText(text).then(() => setCopied(true), () => setCopied(false))}
      data-testid="btn-vpk-copy"
    >
      {copied ? <Check size={13} aria-hidden="true" /> : <Copy size={13} aria-hidden="true" />}
      <span role="status">{t(copied ? "upd.copied" : "upd.copy")}</span>
    </button>
  );
}
