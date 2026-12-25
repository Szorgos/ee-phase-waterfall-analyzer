/**
 * A képes átnézés (2026-12-25) hibái, hogy ne jöjjenek vissza:
 * - az oldalsó panel sarkában egyetlen súgógomb állhat (kettő pontosan egymásra került, az alsó nem volt elérhető);
 * - a romló eredmény nem zöld.
 */
import fs from "node:fs";
import { describe, expect, it } from "vitest";

const css = (f: string) => fs.readFileSync(f, "utf8");

describe("képes átnézés", () => {
  it("a panel sarkába csak a nem beágyazott súgógomb kerül", () => {
    const shell = css("src/shell/inspektor/shell.css");
    expect(shell).not.toMatch(/\.e2-inspector-content \.aq-help-link( >|\s*\{)/);
    expect(shell).toContain(".e2-inspector-content .aq-help-link:not([data-inline]) {");
    // a Hangzás panelén a modulé beágyazott, a nézeté a sarokban; a Mérésén egy közös menü van
    const sound = css("src/views/SoundView.tsx");
    expect(sound).toContain("topic={`module.${selectedModule}`} inline");
    expect(sound.match(/<HelpLink /g)).toHaveLength(2);
    const measure = css("src/views/measure/MeasureView.tsx");
    expect(measure.match(/<HelpMenu /g)).toHaveLength(1);
    expect(measure).not.toContain("<HelpLink");
  });

  it("a célnál rosszabb számított eredmény figyelmeztető színű", () => {
    const m = css("src/styles/views/meres.css");
    expect(m).toMatch(/\.aq-res-dev-num > b\[data-worse\] \{\s*color: var\(--warn-text\);/);
    expect(m).toMatch(/\.aq-res-chart-avg\[data-part="after"\]\[data-worse\] \{\s*color: var\(--warn-text\);/);
    expect(css("src/views/measure/ResultPage.tsx").match(/data-worse=\{dev\.after > dev\.before \+ 0\.05/g)).toHaveLength(2);
  });
});
