import { useLayoutEffect, useRef, useState, type KeyboardEvent } from "react";
import { ChevronLeft, Plus } from "lucide-react";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { useMeasureStore } from "@/views/measure/measureStore";
import { groupOf, type MeasureViewId } from "@/views/measure/measureViews";
import { useRoomPrimary } from "@/views/measure/roomPrimary";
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
  const lang = useAppStore((s) => s.lang);
  const phoneQuery = useMediaQuery(PHONE_QUERY);
  const model = useMeasureModel();
  const analysisPage = useMeasureStore((s) => s.page) === "analysis";
  const primary = useRoomPrimary();
  const rootRef = useRef<HTMLDivElement | null>(null);
  // Az eszköztár mindig egy sorban marad (F4). 0: szöveges „Eszközök” gomb + két szint; 1: ikonos vissza gomb + két
  // szint; 2: a két szint egy csoportosított lenyílóban. A szint a valódi szélességből jön (nyelvfüggő), nem becslésből.
  const [level, setLevel] = useState<0 | 1 | 2>(0);
  const needByLevel = useRef<number[]>([]);
  const groupsKey = model.groups.map((g) => g.id + g.views.length).join(",");

  useLayoutEffect(() => {
    // A felirat- vagy nézetkészlet változása után újra kell mérni
    needByLevel.current = [];
    setLevel(0);
  }, [lang, groupsKey]);

  useLayoutEffect(() => {
    const el = rootRef.current;
    if (!el) return;
    const measure = () => {
      if (level < 2) {
        const need = el.scrollWidth;
        needByLevel.current[level] = need;
        if (need > el.clientWidth + 1) setLevel((level + 1) as 1 | 2);
        else if (level === 1 && (needByLevel.current[0] ?? Infinity) <= el.clientWidth) setLevel(0);
      } else {
        // lenyílós állapotból vissza, ha a korábban mért szélesség már elfér
        const w = el.clientWidth;
        if ((needByLevel.current[0] ?? Infinity) <= w) setLevel(0);
        else if ((needByLevel.current[1] ?? Infinity) <= w) setLevel(1);
      }
    };
    measure();
    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(measure);
    ro.observe(el);
    return () => ro.disconnect();
  }, [level, lang, groupsKey]);

  const phone = phoneQuery;
  const compact = phone || level >= 2;
  const iconBack = phone || level >= 1;
  const setToolsPage = useAppStore((s) => s.setToolsPage);
  const setView = useMeasureStore((s) => s.setView);
  const lastViewByGroup = useRef<Record<string, MeasureViewId>>({});
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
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
    // U3b: ez a nyers mérés belépése (a prepareNextPoint az ellenőrző módot is kikapcsolja)
    if (model.points.length > 0 && !sweepRunning) prepareNextPoint();
    else if (!sweepRunning) {
      setRoomVerifyMode(false);
      setRoomStep(1);
    }
    openModal("roomCorrection");
  };

  const newButton = (
    <button
      type="button"
      className={`aq-btn ${primary === "new" ? "aq-btn-primary" : ""} h-[30px] text-[12px] ms-auto shrink-0 ${phone ? "px-2" : "px-3"}`}
      disabled={!model.connected}
      aria-disabled={!model.connected || undefined}
      aria-label={phone ? t("meas.new") : undefined}
      title={model.connected ? (phone ? t("meas.new") : undefined) : t("room.an.offline")}
      onClick={newMeasurement}
      data-testid="btn-meas-new"
    >
      <Plus size={13} aria-hidden="true" />
      {!phone && <span>{t("meas.new")}</span>}
    </button>
  );

  return (
    <div ref={rootRef} className="flex flex-nowrap items-center gap-x-3 w-full min-w-0" data-testid="meas-toolbar" data-level={compact ? 2 : level}>
      <nav className="flex items-center gap-1 min-w-0 shrink-0 text-[13px]" aria-label={t("meas.breadcrumb")}>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[28px] px-1.5 text-[12px]"
          onClick={() => setToolsPage("cards")}
          aria-label={iconBack ? t("nav.tools") : undefined}
          title={iconBack ? t("nav.tools") : undefined}
          data-testid="meas-back"
        >
          <ChevronLeft size={14} className="rtl:rotate-180" aria-hidden="true" />
          {!iconBack && <span>{t("nav.tools")}</span>}
        </button>
        <h1 className="m-0 text-[14px] font-semibold text-ink" aria-current="page">
          {t("meas.title")}
        </h1>
      </nav>

      {/* G4-1c: az elemző nézetek választója csak az Elemzés oldalon kell; az Eredmény és a Szobarajz oldalon nem áll */}
      {!analysisPage ? (
        <span className="flex-1" aria-hidden="true" />
      ) : compact ? (
        <select
          className="aq-select flex-1 min-w-0"
          aria-label={t("meas.viewLabel")}
          value={model.view}
          onChange={(e) => setView(e.target.value as MeasureViewId)}
          data-testid="meas-view-select"
        >
          {model.groups.map((g) => (
            <optgroup key={g.id} label={t(`meas.group.${g.id}`)}>
              {g.views.map((v) => (
                <option key={v} value={v}>
                  {t(`meas.view.${v}`)}
                </option>
              ))}
            </optgroup>
          ))}
        </select>
      ) : (
        <>
          <div
            className="aq-seg shrink-0"
            // (a szélesség mérése miatt a választó nem szűkülhet: ha nem fér el, a szint változik)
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
              className="meas-tabs shrink-0"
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
        </>
      )}

      {newButton}
    </div>
  );
}
