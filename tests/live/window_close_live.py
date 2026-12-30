#!/usr/bin/env python3
"""A linuxos ablak bezáró gombja, a valódi aqulify-gui programmal (include/aq_window_close.hpp).

Használat: window_close_live.sh <build-mappa>  (saját Xvfb-ben, külön hálózati névtérben fut)

A lap helyett egy próbalap áll, amely utánozza a felület hibáit; a motor helyett egy üres fogadó a híd utolsó portján.
Hang és motor nincs. Esetek:
  1. a kérdés válasz nélkül eltűnt: az újabb bezárás újra kérdez, és ha a lap arra nem jelez, az ablak zárul
  2. ugyanez, de a lap az újabb kérdésre válaszol
  3. a lap jelez, de nem válaszol: az ablak nyitva marad (a kérdés látszik)
  4. a motor közben kilépett: a lap megtudja, és az első bezárásra zár
  5. „Kilépés” a tálcáról (SIGTERM): a lap a látható kérdés alatt is menthet még, utána az ablak zárul
  6. ugyanez néma lappal: az ablak akkor is zárul
"""
import ctypes
import ctypes.util
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import time

GUI = pathlib.Path(sys.argv[1]).resolve() / "aqulify-gui"
PORT = 47814
PAGE = """<!doctype html><script>
let n = 0;
window.aqRequestClose = (engine) => { n++; const say = (a) => window.aetherCloseWindow(a); const ack = () => window.aetherCloseAck();
  %s
};
</script>"""

x = ctypes.CDLL(ctypes.util.find_library("X11"))
x.XOpenDisplay.restype = ctypes.c_void_p
for name in ("XDefaultRootWindow", "XInternAtom", "XQueryTree", "XFetchName", "XSendEvent", "XFlush", "XFree"):
    getattr(x, name).argtypes = None
x.XDefaultRootWindow.restype = x.XInternAtom.restype = ctypes.c_ulong
Window = ctypes.c_ulong


class ClientMessage(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong), ("send_event", ctypes.c_int), ("display", ctypes.c_void_p),
                ("window", Window), ("message_type", ctypes.c_ulong), ("format", ctypes.c_int), ("data", ctypes.c_long * 5),
                ("pad", ctypes.c_long * 24)]


dpy = ctypes.c_void_p(x.XOpenDisplay(None))
if not dpy:
    sys.exit("Nincs X kijelző")


def find_window():
    """Az Aqulify című felső szintű ablak (ablakkezelő nincs, ezért a gyökér közvetlen gyermeke)."""
    root, parent, kids, count = Window(), Window(), ctypes.POINTER(Window)(), ctypes.c_uint()
    x.XQueryTree(dpy, Window(x.XDefaultRootWindow(dpy)), ctypes.byref(root), ctypes.byref(parent), ctypes.byref(kids), ctypes.byref(count))
    found = None
    for i in range(count.value):
        title = ctypes.c_char_p()
        if x.XFetchName(dpy, Window(kids[i]), ctypes.byref(title)) and (title.value or b"").startswith(b"Aqulify "):
            found = kids[i]
    if kids:
        x.XFree(kids)
    return found


def press_close(win):
    """Amit az ablakkezelő küld a bezáró gombra."""
    e = ClientMessage(type=33, window=win, message_type=x.XInternAtom(dpy, b"WM_PROTOCOLS", 0), format=32)
    e.data[0] = x.XInternAtom(dpy, b"WM_DELETE_WINDOW", 0)
    x.XSendEvent(dpy, Window(win), 0, ctypes.c_long(0), ctypes.byref(e))
    x.XFlush(dpy)


def closes(proc, seconds):
    try:
        proc.wait(seconds)
        return True
    except subprocess.TimeoutExpired:
        return False


failed = 0


def check(ok, what):
    global failed
    print(f"  [{'OK' if ok else 'HIBA'}] {what}", flush=True)
    failed += not ok


def case(name, script, steps):
    print(name, flush=True)
    engine = socket.create_server(("127.0.0.1", PORT))   # enélkül az ablak elindítaná a motort
    with tempfile.TemporaryDirectory() as d:
        page = pathlib.Path(d) / "gui" / "gui5"
        page.mkdir(parents=True)
        (page / "index.html").write_text(PAGE % script, encoding="utf-8")
        env = dict(os.environ, AQULIFY_GUI_DIR=str(page.parent), HOME=d, XDG_CONFIG_HOME=d + "/c", XDG_DATA_HOME=d + "/d", XDG_CACHE_HOME=d + "/h")
        proc = subprocess.Popen([str(GUI)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            end = time.monotonic() + 30
            while not (win := find_window()) and time.monotonic() < end and proc.poll() is None:
                time.sleep(0.2)
            check(bool(win), "az ablak megnyílt")
            if win:
                time.sleep(3)   # a próbalap betöltése
                steps(proc, win, engine)
        finally:
            if proc.poll() is None:
                proc.terminate()
                if not closes(proc, 5):
                    proc.kill()
                    proc.wait()
            engine.close()


def lost(proc, win, _engine):
    press_close(win)
    check(not closes(proc, 2.5), "az első kérdés után az ablak nyitva marad")
    press_close(win)
    check(closes(proc, 6), "az újabb bezárásra zárul")


def asked(proc, win, _engine):
    press_close(win)
    check(not closes(proc, 3), "a látható kérdés alatt az ablak nyitva marad")


def engine_gone(proc, win, engine):
    engine.close()
    press_close(win)
    check(closes(proc, 6), "az első bezárásra zárul")


case("1. eltűnt kérdés, utána néma lap", "if (n === 1) ack();", lost)
case("2. eltűnt kérdés, az újra megválaszolva", "ack(); if (n === 2) say('tray');", lost)
case("3. látható kérdés", "ack();", asked)
case("4. a motor kilépett", "ack(); if (engine === false) say('tray');", engine_gone)



def tray_exit(proc, win, engine):
    press_close(win)
    check(not closes(proc, 1), "a kérdés látszik")
    engine.settimeout(5)
    proc.terminate()
    saved = False
    try:
        while not saved:   # az ablak indulásakor és kérdéskor ellenőrzi a portot: azok üres kapcsolatok
            conn = engine.accept()[0]
            conn.settimeout(5)
            saved = conn.recv(100).startswith(b"GET /mentes")
            conn.close()
    except OSError:
        pass
    check(saved, "a lap a bezárás előtt még üzen a motornak")
    check(closes(proc, 6) and proc.returncode == 0, "az ablak rendben zárul")


def tray_exit_silent(proc, _win, _engine):
    proc.terminate()
    proc.terminate()
    check(closes(proc, 6) and proc.returncode == 0, "az ablak rendben zárul")


case("5. kilépés a tálcáról", f"ack(); if (engine === 'exiting') {{ new WebSocket('ws://127.0.0.1:{PORT}/mentes'); setTimeout(() => say('tray'), 300); }}", tray_exit)
case("6. kilépés a tálcáról, néma lap", "ack();", tray_exit_silent)

print("\n" + ("SIKERTELEN" if failed else "MINDEN TESZT SIKERES") + f" ({failed} hiba)")
sys.exit(1 if failed else 0)
