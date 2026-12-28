import { useEffect, useRef, useState } from "react";

const NUMBER_RE = /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;

/** A számmezőben lévő szöveg értelmezésének eredménye. */
export type NumberDraftResult =
  | { kind: "ok"; value: number }
  | { kind: "out"; value: number; clamped: number }
  | { kind: "invalid" };

/**
 * A számmező nyers szövegét értelmezi a [min, max] tartományhoz viszonyítva.
 * Az üres vagy félkész szövegre ("", "-", "1e") invalid eredményt ad, soha nem 0-t.
 */
export function parseNumberDraft(text: string, min: number, max: number): NumberDraftResult {
  const trimmed = text.trim();
  if (!trimmed || !NUMBER_RE.test(trimmed)) return { kind: "invalid" };
  const raw = Number(trimmed);
  if (!Number.isFinite(raw)) return { kind: "invalid" };
  const value = raw === 0 ? 0 : raw;
  if (value < min) return { kind: "out", value, clamped: min };
  if (value > max) return { kind: "out", value, clamped: max };
  return { kind: "ok", value };
}

export interface NumberFieldProps {
  /** Az aktuális, érvényes külső érték. */
  value: number;
  min: number;
  max: number;
  step?: number;
  /** A külső szám megjelenítési formázása (alapértelmezés: String(value)). */
  format?: (value: number) => string;
  /** Érvényes (vagy blur/Enter esetén tartományra vágott) szám elkötelezése. */
  onChange: (value: number) => void;
  /**
   * A beírt szám kívül esett a tartományon, és a mező a határra vágta (blur vagy Enter). A hívó ezzel tudja kimondani
   * a korlátot, hogy az átírás ne szó nélkül történjen. Az `onChange` után hívódik.
   */
  onLimit?: (typed: number, applied: number) => void;
  /**
   * Szöveges mező, amelyik a tizedesvesszőt és a pontot is érti (a böngésző számmezője csak az egyiket fogadja, a saját
   * nyelve szerint). A ↑ / ↓ itt is a lépéssel állít.
   */
  decimalText?: boolean;
  id?: string;
  className?: string;
  disabled?: boolean;
  "aria-label"?: string;
  "data-testid"?: string;
}

const defaultFormat = (v: number) => String(v);

/**
 * Közös számmező a gui5-höz:
 * - gépelés közben megtartja a félkész, üres vagy tartományon kívüli szöveget (nem ugrik el);
 * - tartományon belüli szám azonnal érvényesül;
 * - tartományon kívüli vagy nem szám érték gépelés közben nem kerül a store-ba, és piros keretet + aria-invalid-et kap;
 * - elhagyáskor (blur) vagy Enterre a számot a [min, max] tartományra vágja, üres/nem szám esetén visszaáll a legutóbbi érvényes értékre;
 * - Esc billentyűre visszaállítja és alkalmazza a fókuszáláskori értéket;
 * - fókusz nélkül a külső változás azonnal megjelenik, fókuszban a gépelt szöveget külső frissítés nem írja felül.
 */
export function NumberField({
  value,
  min,
  max,
  step,
  format = defaultFormat,
  onChange,
  onLimit,
  decimalText = false,
  id,
  className = "aq-num-input",
  disabled,
  "aria-label": ariaLabel,
  "data-testid": dataTestId,
}: NumberFieldProps) {
  const inputRef = useRef<HTMLInputElement | null>(null);
  const [draft, setDraft] = useState<string | null>(null);
  const focusedRef = useRef(false);
  const dirtyRef = useRef(false);
  const focusStartValueRef = useRef<number | null>(null);
  const lastCommittedRef = useRef<number | null>(null);

  // Külső értékváltozás: ha a mező nincs fókuszban és nem a saját frissítésünk jött vissza, töröljük a piszkozatot
  useEffect(() => {
    if (focusedRef.current) return;
    if (lastCommittedRef.current !== null && Object.is(value, lastCommittedRef.current)) {
      lastCommittedRef.current = null;
      return;
    }
    lastCommittedRef.current = null;
    setDraft(null);
    focusStartValueRef.current = null;
    dirtyRef.current = false;
  }, [value]);

  const parse = (raw: string) => parseNumberDraft(decimalText ? raw.replace(",", ".") : raw, min, max);
  const parsed = draft !== null ? parse(draft) : null;
  const invalid = parsed !== null && parsed.kind !== "ok";
  const displayValue = draft !== null ? draft : format(value);

  const commitDraft = (raw: string, keepFocus: boolean) => {
    const res = parse(raw);
    dirtyRef.current = false;
    if (res.kind === "ok") {
      lastCommittedRef.current = res.value;
      if (!Object.is(res.value, value)) onChange(res.value);
      if (keepFocus) {
        focusStartValueRef.current = res.value;
        setDraft(format(res.value));
      } else {
        focusStartValueRef.current = null;
        setDraft(null);
      }
      return;
    }
    if (res.kind === "out") {
      lastCommittedRef.current = res.clamped;
      if (!Object.is(res.clamped, value)) onChange(res.clamped);
      onLimit?.(res.value, res.clamped);
      if (keepFocus) {
        focusStartValueRef.current = res.clamped;
        setDraft(format(res.clamped));
      } else {
        focusStartValueRef.current = null;
        setDraft(null);
      }
      return;
    }
    // Üres vagy nem szám: visszaállás a legutóbbi érvényes értékre
    if (keepFocus) {
      setDraft(format(value));
    } else {
      focusStartValueRef.current = null;
      setDraft(null);
    }
    // Valódi böngészőben badInput (pl. magányos „-”) esetén a DOM value már "" lehet, így biztosan kipucoljuk
    const el = inputRef.current;
    if (el && el.validity?.badInput) {
      el.value = format(value);
    }
  };

  return (
    <input
      ref={inputRef}
      id={id}
      {...(decimalText
        ? { type: "text", inputMode: "decimal", role: "spinbutton", "aria-valuemin": min, "aria-valuemax": max, "aria-valuenow": value, autoComplete: "off" }
        : { type: "number", min, max, step })}
      disabled={disabled}
      aria-label={ariaLabel}
      aria-invalid={invalid || undefined}
      data-testid={dataTestId}
      value={displayValue}
      className={`${className}${invalid ? " !border-danger" : ""}`}
      onFocus={() => {
        focusedRef.current = true;
        if (focusStartValueRef.current === null) focusStartValueRef.current = value;
        setDraft((prev) => (prev === null ? format(value) : prev));
      }}
      onChange={(e) => {
        const raw = e.target.value;
        if (focusStartValueRef.current === null) focusStartValueRef.current = value;
        dirtyRef.current = true;
        setDraft(raw);
        const res = parse(raw);
        if (res.kind === "ok") {
          lastCommittedRef.current = res.value;
          onChange(res.value);
        }
      }}
      onBlur={() => {
        focusedRef.current = false;
        if (dirtyRef.current && draft !== null) {
          commitDraft(draft, false);
        } else {
          focusStartValueRef.current = null;
          setDraft(null);
          const el = inputRef.current;
          if (el && el.validity?.badInput) {
            el.value = format(value);
          }
        }
      }}
      onKeyDown={(e) => {
        if (e.key === "Enter") {
          if (dirtyRef.current && draft !== null) {
            commitDraft(draft, focusedRef.current);
          }
          return;
        }
        if (decimalText && (e.key === "ArrowUp" || e.key === "ArrowDown")) {
          e.preventDefault();
          const from = draft !== null ? parse(draft) : null;
          const base = from?.kind === "ok" ? from.value : value;
          const next = Math.min(max, Math.max(min, Number((base + (e.key === "ArrowUp" ? 1 : -1) * (step ?? 1)).toFixed(6))));
          dirtyRef.current = false;
          lastCommittedRef.current = next;
          setDraft(format(next));
          if (!Object.is(next, value)) onChange(next);
          return;
        }
        if (e.key === "Escape") {
          const startVal = focusStartValueRef.current ?? value;
          dirtyRef.current = false;
          lastCommittedRef.current = startVal;
          if (!Object.is(startVal, value)) {
            onChange(startVal);
          }
          if (focusedRef.current) {
            setDraft(format(startVal));
          } else {
            focusStartValueRef.current = null;
            setDraft(null);
          }
          const el = inputRef.current;
          if (el && el.validity?.badInput) {
            el.value = format(startVal);
          }
        }
      }}
    />
  );
}
