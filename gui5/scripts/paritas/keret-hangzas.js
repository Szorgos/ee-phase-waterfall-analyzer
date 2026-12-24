(async () => {
  // A képek előkészítője (csak --kep-iras igen mellett): Equalizer és Limiter be, az Equalizer panelje nyitva, öt sávos görbe
  const q = (id) => document.querySelector('[data-testid="' + id + '"]');
  const var_ = (ms) => new Promise((r) => setTimeout(r, ms));
  const allit = (el, v) => {
    const proto = el.tagName === "SELECT" ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto, "value").set.call(el, String(v));
    el.dispatchEvent(new Event(el.tagName === "SELECT" ? "change" : "input", { bubbles: true }));
  };
  for (let i = 0; i < 40 && !q("btn-eq-header-toggle"); i++) await var_(100);
  const eq = q("btn-eq-header-toggle");
  if (!eq) return "nincs EQ-fejléc";
  if (eq.getAttribute("aria-checked") !== "true") eq.click();
  const lim = document.querySelector('[data-dsp-switch="limiter"]');
  if (lim && lim.getAttribute("aria-checked") !== "true") lim.click();
  await var_(300);
  const nev = document.getElementById("dsp-name-eq");
  if (nev && nev.getAttribute("aria-expanded") !== "true") nev.click();
  await var_(300);
  const savok = [[80, 2.5], [260, -5], [900, -1.5], [3500, 7], [7500, 4]];
  const szam = () => [...document.querySelectorAll('[data-testid="select-eq-band"] option')].filter((o) => /^\d+$/.test(o.value)).length;
  for (let i = 0; i < 8 && szam() < savok.length; i++) {
    const b = q("btn-add-band");
    if (b && !b.disabled) b.click();
    await var_(250);
  }
  const opciok = [...document.querySelectorAll('[data-testid="select-eq-band"] option')].filter((o) => /^\d+$/.test(o.value)).map((o) => o.value);
  let kesz = 0;
  for (let i = 0; i < Math.min(opciok.length, savok.length); i++) {
    allit(q("select-eq-band"), opciok[i]);
    await var_(200);
    const f = q("slider-band-freq");
    const g = q("slider-band-gain");
    if (f) allit(f, Math.log10(savok[i][0]).toFixed(3));
    await var_(120);
    if (g) allit(g, savok[i][1]);
    await var_(200);
    if (f && g) kesz++;
  }
  if (opciok.length > 3) allit(q("select-eq-band"), opciok[3]);
  // G3c: külön bal / jobb szerkesztés, hogy a két táblázat egymás mellett látsszék
  const kul = q("btn-eq-split");
  if (kul && !/sszekapcsol/.test(kul.textContent)) kul.click();
  await var_(3500);
  return "ok: " + kesz + " sáv beállítva, " + opciok.length + " sáv van";
})()