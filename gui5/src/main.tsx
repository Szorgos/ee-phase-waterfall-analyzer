import { StrictMode, useEffect } from "react";
import { createRoot } from "react-dom/client";
import { ensureDictionariesLoaded } from "@/i18n";
import "@/styles/app.css";
import { App } from "./App";
import { installNumberWheelGuard } from "@/utils/numberWheelGuard";
import { installRoomAbSync } from "@/store/roomAbSync";

/**
 * A sikeres első React DOM-commit után jelzi az index.html őr-szkriptjének,
 * hogy az 5.0 felület hiba nélkül elindult.
 */
function MountedApp() {
  useEffect(() => {
    window.__aqUi5Mounted = true;
    window.__aqMarkUi5Mounted?.();
  }, []);
  return <App />;
}

async function bootstrap() {
  installNumberWheelGuard();
  installRoomAbSync();
  await ensureDictionariesLoaded();
  const rootEl = document.getElementById("root");
  if (rootEl) {
    createRoot(rootEl).render(
      <StrictMode>
        <MountedApp />
      </StrictMode>
    );
  }
}

void bootstrap();
