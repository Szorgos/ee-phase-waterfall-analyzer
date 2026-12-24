import { useId, useState, type InputHTMLAttributes, type ReactNode } from "react";
import { ChevronRight } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

/**
 * A Beállítások lapjainak közös elemei az elfogadott terv szerint (asztal-A-beallitasok-5.png):
 * kártya címmel, benne sorok (balra a név és egy mondat, jobbra a vezérlő), a ritkán kellő sorok lenyitható részben.
 * A kinézet a `styles/views/settings.css`-ben van.
 */
export function SetCard({
  title,
  aside,
  testId,
  children,
}: {
  title?: ReactNode;
  /** A cím sorának jobb széle (állapot, verzió) */
  aside?: ReactNode;
  testId?: string;
  children?: ReactNode;
}) {
  return (
    <section className="aq-card aq-set-card" data-testid={testId}>
      {(title || aside) && (
        <header className="aq-set-card-head">
          {title ? <h2>{title}</h2> : <span />}
          {aside}
        </header>
      )}
      {children}
    </section>
  );
}

/**
 * Egy beállítás sora. `as="label"`: az egész sor a vezérlő címkéje (egy vezérlős sorokhoz).
 * `wide`: a vezérlő a szöveg alá kerül, teljes szélességben. `sub`: az előző sorhoz tartozó, behúzott sor.
 */
export function SetRow({
  label,
  hint,
  children,
  as: Tag = "div",
  testId,
  wide = false,
  sub = false,
}: {
  label?: ReactNode;
  hint?: ReactNode;
  children?: ReactNode;
  as?: "div" | "label";
  testId?: string;
  wide?: boolean;
  sub?: boolean;
}) {
  return (
    <Tag className="aq-set-row" data-wide={wide || undefined} data-sub={sub || undefined} data-testid={testId}>
      {(label || hint) && (
        <span className="aq-set-row-text">
          {label && <span className="aq-set-row-name">{label}</span>}
          {hint && <span className="aq-set-row-hint">{hint}</span>}
        </span>
      )}
      {children && <span className="aq-set-row-ctl">{children}</span>}
    </Tag>
  );
}

/** Kapcsoló: jelölőnégyzet (a viselkedése és a tesztazonosítója változatlan), a terv szerinti „KI / BE” pirulaként. */
export function SetSwitch(props: Omit<InputHTMLAttributes<HTMLInputElement>, "type" | "className">) {
  const lang = useAppStore((s) => s.lang);
  return (
    <input
      type="checkbox"
      className="aq-set-switch"
      data-on={translate(lang, "mod.btnOn")}
      data-off={translate(lang, "mod.btnOff")}
      {...props}
    />
  );
}

/**
 * „További beállítások (n)”: a ritkán kellő sorok alapból csukva. A tartalom csukva is a dokumentumban van
 * (`hidden`), így a kereső megtalálja, és a találat kinyitja.
 */
export function SetMore({
  count,
  children,
  testId = "settings-more",
}: {
  count: number;
  children?: ReactNode;
  testId?: string;
}) {
  const lang = useAppStore((s) => s.lang);
  const [open, setOpen] = useState(false);
  const id = useId();
  return (
    <div className="aq-set-more" data-open={open ? "true" : "false"}>
      <button
        type="button"
        className="aq-set-more-btn"
        aria-expanded={open}
        aria-controls={id}
        onClick={() => setOpen((v) => !v)}
        data-testid={testId}
      >
        <span>{translate(lang, "set.more", { n: count })}</span>
        <ChevronRight size={14} aria-hidden="true" />
      </button>
      <div id={id} className="aq-set-more-body" hidden={!open} data-set-more-body="">
        {children}
      </div>
    </div>
  );
}
