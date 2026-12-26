import { useEffect } from "react";
import { Archive, ChevronLeft, Mic } from "lucide-react";
import { hasArchiveCap } from "@/dsp/measurementArchive";
import { useAppStore } from "@/store/appStore";
import { useArchiveStore } from "@/store/archiveStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { useEffectivePage, useMeasureStore, visiblePages, type MeasurePage } from "@/views/measure/measureStore";
import { isViewAvailable } from "@/views/measure/measureViews";
import { MeasureSteps } from "@/views/measure/MeasureSteps";
import { useRoomPrimary } from "@/views/measure/roomPrimary";
import { useMeasureModel, useT } from "@/views/measure/useMeasureModel";

/**
 * A Mérés fejlécsora (A terv): vissza az Eszközökhöz, a nézet neve, a mérés öt lépése, jobbra a négy oldal választója
 * (Eredmény, Elemzés, Lecsengés, Szobarajz) és az „Új mérés…”. A sor nem kártya: a színpad kártyái fölött áll, a
 * keret résével. Az elemző nézetek választója az oldalak kártyájának fejlécében van (`MeasureViewTabs`).
 * Ha a sor nem fér el, a lépések a második sorba törnek; telefonon a vissza gomb és az „Új mérés…” csak ikon.
 */
export function MeasureToolbar() {
  const t = useT();
  const phone = useMediaQuery(PHONE_QUERY);
  const model = useMeasureModel();
  const page = useEffectivePage(model.caps);
  const setPage = (p: MeasurePage) => {
    const m = useMeasureStore.getState();
    m.setPage(p);
    // Ha a Lecsengés legutóbbi nézetét ez a motor nem tudja, az „Egymás mellett” elrendezés nyílik
    if (p === "decay" && !isViewAvailable(useMeasureStore.getState().view, model.caps)) m.setPref("decaySplit", true);
  };
  const primary = useRoomPrimary();
  const setToolsPage = useAppStore((s) => s.setToolsPage);
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);

  // A gomb a darabszámot is mutatja, ezért a lista már itt kell
  const archive = hasArchiveCap(model.caps);
  const archived = useArchiveStore((s) => (s.loaded ? s.items.length : null));
  useEffect(() => {
    if (archive && model.connected) useArchiveStore.getState().requestList();
  }, [archive, model.connected]);

  const newMeasurement = () => {
    // Ha már van pont, a dialógus a mérés lépésén nyílik, hozzáfűzésre készen (a mikrofon és a szint megvan).
    // U3b: ez a nyers mérés belépése (a prepareNextPoint az ellenőrző módot is kikapcsolja)
    if (model.points.length > 0 && !sweepRunning) prepareNextPoint();
    else if (!sweepRunning) {
      setRoomVerifyMode(false);
      setRoomStep(1);
    }
    openModal("roomCorrection");
  };

  return (
    <div className="aq-meas-bar" data-testid="meas-toolbar">
      <nav className="aq-meas-bar-nav" aria-label={t("meas.breadcrumb")}>
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-meas-back"
          onClick={() => setToolsPage("cards")}
          aria-label={phone ? t("nav.tools") : undefined}
          title={phone ? t("nav.tools") : undefined}
          data-testid="meas-back"
        >
          <ChevronLeft size={14} className="rtl:rotate-180" aria-hidden="true" />
          {!phone && <span>{t("nav.tools")}</span>}
        </button>
        <h1 className="aq-meas-title" aria-current="page">
          {t("meas.title")}
        </h1>
      </nav>

      <MeasureSteps t={t} />

      <div className="aq-meas-bar-end">
        <div className="aq-seg aq-meas-pages" role="group" aria-label={t("meas.page.label")}>
          {visiblePages(model.caps).filter((p) => p !== "archive").map((p) => (
            <button key={p} type="button" aria-pressed={page === p} onClick={() => setPage(p)} data-testid={`btn-meas-page-${p}`}>
              {t(`meas.page.${p}`)}
            </button>
          ))}
        </div>
        {archive && (
          <button type="button" className="aq-btn aq-meas-archive" aria-pressed={page === "archive"} aria-label={t("meas.page.archive")} onClick={() => setPage(page === "archive" ? "result" : "archive")} data-testid="btn-meas-archive">
            <Archive size={13} aria-hidden="true" />
            {!phone && <span>{archived === null ? t("meas.page.archive") : `${t("meas.page.archive")} (${archived})`}</span>}
          </button>
        )}
        <button
          type="button"
          className={`aq-btn ${primary === "new" ? "aq-btn-primary" : ""} aq-meas-new`}
          disabled={!model.connected}
          aria-disabled={!model.connected || undefined}
          aria-label={phone ? t("meas.new") : undefined}
          title={model.connected ? (phone ? t("meas.new") : undefined) : t("room.an.offline")}
          onClick={newMeasurement}
          data-testid="btn-meas-new"
        >
          <Mic size={13} aria-hidden="true" />
          {!phone && <span>{t("meas.new")}</span>}
        </button>
      </div>
    </div>
  );
}
