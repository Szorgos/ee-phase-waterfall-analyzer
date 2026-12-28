import fs from "node:fs";
import path from "node:path";
import { expect, it } from "vitest";

/** Őrteszt: `get_state` csak a közös, bejegyző helyről (ws/stateAsks.ts) mehet ki, különben a válasza kapcsolót állítana vissza. */
it("get_state-et csak a ws/stateAsks.ts küld", () => {
  const src = path.resolve(process.cwd(), "src");
  const rossz = fs
    .readdirSync(src, { recursive: true, encoding: "utf8" })
    .map((f) => f.replaceAll("\\", "/"))
    .filter((f) => /\.tsx?$/.test(f) && !/\.test\./.test(f) && f !== "ws/stateAsks.ts")
    .filter((f) => /type:\s*"get_state"\s*\}\s*\)/.test(fs.readFileSync(path.join(src, f), "utf8")));
  expect(rossz).toEqual([]);
});
