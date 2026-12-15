type Translate = (key: string, vars?: Record<string, string | number>) => string;

/**
 * A zenei mappák hibakódjának felirata a felület nyelvén (V2b M-k: a nyers „not_found” helyett).
 *
 * A kódok a motoréi (`include/music_library.hpp`: "permission_denied", "not_found", "not_directory", "error"; a
 * mappatallózó rövid alakjai: "denied", "notfound", "timeout"). A kulcsok a meglévők, a régi felület ugyanezeket
 * használja (`gui_integrated_system.html`, `libraryErrorText`). Ismeretlen kódnál az általános sor a kódot is kiírja.
 */
export function libraryErrorText(code: string | null | undefined, t: Translate): string {
  if (code === "denied" || code === "permission_denied") return t("library.errDenied");
  if (code === "notfound" || code === "not_found") return t("library.errNotFound");
  if (code === "not_directory") return t("library.errNotDir");
  if (code === "timeout") return t("library.errTimeout");
  return t("library.errGeneric", { err: code || "unknown" });
}
