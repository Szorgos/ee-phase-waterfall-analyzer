import type { ReactNode } from "react";
import { ReasonButton } from "@/components/ReasonButton";

/**
 * Szegmentált váltó (DESIGN.md 2.0, R19 bővítés): a háttér csak a szegmensekig ér, a szegmensek egyforma szélesek.
 * Sima stílusban `--tabs-bg` sáv, a kiválasztott szegmens `--pill-bg` pirula `--pill-edge` kerettel; fémen az 1.x
 * fém szabályai érvényesek (az `.aq-seg` osztályon keresztül). A kiválasztás `aria-pressed`, nem csak szín.
 */
export interface SegmentOption<T extends string> {
  value: T;
  label: ReactNode;
  testId?: string;
  title?: string;
  disabled?: boolean;
}

export interface SegmentedControlProps<T extends string> {
  options: ReadonlyArray<SegmentOption<T>>;
  value: T;
  onChange: (value: T) => void;
  ariaLabel: string;
  className?: string;
  testId?: string;
  disabled?: boolean;
  /** Ha meg van adva, ReasonButton-t használ (aria-disabled + aria-describedby + title). */
  reason?: string | null;
}

export function SegmentedControl<T extends string>({
  options,
  value,
  onChange,
  ariaLabel,
  className,
  testId,
  disabled = false,
  reason,
}: SegmentedControlProps<T>) {
  return (
    <div
      className={["aq-seg", className ?? ""].filter(Boolean).join(" ")}
      role="group"
      aria-label={ariaLabel}
      data-testid={testId}
    >
      {options.map((o) =>
        reason !== undefined ? (
          <ReasonButton
            key={o.value}
            aria-pressed={o.value === value}
            reason={reason}
            title={o.title}
            data-testid={o.testId}
            onClick={() => {
              if (o.value !== value) onChange(o.value);
            }}
          >
            {o.label}
          </ReasonButton>
        ) : (
          <button
            key={o.value}
            type="button"
            aria-pressed={o.value === value}
            disabled={disabled || o.disabled}
            title={o.title}
            data-testid={o.testId}
            onClick={() => {
              if (o.value !== value) onChange(o.value);
            }}
          >
            {o.label}
          </button>
        )
      )}
    </div>
  );
}
