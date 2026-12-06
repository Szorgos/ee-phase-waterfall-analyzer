import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import { ensureDictionariesLoaded } from "@/i18n";
import "@/styles/app.css";
import { App } from "./App";

async function bootstrap() {
  await ensureDictionariesLoaded();
  const rootEl = document.getElementById("root");
  if (rootEl) {
    createRoot(rootEl).render(
      <StrictMode>
        <App />
      </StrictMode>
    );
  }
}

void bootstrap();
