/**
 * nowPlayingLabels.test.tsx – M1: a Most szól nézet jelvényei és gyorskapcsolói nem vágódnak le.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { CoverCard } from "@/views/nowplaying/CoverCard";
import { DspCard } from "@/views/nowplaying/DspCard";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let host: HTMLDivElement | null = null;
let root: Root | null = null;

function renderView(): HTMLDivElement {
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => {
    root!.render(
      <>
        <CoverCard />
        <DspCard />
      </>,
    );
  });
  return host;
}

describe("Most szól feliratok és törés (M1)", () => {
  beforeEach(() => {
    useAppStore.setState({
      lang: "es",
      connectionPhase: "connected",
      gfxMode: "low",
    });
    useStreamerStore.setState({ target: null });
    usePlayerStore.setState((s) => ({
      media: {
        ...s.media,
        available: true,
        playing: true,
        title: "Canción",
        artist: "Artista",
        album: "Álbum",
        app: "Aqulify",
        artId: "",
        live: false,
      },
      mediaArtUrl: null,
      artCache: {},
    }));
    useDspStore.setState((s) => ({
      modules: { ...s.modules, convolver: true },
    }));
  });

  afterEach(() => {
    if (root) {
      act(() => {
        root!.unmount();
      });
      root = null;
    }
    host?.remove();
    host = null;
  });

  it("az állapotjelvény, az alkalmazásjelvény és a gyorskapcsoló teljes title-t kap és engedi a törést", () => {
    const el = renderView();

    const stateBadge = el.querySelector("[data-testid='cover-state-badge']") as HTMLElement | null;
    expect(stateBadge).not.toBeNull();
    expect(stateBadge!.getAttribute("title")).toBe(stateBadge!.textContent);
    expect(stateBadge!.className).not.toContain("truncate");

    const appBadge = el.querySelector("[data-testid='cover-app-badge']") as HTMLElement | null;
    expect(appBadge).not.toBeNull();
    expect(appBadge!.textContent).toBe("Aqulify");
    expect(appBadge!.getAttribute("title")).toBe("Aqulify");
    expect(appBadge!.className).not.toContain("truncate");

    const convBtn = el.querySelector("[data-testid='cover-quick-mod-convolver']") as HTMLElement | null;
    expect(convBtn).not.toBeNull();
    expect(convBtn!.getAttribute("title")).toBeTruthy();
    const convName = convBtn!.querySelector(".aq-np-tile-name") as HTMLElement | null;
    expect(convName).not.toBeNull();
    expect(convName!.textContent).toBeTruthy();
  });
});
