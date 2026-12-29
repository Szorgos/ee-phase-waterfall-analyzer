/**
 * Őrteszt: a gui5 minden statikus külső hivatkozása szerepel a natív ablakok közös
 * engedélyezőlistájában (`include/external_url_allow.hpp`), és mindhárom platform
 * ezt a fejlécet használja.
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { EXTERNAL_MEASUREMENT_SOURCES } from "@/components/dialogs/ExternalMeasurementLinks";
import { SUPPORT_URL } from "@/components/dialogs/SupportDialog";
import { OPRA_LICENSE_URL, OPRA_REPO_URL } from "@/dsp/opraDb";
import { UPD_PAGE } from "@/utils/updateCheck";
import { RPMFUSION_GUIDE_URL } from "@/views/nowplaying/CodecGuide";

const REPO_ROOT = path.resolve(__dirname, "../..");
const readRepo = (rel: string) => fs.readFileSync(path.join(REPO_ROOT, rel), "utf8");

function readAllowedPrefixes(): string[] {
  const header = readRepo("include/external_url_allow.hpp");
  const blockMatch = header.match(/kAllowedExternalUrlPrefixes\s*=\s*\{([\s\S]*?)\};/);
  if (!blockMatch?.[1]) {
    throw new Error("Nem található a kAllowedExternalUrlPrefixes lista az include/external_url_allow.hpp-ben");
  }
  return [...blockMatch[1].matchAll(/^[ \t]*"([^"]+)"/gm)].map((m) => m[1]!);
}

describe("Külső linkek közös natív engedélyezőlistája", () => {
  it("minden előtag https://-sel kezdődik és /-re végződik", () => {
    const prefixes = readAllowedPrefixes();
    expect(prefixes.length).toBeGreaterThanOrEqual(8);
    for (const prefix of prefixes) {
      expect(prefix.startsWith("https://"), prefix).toBe(true);
      expect(prefix.endsWith("/"), prefix).toBe(true);
    }
  });

  it("a gui5 minden statikus külső linkje áthalad a közös engedélyezőlistán", () => {
    const prefixes = readAllowedPrefixes();
    const urls = [
      ...EXTERNAL_MEASUREMENT_SOURCES.map((s) => s.url),
      OPRA_REPO_URL,
      OPRA_LICENSE_URL,
      SUPPORT_URL,
      UPD_PAGE,
    ];
    expect(urls.length).toBe(8);
    for (const url of urls) {
      expect(
        prefixes.some((p) => url.startsWith(p)),
        `Nincs engedélyezve az include/external_url_allow.hpp-ben: ${url}`
      ).toBe(true);
    }
  });

  it("a fedorás kodeklap leírása pontos címként van engedélyezve, az oldal többi része nem", () => {
    const pontos = readRepo("include/external_url_allow.hpp").match(/kAllowedExternalUrls\s*=\s*\{([\s\S]*?)\};/)![1]!;
    expect([...pontos.matchAll(/^[ \t]*"([^"]+)"/gm)].map((m) => m[1])).toContain(RPMFUSION_GUIDE_URL);
    expect(readAllowedPrefixes().some((p) => RPMFUSION_GUIDE_URL.startsWith(p))).toBe(false);
  });

  it("a maces videócsomag címei pontos címként vannak engedélyezve, a felületbe nincsenek beégetve", () => {
    const pontos = readRepo("include/external_url_allow.hpp").match(/kAllowedExternalUrls\s*=\s*\{([\s\S]*?)\};/)![1]!;
    const ablak = readRepo("macos/app/video_view.mm");
    const cimek = [...ablak.matchAll(/\\"(?:pageUrl|managerUrl)\\":\\"(https:[^\\"]+)\\"/g)].map((m) => m[1]!);
    expect(new Set(cimek).size).toBe(4);
    for (const url of cimek) {
      expect([...pontos.matchAll(/^[ \t]*"([^"]+)"/gm)].map((m) => m[1])).toContain(url);
      expect(readAllowedPrefixes().some((p) => url.startsWith(p)), url).toBe(false);
    }
  });

  it("elutasítja a hasonló nevű hamis domaint és a http sémát", () => {
    const prefixes = readAllowedPrefixes();
    for (const bad of [
      "http://squig.link/",
      "https://squig.link.evil.com/",
      "https://evil.com/?u=https://squig.link/",
      "https://revolut.me.evil.com/",
      "https://www.rtings.com.evil.com/",
    ]) {
      expect(
        prefixes.some((p) => bad.startsWith(p)),
        `Nem szabadna átmennie: ${bad}`
      ).toBe(false);
    }
  });

  it("mindhárom natív ablak a közös fejléc függvényét hívja", () => {
    for (const file of [
      "src/aether_gui_linux.cpp",
      "windows/gui/aether_gui.cpp",
      "macos/app/main.mm",
    ]) {
      const src = readRepo(file);
      expect(src, `${file} include`).toContain('#include "external_url_allow.hpp"');
      expect(src, `${file} hívás`).toContain("aqulify::isAllowedExternalUrl(");
    }
  });
});
