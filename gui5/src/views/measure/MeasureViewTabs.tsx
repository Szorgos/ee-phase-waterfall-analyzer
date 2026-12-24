import type { KeyboardEvent, ReactNode } from "react";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { useMeasureStore } from "@/views/measure/measureStore";
import { groupOf, pageViews, type MeasureViewId, type ViewPage } from "@/views/measure/measureViews";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

/** Nyílbillentyűs mozgás egy gombsoron belül (←/→, Home/End); a fókusz is követi. */
function onRowKeys(e: KeyboardEvent<HTMLElement>, count: number, current: number, pick: (i: number) => void) {
  let next = -1;
  const rtl = document.documentElement.dir === "rtl";
  if (e.key === (rtl ? "ArrowLeft" : "ArrowRight")) next = (current + 1) % count;
  else if (e.key === (rtl ? "ArrowRight" : "ArrowLeft")) next = (current - 1 + count) % count;
  else if (e.key === "Home") next = 0;
  else if (e.key === "End") next = count - 1;
  if (next < 0) return;
  e.preventDefault();
  pick(next);
  e.currentTarget.querySelectorAll<HTMLButtonElement>("button")[next]?.focus();
}

/**
 * Az oldal nézetválasztója a kártya fejlécében (A terv): egy sor fül, egyszeres választás `aria-pressed`-del. Az Elemzés
 * oldalon a frekvencia- és az időtartomány nézetei, a Lecsengés oldalon elöl az „Egymás mellett” elrendezés, utána a
 * négy nézet. Telefonon a fülek helyén lenyíló áll (a nézetek csoportonként).
 */
export function MeasureViewTabs({ page, model, split = false, t }: { page: ViewPage; model: MeasureModel; split?: boolean; t: T }) {
  const phone = useMediaQuery(PHONE_QUERY);
  const setView = useMeasureStore((s) => s.setView);
  const setPref = useMeasureStore((s) => s.setPref);
  const views = pageViews(page, model.caps);
  const withSplit = page === "decay";
  const label = t("meas.viewLabel");

  if (phone)
    return (
      <select
        className="aq-select flex-1 min-w-0"
        aria-label={label}
        value={split ? "" : model.view}
        onChange={(e) => (e.target.value === "" ? setPref("decaySplit", true) : setView(e.target.value as MeasureViewId))}
        data-testid="meas-view-select"
      >
        {withSplit && <option value="">{t("meas.decay.both")}</option>}
        {model.groups
          .filter((g) => g.views.some((v) => views.includes(v)))
          .map((g) => (
            <optgroup key={g.id} label={t(`meas.group.${g.id}`)}>
              {views
                .filter((v) => groupOf(v) === g.id)
                .map((v) => (
                  <option key={v} value={v}>
                    {t(`meas.view.${v}`)}
                  </option>
                ))}
            </optgroup>
          ))}
      </select>
    );

  const items: Array<{ key: string; on: boolean; pick: () => void; testId: string; text: ReactNode }> = [
    ...(withSplit
      ? [{ key: "both", on: split, pick: () => setPref("decaySplit", true), testId: "btn-meas-decay-both", text: t("meas.decay.both") }]
      : []),
    ...views.map((v) => ({
      key: v,
      on: !split && v === model.view,
      pick: () => setView(v),
      testId: `meas-view-${v}`,
      text: t(`meas.view.${v}`),
    })),
  ];
  const current = Math.max(
    0,
    items.findIndex((i) => i.on)
  );
  return (
    <div
      className="aq-seg aq-meas-tabs"
      role="group"
      aria-label={label}
      onKeyDown={(e) => onRowKeys(e, items.length, current, (i) => items[i]!.pick())}
      data-testid="meas-views"
    >
      {items.map((i, n) => (
        <button key={i.key} type="button" aria-pressed={i.on} tabIndex={n === current ? 0 : -1} onClick={i.pick} data-testid={i.testId}>
          {i.text}
        </button>
      ))}
    </div>
  );
}
