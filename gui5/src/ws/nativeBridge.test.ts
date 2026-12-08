import { describe, expect, it } from "vitest";
import { FOLDER_PICK_ACCEPT_MARK, folderInputAccept } from "./nativeBridge";

// A mappás import jelölője csak a linuxos (WebKitGTK) ablakban kerül a fájl-inputra (lásd aether_gui_linux.cpp)
describe("folderInputAccept", () => {
  it("linuxos WebKitGTK-ablakban a saját jelölőt adja", () => {
    const ua = "Mozilla/5.0 (X11; Ubuntu; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15";
    expect(folderInputAccept(ua)).toBe(FOLDER_PICK_ACCEPT_MARK);
    expect(FOLDER_PICK_ACCEPT_MARK).toBe("application/x-aqulify-folder");
  });

  it("Windowson (WebView2), macOS-en és Androidon nem tesz rá semmit", () => {
    expect(
      folderInputAccept("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36 Edg/131.0.0.0")
    ).toBeUndefined();
    expect(
      folderInputAccept("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko)")
    ).toBeUndefined();
    expect(
      folderInputAccept("Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36")
    ).toBeUndefined();
  });
});
