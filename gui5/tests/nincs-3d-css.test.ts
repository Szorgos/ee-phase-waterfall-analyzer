// @vitest-environment node
/**
 * A gyorsítás nélkül rajzoló WebKitGTK (régi laptop, Raspberry Pi, virtuális gép) elhagyja a 3D-s CSS-transzformáció
 * perspektív osztását, ezért az ilyen réteg rossz helyre kerül. A felület forrásában ezért nem lehet 3D-s CSS. A three.js
 * saját 3D-je (vízesés) nem CSS, az nem érintett.
 */
import fs from "node:fs";
import path from "node:path";
import { expect, it } from "vitest";

const SRC = path.resolve(process.cwd(), "src");
const FORBIDDEN = [
  /matrix3d/i,
  /rotate3d\s*\(/i,
  /preserve-3d/i,
  /\bperspective\s*[:(]/,
  // CSS-függvény mértékegységgel: a three.js `geometry.rotateX(-Math.PI / 2)` hívása nem ilyen
  /\brotate[XY]\(\s*(?:-?[\d.]+|\$\{[^}]*\})(?:deg|rad|turn)/,
];

it("a gui5/src-ben nincs 3D-s (perspektív) CSS-transzformáció", () => {
  const files = (fs.readdirSync(SRC, { recursive: true }) as string[]).filter((f) => /\.(tsx?|css)$/.test(f) && !/\.test\.tsx?$/.test(f));
  expect(files.length).toBeGreaterThan(100);
  const hits = files.flatMap((f) => {
    const text = fs.readFileSync(path.join(SRC, f), "utf8");
    return FORBIDDEN.filter((re) => re.test(text)).map((re) => `${f}: ${re}`);
  });
  expect(hits).toEqual([]);
});
