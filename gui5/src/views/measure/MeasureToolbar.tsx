import { useRef, type KeyboardEvent } from "react";
import { ChevronLeft, Plus } from "lucide-react";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { groupOf, type MeasureViewId } from "@/views/measure/measureViews";
import { useMeasureModel, useT } from "@/views/measure/useMeasureModel";

/** Nyílbillentyűs mozgás egy gombsoron belül (←/→, Home/End); a fókusz is követi. */
function onRowKeys<V>(e: KeyboardEvent<HTMLElement>, values: readonly V[], current: V, pick: (v: V) => void) {
  const i = values.indexOf(current);
  let next = -1;
  const rtl = document.documentElement.dir === "rtl";
  if (e.key === (rtl ? "ArrowLeft" : "ArrowRight")) next = (i + 1) % values.length;
  else if (e.key === (rtl ? "ArrowRight" : "ArrowLeft")) next = (i - 1 + values.length) % values.length;
  else if (e.key === "Home") next = 0;
  else if (e.key === "End") next = values.length - 1;
  if (next < 0) return;
  e.preventDefault();
  pick(values[next]!);
  const btns = e.currentTarget.querySelectorAll<HTMLButtonElement>("button");
  btns[next]?.focus();
}

/**
 * F3 eszköztár (terv 3.2): vissza az Eszközökhöz, kétszintű nézetválasztó (csoport, majd nézet; mindkettő egyszeres
 * választás `aria-pressed`-del), és az egyetlen kitöltött elsődleges gomb, az „Új mérés…”.
 */
export function MeasureToolbar() {
  const t = useT();
  const model = useMeasureModel();
  const setToolsPage = useAppStore((s) => s.setToolsPage);
  const setView = useMeasureStore((s) => s.setView);
  const lastViewByGroup = useRef<Record<string, MeasureViewId>>({});
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);

  const group = groupOf(model.view);
  const groupIds = model.groups.map((g) => g.id);
  const views = model.groups.find((g) => g.id === group)?.views ?? ["response"];
  lastViewByGroup.current[group] = model.view;

  const pickGroup = (id: (typeof groupIds)[number]) => {
    const g = model.groups.find((x) => x.id === id);
    if (!g) return;
    const remembered = lastViewByGroup.current[id];
    setView(remembered && g.views.includes(remembered) ? remembered : g.views[0]!);
  };

  const newMeasurement = () => {
    // Ha már van pont, a dialógus a mérés lépésén nyílik, hozzáfűzésre készen (a mikrofon és a szint megvan).
    if (model.points.length > 0 && !sweepRunning) prepareNextPoint();
    else if (!sweepRunning) setRoomStep(1);
    openModal("roomCorrection");
  };

  return (
    <div className="flex flex-wrap items-center gap-x-3 gap-y-2 w-full min-w-0" data-testid="meas-toolbar">
      <nav className="flex items-center gap-1 min-w-0 text-[13px]" aria-label={t("meas.breadcrumb")}>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[28px] px-1.5 text-[12px]"
          onClick={() => setToolsPage("cards")}
          data-testid="meas-back"
        >
          <ChevronLeft size={14} className="rtl:rotate-180" aria-hidden="true" />
          <span>{t("nav.tools")}</span>
        </button>
        <h1 className="m-0 text-[14px] font-semibold text-ink" aria-current="page">
          {t("meas.title")}
        </h1>
      </nav>

      <div
        className="aq-seg"
        role="group"
        aria-label={t("meas.groupLabel")}
        onKeyDown={(e) => onRowKeys(e, groupIds, group, pickGroup)}
        data-testid="meas-groups"
      >
        {model.groups.map((g) => (
          <button
            key={g.id}
            type="button"
            aria-pressed={g.id === group}
            tabIndex={g.id === group ? 0 : -1}
            onClick={() => pickGroup(g.id)}
            data-testid={`meas-group-${g.id}`}
          >
            {t(`meas.group.${g.id}`)}
          </button>
        ))}
      </div>

      {views.length > 1 && (
        <div
          className="meas-tabs"
          role="group"
          aria-label={t("meas.viewLabel")}
          onKeyDown={(e) => onRowKeys(e, views, model.view, setView)}
          data-testid="meas-views"
        >
          {views.map((v) => (
            <button
              key={v}
              type="button"
              aria-pressed={v === model.view}
              tabIndex={v === model.view ? 0 : -1}
              onClick={() => setView(v)}
              data-testid={`meas-view-${v}`}
            >
              {t(`meas.view.${v}`)}
            </button>
          ))}
        </div>
      )}

      <button
        type="button"
        className="aq-btn aq-btn-primary h-[30px] px-3 text-[12px] ms-auto"
        disabled={!model.connected}
        aria-disabled={!model.connected || undefined}
        title={model.connected ? undefined : t("room.an.offline")}
        onClick={newMeasurement}
        data-testid="btn-meas-new"
      >
        <Plus size={13} aria-hidden="true" />
        <span>{t("meas.new")}</span>
      </button>
    </div>
  );
}
