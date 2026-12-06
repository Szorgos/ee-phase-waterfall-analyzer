import path from "node:path";
import { defineConfig } from "vitest/config";
import react from "@vitejs/plugin-react";

export default defineConfig({
  plugins: [react()],
  define: {
    __AQULIFY_APP_VERSION__: JSON.stringify("4.0.2"),
  },
  resolve: {
    alias: {
      "@": path.resolve(__dirname, "src"),
      "@qrcode": path.resolve(__dirname, "../third_party/qrcode-generator/qrcode.js"),
    },
  },
  test: {
    environment: "jsdom",
    globals: true,
    include: ["src/**/*.test.{ts,tsx}", "tests/**/*.test.{ts,tsx}"],
  },
});
