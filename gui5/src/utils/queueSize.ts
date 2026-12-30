/** Hány tétel van a sorban, a tartalmához illő szóval: szám, film, vegyesen elem. */
export function queueSize(t: (key: string, vars?: Record<string, string | number>) => string, items: readonly { kind?: string }[], count = items.length): string {
  const films = items.filter((i) => i.kind === "video").length;
  return t(films === 0 ? "queue.tracksCount" : films === items.length ? "lib.films" : "queue.itemsCount", { n: count });
}
