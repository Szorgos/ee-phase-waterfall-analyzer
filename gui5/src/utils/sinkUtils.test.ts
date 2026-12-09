import { describe, it, expect } from "vitest";
import { isOutputBluetooth } from "./sinkUtils";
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
