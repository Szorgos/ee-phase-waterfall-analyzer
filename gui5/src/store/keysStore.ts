/**
 * Billentyűk: egy helyen a műveletek alapbillentyűi, a felhasználó átírásai és a kiosztható billentyűk szabálya.
 * Az átírás a felület saját tárolójában marad (`localStorage`), a motor nem tud róla.
 *
 * Egy billentyű neve: módosítók sorban, utána a betű vagy a `KeyboardEvent.key`: "F", "Shift+F", "Alt+1", "Mod+O".
 * „Mod”: Ctrl, Macen Cmd.
 */
import { create } from "zustand";

export const KEY_DEFAULTS = {
  play: "Space",
  queuePrev: "Shift+P",
  queueNext: "Shift+N",
  open: "Mod+O",
  seekBack: "ArrowLeft",
  seekForward: "ArrowRight",
  volumeUp: "ArrowUp",
  volumeDown: "ArrowDown",
  mute: "M",
  fullscreen: "F",
  snapshot: "S",
  framePrev: ",",
  frameNext: ".",
  subtitles: "C",
  mini: "K",
  compare: "E",
  night: "N",
  mark: "J",
  loop: "R",
  sub2: "D",
  read: "T",
  viewSound: "Alt+1",
  viewLibrary: "Alt+2",
  viewCover: "Alt+3",
  viewTools: "Alt+4",
  viewSettings: "Alt+5",
} as const;
export type KeyAction = keyof typeof KEY_DEFAULTS;
export const KEY_ACTIONS = Object.keys(KEY_DEFAULTS) as KeyAction[];
/** Csak akkor léteznek, ha az ablak vagy a motor tudja őket (`setOptionalKeys`); addig a billentyűjük szabad. */
const OPTIONAL: ReadonlySet<KeyAction> = new Set<KeyAction>(["mini", "compare", "night", "mark", "loop", "sub2", "read"]);
/** A nézetváltó műveletek és a nézetük */
export const VIEW_KEYS = { sound: "viewSound", library: "viewLibrary", cover: "viewCover", tools: "viewTools", settings: "viewSettings" } as const;

export const STORAGE_KEYS = "aqulify_keys";
type Own = Partial<Record<KeyAction, string>>;

const isMac = () => typeof navigator !== "undefined" && /Mac/.test(navigator.platform);
/** Billentyű, amely magában nem művelet: módosító, ékezet előtte, beviteli segéd */
const NOT_A_KEY = new Set(["Shift", "Control", "Alt", "AltGraph", "Meta", "OS", "Super", "Hyper", "Fn", "Dead", "Compose", "Process", "Unidentified", ""]);

/** A leütés neve, vagy null, ha még csak módosító vagy összetett karakter készül. */
export function comboOf(e: Pick<KeyboardEvent, "key" | "code" | "ctrlKey" | "altKey" | "metaKey" | "shiftKey"> & { isComposing?: boolean; getModifierState?: (k: string) => boolean }): string | null {
  if (e.isComposing || NOT_A_KEY.has(e.key ?? "")) return null;
  // Az AltGr Windowson Ctrl+Altként érkezik, de csak a karakterhez kell (például @)
  const altGr = e.getModifierState?.("AltGraph") === true && e.key.length === 1;
  const mod = !altGr && (e.ctrlKey || e.metaKey), alt = !altGr && e.altKey;
  let key = e.key === " " || e.code === "Space" ? "Space" : e.key;
  // Macen az Option+1 már a kész jelet adja (¡): ilyenkor a billentyű helye számít. Máshol nem: magyar kiosztáson az Ö helye Digit0
  if (alt && isMac() && key.length === 1 && !/[a-z0-9]/i.test(key)) key = /^(?:Digit|Key)([A-Z0-9])$/.exec(e.code ?? "")?.[1] ?? key;
  const letter = key.length === 1 && key.toLowerCase() !== key.toUpperCase();
  if (letter) key = key.toUpperCase();
  // Az írásjelek neve már a Shifttel együtt kapott jel
  const shift = e.shiftKey && (letter || key.length > 1 || alt || mod);
  return `${mod ? "Mod+" : ""}${alt ? "Alt+" : ""}${shift ? "Shift+" : ""}${key}`;
}

const FIXED = new Set(["Escape", "Tab", "Enter", "Backspace", "ContextMenu", "PrintScreen", "Pause", "CapsLock", "NumLock", "ScrollLock", "F1", "F3", "F5", "F6", "F7", "F10", "F11", "F12"]);
/** Több karakteres billentyűnevek, amelyeket a `comboOf()` előállíthat. */
const NAMED_KEYS = new Set(["Space", "ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "Home", "End", "PageUp", "PageDown", "Insert", "Delete", "Clear", "Help"]);

/** Szabályos, a `comboOf()` által is előállítható billentyűnév-e. */
function validCombo(combo: string): boolean {
  const m = /^(Mod\+)?(Alt\+)?(Shift\+)?(.+)$/.exec(combo);
  if (!m) return false;
  const [, mod, alt, shift, key] = m;
  if (!key || NOT_A_KEY.has(key)) return false;
  if (key.length === 1) {
    if (/[\s\u0000-\u001f\u007f]/.test(key)) return false;
    const letter = key.toLowerCase() !== key.toUpperCase();
    if (letter) return key === key.toUpperCase();
    return !shift || Boolean(alt || mod);
  }
  return NAMED_KEYS.has(key) || /^F(?:[1-9]|1\d|2[0-4])$/.test(key);
}
/** Kiosztható-e: a rendszer, a böngésző és a program saját, nem átírható billentyűi nem. */
export function assignable(combo: string): boolean {
  if (Object.values(KEY_DEFAULTS).includes(combo as never)) return true;
  if (combo.startsWith("Mod+")) return false;   // a Ctrl-os kombinációk a böngészőé és a rendszeré
  const alt = combo.startsWith("Alt+");
  const key = combo.replace(/^(?:Alt\+)?(?:Shift\+)?(?=.)/, "");
  if (FIXED.has(key) || /^(?:Audio|Media|Launch|Browser|Brightness|Power|Sleep|WakeUp|Eject)/.test(key)) return false;
  // Alt+F4, az ablakmenü, a böngésző előzményei és menüi, és a panel áthelyezése
  if (alt && (/^F\d+$/.test(key) || key.startsWith("Arrow") || ["Space", "Home", "D", "E", "F"].includes(key))) return false;
  return true;
}

/** Művelet -> billentyű. Az átírt az erősebb: akinek az alapját más kapta meg, annak nincs billentyűje (""). */
export function resolveKeys(own: Own): Record<KeyAction, string> {
  const taken = new Set(Object.values(own).filter(Boolean));
  return Object.fromEntries(KEY_ACTIONS.map((a) => [a, own[a] ?? (taken.has(KEY_DEFAULTS[a]) ? "" : KEY_DEFAULTS[a])])) as Record<KeyAction, string>;
}

function load(): Own {
  try {
    const raw = JSON.parse(localStorage.getItem(STORAGE_KEYS) ?? "{}") as Record<string, unknown> | null;
    const own: Own = {}, seen = new Set<string>();
    for (const a of KEY_ACTIONS) {
      const v = raw && Object.hasOwn(raw, a) ? raw[a] : undefined;
      if (typeof v !== "string" || v === KEY_DEFAULTS[a] || (v && (seen.has(v) || !validCombo(v) || !assignable(v)))) continue;
      own[a] = v;
      seen.add(v);
    }
    return own;
  } catch {
    return {};
  }
}
function save(own: Own): void {
  try {
    if (Object.keys(own).length) localStorage.setItem(STORAGE_KEYS, JSON.stringify(own));
    else localStorage.removeItem(STORAGE_KEYS);
  } catch {
    // privát mód: csak erre a menetre szól
  }
}

interface KeysState {
  own: Own;
  keys: Record<KeyAction, string>;
  /** A billentyű a műveleté lesz; akinél eddig volt, billentyű nélkül marad. */
  assign: (action: KeyAction, combo: string) => void;
  /** Az elérhető választható műveletek */
  optional: readonly KeyAction[];
  resetAll: () => void;
}

export const useKeysStore = create<KeysState>((set, get) => {
  const put = (own: Own) => {
    save(own);
    set({ own, keys: resolveKeys(own) });
  };
  const own = load();
  return {
    own,
    keys: resolveKeys(own),
    optional: [],
    assign: (action, combo) => {
      if (!assignable(combo)) return;
      const next = { ...get().own };
      for (const a of KEY_ACTIONS) if (a !== action && next[a] === combo) next[a] = "";
      if (combo === KEY_DEFAULTS[action]) delete next[action];
      else next[action] = combo;
      // aki az alapbillentyűjét eddig más miatt nélkülözte, és az most felszabadult, a resolveKeys-től visszakapja
      if (combo === KEY_DEFAULTS[action]) for (const a of KEY_ACTIONS) if (next[a] === "" && !Object.values(next).includes(KEY_DEFAULTS[a])) delete next[a];
      put(next);
    },
    resetAll: () => put({}),
  };
});

export const isListed = (a: KeyAction, optional: readonly KeyAction[]): boolean => !OPTIONAL.has(a) || optional.includes(a);
export function setOptionalKeys(optional: KeyAction[]): void {
  if (useKeysStore.getState().optional.join() !== optional.join()) useKeysStore.setState({ optional });
}
/** Hány elérhető művelet billentyűje más, mint az eredeti */
export const changedCount = (s: Pick<KeysState, "keys" | "optional">): number =>
  KEY_ACTIONS.filter((a) => isListed(a, s.optional) && s.keys[a] !== KEY_DEFAULTS[a]).length;

/** Kié most ez a billentyű; null: senkié */
export function ownerOf(combo: string, except?: KeyAction): KeyAction | null {
  const { keys, optional } = useKeysStore.getState();
  return KEY_ACTIONS.find((a) => a !== except && keys[a] === combo && isListed(a, optional)) ?? null;
}

/** Írható mező: gépelés közben karaktert adó billentyű nem indíthat el műveletet. */
export function isTyping(target: EventTarget | null): boolean {
  const el = target as HTMLElement | null;
  if (!el?.tagName) return false;
  if (el.isContentEditable || el.closest?.('[contenteditable=""], [contenteditable="true"], [role="textbox"], [role="searchbox"]')) return true;
  if (el.tagName === "INPUT") return !["range", "checkbox", "radio", "button", "submit", "reset", "color", "file"].includes((el as HTMLInputElement).type);
  return el.tagName === "TEXTAREA" || el.tagName === "SELECT";
}

/** A fókuszban álló vezérlő maga kezeli-e ezt a leütést (a menü a betűket is, a fül és a csúszka csak a nyilakat és társaikat). */
function controlTakes(target: EventTarget | null, combo: string): boolean {
  const el = target as HTMLElement | null;
  if (!el?.closest || /^(?:Mod|Alt)\+/.test(combo)) return false;
  // A nem nyomható gomb (ReasonButton) fókuszban sem veszi el a szóközt: a Következő a sor végén ilyenné válik
  if (combo === "Space" && ((el.tagName === "BUTTON" && el.getAttribute("aria-disabled") !== "true") || el.tagName === "A")) return true;
  if (el.closest('input, [role^="menuitem"], [role="option"], [role="combobox"]')) return true;
  return combo.replace(/^Shift\+/, "").length > 1 && Boolean(el.closest('[role="tab"], [role="slider"]'));
}

/**
 * A leütéshez tartozó művelet; null, ha senkié, ha éppen gépelnek vele, vagy ha a fókuszban álló vezérlőé.
 * `loose`: a Shifttel leütött betű és nyíl is számít, ha a Shiftes változat senkié.
 */
export function keyActionOf(e: KeyboardEvent, loose = false): KeyAction | null {
  const combo = comboOf(e);
  // A Ctrl-os (Macen Cmd-s) kombináció nem ír semmit, az Altos sem, csak Macen az Option; az AltGr-t a comboOf már leválasztotta
  if (combo && isTyping(e.target) && !combo.startsWith("Mod+") && (!combo.startsWith("Alt+") || isMac())) return null;
  if (!combo || controlTakes(e.target, combo)) return null;
  return ownerOf(combo) ?? (loose && combo.startsWith("Shift+") ? ownerOf(combo.slice(6)) : null);
}

const SIGNS: Record<string, string> = { ArrowLeft: "←", ArrowRight: "→", ArrowUp: "↑", ArrowDown: "↓" };
/** A billentyű a képernyőn; "" ha nincs. `space`: a szóköz neve a felület nyelvén */
export function keyLabel(combo: string, space: string): string {
  if (!combo) return "";
  const m = /^((?:Mod\+)?(?:Alt\+)?(?:Shift\+)?)(.+)$/.exec(combo)!;
  const key = m[2] === "Space" ? space : (SIGNS[m[2]!] ?? m[2]!);
  return m[1]!.replace("Mod+", isMac() ? "⌘" : "Ctrl+") + key;
}
