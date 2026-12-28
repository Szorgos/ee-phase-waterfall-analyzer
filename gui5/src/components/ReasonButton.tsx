import { useId, type ButtonHTMLAttributes } from "react";

export interface ReasonButtonProps extends Omit<ButtonHTMLAttributes<HTMLButtonElement>, "disabled"> {
  /** Ami hiányzik ahhoz, hogy a gomb nyomható legyen; `null`: nyomható. */
  reason: string | null;
}

/**
 * Gomb, amelyik megmondja, miért nem nyomható. Nem `disabled`, hanem `aria-disabled`: így Tabbal is rá lehet lépni, és a
 * képernyőolvasó felolvassa az okot (`aria-describedby`); egérrel a rendszer buboréka mutatja. A kattintás és az űrlap
 * elküldése ilyenkor nem csinál semmit.
 */
export function ReasonButton({ reason, title, type = "button", onClick, children, ...rest }: ReasonButtonProps) {
  const id = useId();
  return (
    <>
      <button
        {...rest}
        type={type}
        aria-disabled={reason ? true : undefined}
        aria-describedby={reason ? id : undefined}
        title={reason ?? title}
        onClick={reason ? (e) => e.preventDefault() : onClick}
      >
        {children}
      </button>
      {reason && (
        <span id={id} hidden>
          {reason}
        </span>
      )}
    </>
  );
}
