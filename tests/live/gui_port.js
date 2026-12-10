// A régi (4.x) felület a gui_integrated_system.html-ben fix portlistát próbál (47810 az első), a 47810 pedig a
// telepített motoré. A teszt ezért (1) kötelezően kéri az AQ_PORT-ot, és (2) a böngészőben a felület minden helyi
// motorkapcsolatát a saját portjára irányítja, így a felület sosem éri el a telepített motort.
module.exports = async function redirectEngine(page) {
  const port = process.env.AQ_PORT;
  if (!/^\d+$/.test(port || "")) {
    console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. Add meg a saját portodat (pl. AQ_PORT=47892), vagy indítsd a tesztet a multiout_live.sh kereten át.");
    process.exit(2);
  }
  await page.addInitScript((p) => {
    // A teszt nem függhet a GitHubtól: a felület betöltés után 5,5 mp-cel új kiadást keres, és ha a vizsgált ág régebbi
    // a legújabb kiadásnál, a teljes képernyős frissítési ablak elfogja a kattintásokat. Ugyanaz a beállítás, mint a
    // felület „automatikus frissítés-keresés” kapcsolója kikapcsolva.
    try { localStorage.setItem("aqulify_upd_auto", "0"); } catch (e) {}
    const Orig = window.WebSocket;
    const re = /^ws:\/\/127\.0\.0\.1:(4781\d|8080)(?![0-9])/;
    function Redirected(url, protocols) {
      const u = typeof url === "string" ? url.replace(re, "ws://127.0.0.1:" + p) : url;
      return protocols === undefined ? new Orig(u) : new Orig(u, protocols);
    }
    Redirected.prototype = Orig.prototype;
    for (const k of ["CONNECTING", "OPEN", "CLOSING", "CLOSED"]) Redirected[k] = Orig[k];
    window.WebSocket = Redirected;
  }, port);
};