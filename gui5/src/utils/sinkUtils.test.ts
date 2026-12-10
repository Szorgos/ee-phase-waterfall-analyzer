import { describe, it, expect } from "vitest";
import { assignedDeviceProfile, deviceProfileKeys, effectiveOutputSink, isOutputBluetooth } from "./sinkUtils";
import type { SinkInfo } from "../ws/protocol";

describe("isOutputBluetooth", () => {
  const btDevice: SinkInfo = { name: "BT-dev-uid", kind: "bluetooth" };
  const usbDevice: SinkInfo = { name: "USB-dev-uid", kind: "" };
  const defaultBt: SinkInfo = { name: "default", kind: "default", devKind: "bluetooth" };
  const defaultUsb: SinkInfo = { name: "default", kind: "default", devKind: "" };
  const defaultNoDevKind: SinkInfo = { name: "default", kind: "default" };

  it("explicit BT kimenet → true", () => {
    expect(isOutputBluetooth("BT-dev-uid", [btDevice, usbDevice])).toBe(true);
  });

  it("explicit nem-BT kimenet → false", () => {
    expect(isOutputBluetooth("USB-dev-uid", [btDevice, usbDevice])).toBe(false);
  });

  it("default kimenet, alapértelmezett eszköz BT (devKind=bluetooth) → true", () => {
    expect(isOutputBluetooth("default", [defaultBt, usbDevice])).toBe(true);
  });

  it("default kimenet, alapértelmezett eszköz nem BT (devKind=üres) → false", () => {
    expect(isOutputBluetooth("default", [defaultUsb, btDevice])).toBe(false);
  });

  it("default kimenet, nincs devKind → false", () => {
    expect(isOutputBluetooth("default", [defaultNoDevKind])).toBe(false);
  });

  it("ismeretlen kimenet (nincs ilyen elem) → false", () => {
    expect(isOutputBluetooth("ismeretlen", [btDevice, usbDevice])).toBe(false);
  });

  it("üres tömb → false", () => {
    expect(isOutputBluetooth("default", [])).toBe(false);
  });
});

describe("BT-EQ A2: „Ehhez az eszközhöz” segédek", () => {
  const bt: SinkInfo = { name: "{0.0.0.00000000}.{bt}", kind: "bluetooth", desc: "Fejhallgató (Buds)" };
  const dac: SinkInfo = { name: "{0.0.0.00000000}.{dac}", kind: "", desc: "USB DAC" };
  const defBt: SinkInfo = { name: "default", kind: "default", devKind: "bluetooth", desc: "Fejhallgató (Buds)" };

  it("effectiveOutputSink: választott eszköz → maga az elem", () => {
    expect(effectiveOutputSink(dac.name, [defBt, bt, dac])).toBe(dac);
  });

  it("effectiveOutputSink: „Alapértelmezett” → a leírás szerint egyező valódi eszköz", () => {
    expect(effectiveOutputSink("default", [defBt, bt, dac])).toBe(bt);
  });

  it("effectiveOutputSink: nem egyértelmű vagy hiányzó leírás → null", () => {
    const twin: SinkInfo = { ...dac, name: "{twin}", desc: "Fejhallgató (Buds)" };
    expect(effectiveOutputSink("default", [defBt, bt, twin])).toBeNull();
    expect(effectiveOutputSink("default", [{ name: "default", kind: "default" }, bt])).toBeNull();
    expect(effectiveOutputSink("nincs", [bt])).toBeNull();
  });

  it("deviceProfileKeys: Windowson az azonosító és a név, máshol csak az azonosító", () => {
    expect(deviceProfileKeys(bt, "windows")).toEqual([bt.name, "Fejhallgató (Buds)"]);
    expect(deviceProfileKeys({ name: "bluez_output.AA.1", desc: "Buds" }, "linux")).toEqual(["bluez_output.AA.1"]);
  });

  it("assignedDeviceProfile: előbb az azonosító, utána a név (mint a motorban)", () => {
    expect(assignedDeviceProfile({ [bt.name]: "A", "Fejhallgató (Buds)": "B" }, bt)).toBe("A");
    expect(assignedDeviceProfile({ "Fejhallgató (Buds)": "B" }, bt)).toBe("B");
    expect(assignedDeviceProfile({}, bt)).toBe("");
  });
});
