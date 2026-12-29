import { translate, type LangCode } from "@/i18n";

/** Egy félbehagyott film hátralévő ideje, percre felkerekítve: „Hátravan 1 óra 5 perc”, „Hátravan 1 óra”, „Hátravan 31 perc”. */
export function filmLeftText(lang: LangCode, duration: number, position: number): string {
  const left = Math.max(1, Math.ceil((duration - position) / 60));
  const h = Math.floor(left / 60), m = left % 60;
  if (h === 0) return translate(lang, "video.leftM", { m });
  return m === 0 ? translate(lang, "video.leftH", { h }) : translate(lang, "video.leftHM", { h, m });
}
