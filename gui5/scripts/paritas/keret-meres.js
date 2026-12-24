(async () => {
  // A keret-őr és a képek előkészítője: az Eszközök › Mérés „Eredmény” oldala KITALÁLT méréssel (a görbék nem valódi szobáé).
  const q = (id) => document.querySelector('[data-testid="' + id + '"]');
  const var_ = (ms) => new Promise((r) => setTimeout(r, ms));
  for (let i = 0; i < 60 && !q("btn-tool-room-new"); i++) await var_(100);
  const nyit = q("btn-tool-room-new");
  if (!nyit) return "nincs Új mérés gomb";
  if (nyit.disabled) return "az Új mérés gomb le van tiltva";
  nyit.click();
  let inp = null;
  for (let i = 0; i < 40 && !inp; i++) {
    await var_(100);
    inp = document.querySelector('input[type="file"][accept=".json"]');
  }
  if (!inp) return "nincs fájlmező";
  const freqs = [];
  for (let f = 20; f <= 20000.5; f *= Math.pow(2, 1 / 24)) freqs.push(Math.round(f * 100) / 100);
  const g = (f, f0, db, w) => db * Math.exp(-Math.pow(Math.log2(f / f0), 2) * w);
  const hull = (f) => -1.2 * Math.max(0, Math.log2(f / 1000));
  const bal = freqs.map((f) => hull(f) + g(f, 47, 9, 9) + g(f, 71, -7, 14) + g(f, 128, 5, 10) + g(f, 240, -3, 6) + 0.6 * Math.sin(Math.log2(f) * 9));
  const jobb = freqs.map((f) => hull(f) + g(f, 52, 6, 9) + g(f, 95, -5, 12) + g(f, 160, 4, 10) + 0.6 * Math.cos(Math.log2(f) * 8));
  const cel = freqs.map((f) => (f < 160 ? 4 * Math.min(1, Math.log2(160 / f) / 3) : 0) + (f > 1000 ? -3 * Math.min(1, Math.log2(f / 1000) / 4.32) : 0));
  const adat = {
    type: "measurement_result",
    channel: "both",
    snr_db: 46,
    peak_db: -9,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 38,
    point_count: 3,
    points: [],
    freqs,
    measured_dbs: freqs.map((_, i) => (bal[i] + jobb[i]) / 2),
    measured_left_dbs: bal,
    measured_right_dbs: jobb,
    target_dbs: cel,
    bands: [
      { type: 1, freq: 49, gainDb: -6, q: 4 },
      { type: 1, freq: 140, gainDb: -3.5, q: 4 },
    ],
    bands_left: [
      { type: 1, freq: 47, gainDb: -7.5, q: 4.2 },
      { type: 1, freq: 128, gainDb: -4, q: 4.5 },
    ],
    bands_right: [
      { type: 1, freq: 52, gainDb: -4.5, q: 4.2 },
      { type: 1, freq: 160, gainDb: -3, q: 4.5 },
    ],
    eq_mode: "split",
  };
  const dt = new DataTransfer();
  dt.items.add(new File([JSON.stringify(adat)], "kitalalt-meres.json", { type: "application/json" }));
  inp.files = dt.files;
  inp.dispatchEvent(new Event("change", { bubbles: true }));
  for (let i = 0; i < 50 && !q("res-page"); i++) await var_(100);
  await var_(1200);
  return q("res-page") ? "ok: " + (q("res-deviation") ? q("res-deviation").textContent : "nincs eltérés-sor") : "nincs Eredmény oldal";
})()
