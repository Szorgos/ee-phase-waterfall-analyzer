import { Dialog } from "@base-ui/react/dialog";
import { Menu } from "@base-ui/react/menu";
import { ChevronDown } from "lucide-react";
import { useState } from "react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useVideoStore } from "@/store/videoStore";
import { pickNativeVideoFile } from "@/ws/nativeBridge";

/** Csak http és https nyitható; a motor és a lejátszó is ellenőrzi (include/video_types.hpp). */
export function isVideoUrl(text: string): boolean {
  if (!/^https?:\/\/[^\s"\\<>]+$/i.test(text) || text.length > 2048) return false;
  try {
    return new URL(text).hostname !== "";
  } catch {
    return false;
  }
}

/** „Megnyitás”: fájl a gépről vagy hálózati cím. Csak abban az ablakban van, amelyik le is tudja játszani. */
export function VideoOpenMenu() {
  const lang = useAppStore((s) => s.lang);
  const openFiles = useVideoStore((s) => s.openFiles);
  const openUrl = useVideoStore((s) => s.openUrl);
  const [asking, setAsking] = useState(false);
  const [text, setText] = useState("");
  const [bad, setBad] = useState(false);
  const t = (key: string) => translate(lang, key);
  const pick = () => void pickNativeVideoFile().then((path) => { if (path) openFiles([path]); });
  return (
    <>
      <Menu.Root>
        <Menu.Trigger className="aq-btn aq-vid-open" title={t("video.openTitle")} data-testid="btn-video-open">
          <span>{t("video.open")}</span>
          <ChevronDown size={12} aria-hidden="true" />
        </Menu.Trigger>
        <Menu.Portal>
          <Menu.Positioner className="aq-popover-positioner" sideOffset={4} align="end">
            <Menu.Popup className="aq-menu-popup">
              <Menu.Item className="aq-menu-item" onClick={pick} data-testid="video-open-file">{t("video.openFile")}</Menu.Item>
              <Menu.Item className="aq-menu-item" onClick={() => { setText(""); setBad(false); setAsking(true); }} data-testid="video-open-url">{t("video.openUrl")}</Menu.Item>
            </Menu.Popup>
          </Menu.Positioner>
        </Menu.Portal>
      </Menu.Root>
      <Dialog.Root open={asking} onOpenChange={setAsking}>
        <Dialog.Portal>
          <Dialog.Backdrop className="aq-dialog-backdrop" />
          <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-video-url">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("video.urlTitle")}</Dialog.Title>
            <Dialog.Description className="m-0 mt-2 text-[13px] text-ink-muted">{t("video.urlHint")}</Dialog.Description>
            <form
              onSubmit={(e) => {
                e.preventDefault();
                const url = text.trim();
                if (!isVideoUrl(url)) { setBad(true); return; }
                setAsking(false);
                openUrl(url);
              }}
            >
              <input
                className="aq-input w-full aq-vid-url"
                value={text}
                dir="ltr"
                spellCheck={false}
                autoComplete="off"
                placeholder="https://"
                aria-label={t("video.urlTitle")}
                aria-invalid={bad}
                onChange={(e) => { setText(e.target.value); setBad(false); }}
                data-testid="video-url-input"
              />
              {bad && <p className="m-0 mt-2 text-[12px] text-danger" role="alert" data-testid="video-url-bad">{t("video.urlBad")}</p>}
              <div className="flex items-center justify-end gap-2 aq-actions mt-5">
                <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
                <button type="submit" className="aq-btn aq-btn-primary" data-testid="btn-video-url-open">{t("video.open")}</button>
              </div>
            </form>
          </Dialog.Popup>
        </Dialog.Portal>
      </Dialog.Root>
    </>
  );
}
