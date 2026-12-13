import type { HTMLAttributes, ReactNode } from "react";

/**
 * Tömör kártya (DESIGN.md 2.0, 1. pont 6.): `--card-bg`, `--r-card`, `--shadow-card`; világoson 1 px `--card-edge`,
 * sötéten felső fényél (`--card-hi`). Alacsony grafikánál árnyék helyett 1 px vonal (R22, a tokens.css adja).
 * A lépcsős belépés az `.aq-card` osztályú elemeket animálja nézetváltáskor (Shell).
 */
export interface CardProps extends HTMLAttributes<HTMLElement> {
  as?: "section" | "div" | "article" | "aside";
  /** Nagyobb belső margó (`--pad-card-lg`), pl. a borító-kártyán */
  large?: boolean;
  children?: ReactNode;
}

export function Card({ as: Tag = "section", large = false, className, children, ...rest }: CardProps) {
  const cls = ["aq-card", large ? "aq-card-lg" : "", className ?? ""].filter(Boolean).join(" ");
  return (
    <Tag className={cls} {...rest}>
      {children}
    </Tag>
  );
}
