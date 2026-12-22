import { describe, expect, it } from "vitest";
import { multioutSkipsPlayer } from "./multioutPlayer";

describe("multioutSkipsPlayer", () => {
  it("macOS-en a tapnél és a kizárólagos módban a lejátszó kimarad a több kimenetből", () => {
    expect(multioutSkipsPlayer({ platform: "macos", source: "Core Audio Tap" })).toBe(true);
    expect(multioutSkipsPlayer({ platform: "macos", source: "Core Audio (hog mode)" })).toBe(true);
    expect(multioutSkipsPlayer({ platform: "macos", source: "Core Audio" })).toBe(true);
  });
  it("BlackHole-forrásnál a lejátszó hangja a motoron megy át", () => {
    expect(multioutSkipsPlayer({ platform: "macos", source: "BlackHole 2ch" })).toBe(false);
  });
  it("más rendszeren és állapot nélkül nincs jelzés", () => {
    expect(multioutSkipsPlayer({ platform: "linux", source: "PipeWire" })).toBe(false);
    expect(multioutSkipsPlayer({ source: "Core Audio Tap" })).toBe(false);
    expect(multioutSkipsPlayer(null)).toBe(false);
  });
});
