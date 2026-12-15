/**
 * SignalPathCard.test.tsx – F4: élő úton a jelút-kártya a rendszerhang tényleges bemeneti rátáját mutatja.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { SignalPathCard } from "@/components/SignalPathCard";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let host: HTMLDivElement | null = null;
let root: Root | null = null;

function sourceLineText(el: HTMLElement): string {
  const labels = Array.from(el.querySelectorAll("div"));
  const srcLabel = labels.find((d) => d.textContent === "Forrás" || d.textContent === "sig.source");
  return srcLabel?.nextElementSibling?.textContent ?? "";
}

function renderCard(): HTMLDivElement {
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => {
    root!.render(<SignalPathCard />);
  });
  return host;
}

describe("SignalPathCard forrásráta (F4)", () => {
  beforeEach(() => {
    useAppStore.setState({
      lang: "hu",
      connectionPhase: "connected",
      sampleRate: 192000,
      outputRate: 192000,
      masterBypass: false,
    });
    useDspStore.setState({ currentSink: "dac0", outputSinks: [] });
    useStreamerStore.setState({ target: null });
    usePlayerStore.setState((s) => ({
      media: {
        ...s.media,
        available: false,
        playing: false,
        title: "",
        artist: "",
        album: "",
        app: "",
        artId: "",
        live: false,
        fmt: null,
      },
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

  it("élő úton a liveUpsample.srcRate-et írja, nem a motor 192 kHz-es rátáját", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        sr: 192000,
        source: "Rendszerhang",
        path: { transparent: false, playerRate: 0 },
        liveUpsample: {
          active: true,
          ownEngine: true,
          srcRate: 48000,
          targetRate: 192000,
          actualDacRate: 192000,
          converter: "libsoxr",
        },
      } as never,
    });

    const el = renderCard();
    const srcText = sourceLineText(el);
    expect(srcText).toContain("48 kHz");
    expect(srcText).not.toContain("192 kHz");
  });

  it("ha élő úton hiányzik a liveUpsample.srcRate, nem esik vissza a motor rátájára", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        sr: 192000,
        source: "Rendszerhang",
        path: { transparent: false, playerRate: 0 },
      } as never,
    });

    const el = renderCard();
    const srcText = sourceLineText(el);
    expect(srcText).not.toContain("192 kHz");
  });

  it("beépített lejátszó esetén a path.player.srcRate-et írja", () => {
    usePlayerStore.setState((s) => ({
      media: {
        ...s.media,
        available: true,
        playing: true,
        title: "Teszt",
        artist: "Előadó",
        album: "",
        app: "Aqulify",
        artId: "",
        live: false,
        fmt: { rate: 96000, bits: 24 },
      },
    }));
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        sr: 192000,
        path: { transparent: false, playerRate: 192000, player: { srcRate: 96000 } },
      } as never,
    });

    const el = renderCard();
    const srcText = sourceLineText(el);
    expect(srcText).toContain("96 kHz");
  });
});
