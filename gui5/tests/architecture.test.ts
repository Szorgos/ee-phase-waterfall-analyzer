import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

function collectSourceFiles(dir: string): string[] {
  const out: string[] = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      out.push(...collectSourceFiles(full));
    } else if ((entry.name.endsWith(".ts") || entry.name.endsWith(".tsx")) && !entry.name.endsWith(".test.tsx") && !entry.name.endsWith(".test.ts")) {
      out.push(full);
    }
  }
  return out;
}

/**
 * DESIGN.md 2.1: a nézetek (src/views/) külön rétegben vannak a kerettől (src/shell/),
 * egyetlen nézet (vagy alkomponense) sem importálhat közvetlenül a src/shell/ mappából.
 * A tesztkeret (shell/test-grid) nem kerülhet be az éles App.tsx-be.
 */
describe("cserélhető keret rétegzési szerződés (DESIGN.md 2.1)", () => {
  it("egyetlen nézet (és alkomponense) sem importál a src/shell/ mappából", () => {
    const viewsDir = path.resolve(process.cwd(), "src/views");
    const files = collectSourceFiles(viewsDir);
    expect(files.length).toBeGreaterThanOrEqual(10);

    for (const file of files) {
      const content = fs.readFileSync(file, "utf8");
      expect(content, file).not.toMatch(/from\s+["'][^"']*shell\//);
    }
  });

  it("a shell/test-grid csak tesztekhez létezik, az éles App.tsx nem importálja", () => {
    const appSrc = fs.readFileSync(path.resolve(process.cwd(), "src/App.tsx"), "utf8");
    expect(appSrc).not.toContain("test-grid");
    expect(fs.existsSync(path.resolve(process.cwd(), "src/shell/test-grid/Shell.tsx"))).toBe(true);
  });
});
