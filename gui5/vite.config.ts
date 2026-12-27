import fs from "node:fs";
import path from "node:path";
import { defineConfig, type Plugin } from "vite";
import react from "@vitejs/plugin-react";
import tailwindcss from "@tailwindcss/vite";
import { npmLicensesPlugin } from "./licenseBundle";
import { bundledWhatsNew } from "./whatsnewBundle";

// A CMakeLists.txt verziójának beolvasása, hogy a data-gui-version mindig egyezzen a kiadással
function readAppVersion(): string {
  try {
    const cmake = fs.readFileSync(path.resolve(__dirname, "../CMakeLists.txt"), "utf8");
    const m = cmake.match(/VERSION\s+(\d+\.\d+\.\d+)/);
    if (m?.[1]) return m[1];
  } catch {
    // Ha nem található, marad az alapértelmezett
  }
  return "4.0.2";
}

// A legyártott index.html átalakítása nem-ESM (IIFE), file://-kompatibilis formára
function aqulifyIifeHtmlPlugin(version: string): Plugin {
  return {
    name: "aqulify-iife-html",
    enforce: "post",
    transformIndexHtml(html) {
      let out = html;
      // Verzió attribútum a <html> gyökérelemen
      out = out.replace(/<html([^>]*)>/, (full, attrs: string) => {
        if (attrs.includes("data-gui-version")) return full;
        return `<html${attrs} data-gui-version="${version}">`;
      });
      // <script type="module" crossorigin src="./app.js"> -> előtte a közös ../gui_i18n.js és ../import_parser.js (telepített elrendezésben), utána ./app.js
      out = out.replace(
        /<script\b[^>]*\bsrc="(\.?\/?app\.js)"[^>]*><\/script>/g,
        '<script defer src="../gui_i18n.js"></script>\n  <script defer src="../import_parser.js"></script>\n  <script defer src="./app.js"></script>'
      );
      // crossorigin eltávolítása a CSS linkről (file:// alatt WebKitGTK-n blokkolhatná)
      out = out.replace(
        /<link\b[^>]*\brel="stylesheet"[^>]*\bhref="(\.?\/?app\.css)"[^>]*>/g,
        '<link rel="stylesheet" href="./app.css">'
      );
      // Fölösleges modulepreload linkek eltávolítása
      out = out.replace(/<link\b[^>]*\brel="modulepreload"[^>]*>\s*/g, "");
      return out;
    },
  };
}

// Csak a gui5/src/assets/plates/*.webp képek ágyazódnak be data-URL-ként (3 fix dist fájl, file:// kompatibilis)
export function isInlinePhotoPlate(filePath: string): boolean {
  const norm = filePath.replace(/\\/g, "/");
  return /(?:^|\/)src\/assets\/plates\/[^/]+\.webp$/i.test(norm);
}

const appVersion = readAppVersion();

export default defineConfig({
  base: "./",
  plugins: [react(), tailwindcss(), aqulifyIifeHtmlPlugin(appVersion), npmLicensesPlugin()],
  define: {
    __AQULIFY_APP_VERSION__: JSON.stringify(appVersion),
    __AQULIFY_WHATSNEW__: JSON.stringify(bundledWhatsNew()),
    "process.env.NODE_ENV": JSON.stringify("production"),
  },
  resolve: {
    alias: {
      "@": path.resolve(__dirname, "src"),
      "@qrcode": path.resolve(__dirname, "../third_party/qrcode-generator/qrcode.js"),
    },
  },
  server: {
    fs: {
      // Az ../i18n/gui/*.json fájlok közvetlen beolvasása a tárolóból
      allow: [path.resolve(__dirname, "..")],
    },
  },
  build: {
    outDir: "dist",
    emptyOutDir: true,
    cssCodeSplit: false,
    sourcemap: false,
    // Célzott beágyazás: csak a src/assets/plates/*.webp képek; más fájlokra marad a Vite alapértelmezett határa
    assetsInlineLimit: (filePath) => (isInlinePhotoPlate(filePath) ? true : undefined),
    commonjsOptions: {
      include: [/third_party[/\\]qrcode-generator/, /node_modules/],
    },
    // Modern desktop WebView célok (Chromium WebView2, WKWebView macOS 14+, WebKitGTK 2.42+)
    target: ["es2020", "safari16", "chrome114"],
    rollupOptions: {
      output: {
        format: "iife",
        name: "AqulifyUI5",
        inlineDynamicImports: true,
        entryFileNames: "app.js",
        chunkFileNames: "app.js",
        assetFileNames: (assetInfo) => {
          const names = assetInfo.names ?? [];
          if (names.some((n) => n.endsWith(".css")) || assetInfo.name?.endsWith(".css")) {
            return "app.css";
          }
          return "[name][extname]";
        },
      },
    },
  },
});
