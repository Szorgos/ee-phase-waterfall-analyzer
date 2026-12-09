#!/usr/bin/env python3
"""A motor gyermekfolyamatai nem öröklik a motor socketjeit (Linux, élő teszt).

Indítás: PATH="tests/live/fd_probe:$PATH" AQ_FD_PROBE_DIR=<mappa> tests/live/multiout_live.sh <build> \
             python3 -I tests/live/cloexec_live.py
A fd_probe/pactl és fd_probe/pw-metadata a valódi program elé kerül: a motor a shellen át indítja (std::system, popen),
és a próba feljegyzi, milyen leírókat kapott. Hiba volt: a gyermek megkapta a WebSocket hallgató socketjét, ezért a
porton ő is „hallgatóként” látszott. A teszt a valódi motort indítja (a keretszkript), a saját PID-jét figyeli (más
próba motorja futhat a gépen), és a /proc/<gyermek>/fd alapján ellenőriz.
"""
import os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wsclient import WS  # noqa: E402

PORT = int(os.environ.get("AQ_PORT", "47810"))
ENGINE_PID = int(os.environ.get("AQ_ENGINE_PID", "0") or 0)
PROBE = os.environ.get("AQ_FD_PROBE_DIR", "")
fails = 0


def check(ok, msg):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + msg)
    if not ok:
        fails += 1


def fd_table(pid):
    """{fd: cél} a /proc/<pid>/fd alapján."""
    res = {}
    base = f"/proc/{pid}/fd"
    for fd in os.listdir(base):
        try:
            res[int(fd)] = os.readlink(os.path.join(base, fd))
        except OSError:
            pass
    return res


def socket_inodes(targets):
    out = set()
    for t in targets:
        m = re.fullmatch(r"socket:\[(\d+)\]", t)
        if m:
            out.add(m.group(1))
    return out


def tcp_inodes(port=None, listen_only=False):
    """A TCP-socketek inode-jai a /proc/net/tcp(6) alapján; port: helyi port szerinti szűrés."""
    out = set()
    for fn in ("/proc/net/tcp", "/proc/net/tcp6"):
        try:
            lines = open(fn).read().splitlines()[1:]
        except OSError:
            continue
        for ln in lines:
            c = ln.split()
            if len(c) < 10:
                continue
            lport = int(c[1].rsplit(":", 1)[1], 16)
            if port is not None and lport != port:
                continue
            if listen_only and c[3] != "0A":
                continue
            out.add(c[9])
    return out


print("Gyermekfolyamatok öröklése (CLOEXEC)")
if not PROBE or not os.path.isdir(PROBE) or ENGINE_PID <= 0:
    print("  [HIBA] AQ_FD_PROBE_DIR vagy AQ_ENGINE_PID nincs megadva")
    sys.exit(1)

# 1. A saját motor: a PID a keretszkripttől, a parancssorban a saját port
with open(f"/proc/{ENGINE_PID}/cmdline", "rb") as f:
    args = [a.decode("utf-8", "ignore") for a in f.read().split(b"\0") if a]
check(os.path.basename(args[0]) == "aqulify-engine" and "--port" in args and str(PORT) in args,
      f"a saját motor fut (PID {ENGINE_PID}: {' '.join(args)})")

# 2. Egy élő kapcsolat (a motor oldalán elfogadott socket), és a motor TCP-socketjei
ws = WS(PORT)
ws.send({"type": "hello", "client": "cloexec_live"})
ws.send({"type": "get_audio_opts", "opts": {}})
check(ws.wait_type("audio_opts", limit=2000) is not None, "a motor válaszol a saját portján")
engine_fds = fd_table(ENGINE_PID)
engine_socks = socket_inodes(engine_fds.values())
listener = tcp_inodes(PORT, listen_only=True) & engine_socks
engine_tcp = tcp_inodes() & engine_socks
check(len(listener) == 1, f"a motor hallgató socketje megvan (inode {sorted(listener)})")
check(len(engine_tcp) >= 2, f"a motor TCP-socketjei (hallgató + elfogadott kapcsolat): {len(engine_tcp)} db")

# 3. Gyermekfolyamatok indítása a motorral: a mintavétel-beállítás a pw-metadata-t hívja (std::system és popen)
for f in os.listdir(PROBE):
    os.remove(os.path.join(PROBE, f))
for mode in ("follow", "system"):
    ws.send({"type": "set_audio_opts", "opts": {"rateMode": mode}})
    ws.wait_type("audio_opts", limit=2000)
    time.sleep(0.5)
deadline = time.time() + 5
while time.time() < deadline and not [f for f in os.listdir(PROBE) if not f.endswith(".tmp")]:
    time.sleep(0.1)
records = sorted(f for f in os.listdir(PROBE) if not f.endswith(".tmp"))
check(len(records) > 0, f"a motor elindította a próbaprogramot: {len(records)} gyermekfolyamat ({', '.join(records[:6])})")

# 4. Egyik gyermek sem kapta meg a motor socketjeit (TCP: hallgató, elfogadott; és semmilyen más socketet)
own_paths = {os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "fd_probe", n))
             for n in ("pactl", "pw-metadata")}
# A motor saját ≥3-as leírói. Amit a szülőjétől (a keretszkripttől) kapott, az kimarad: azt nem a motor nyitotta, és
# nem is szabályozhatja (WSL-ben például az indító egy /dev/ptmx-et ad át minden shellnek).
with open(f"/proc/{ENGINE_PID}/stat") as f:
    ppid = int(f.read().rsplit(")", 1)[1].split()[1])
try:
    from_parent = set(fd_table(ppid).values())
except OSError:
    from_parent = set()
engine_hi = {t for fd, t in engine_fds.items() if fd >= 3} - from_parent
bad_listen, bad_tcp, bad_sock, bad_other = [], [], [], []
for r in records:
    child = {}
    for ln in open(os.path.join(PROBE, r)).read().splitlines():
        fd, _, tgt = ln.partition(" ")
        if fd.isdigit():
            child[int(fd)] = tgt
    cs = socket_inodes(child.values())
    if cs & listener:
        bad_listen.append(r)
    if cs & engine_tcp:
        bad_tcp.append(r)
    if cs & engine_socks:
        bad_sock.append(f"{r}: {sorted(cs & engine_socks)}")
    # A 0–2 a gyermek saját szabványos kimenete; a ≥3-asok közül csak a próba saját fájljai lehetnek ott
    leaked = sorted({t for fd, t in child.items() if fd >= 3 and t in engine_hi
                     and os.path.realpath(t) not in own_paths and not t.startswith(PROBE)})
    if leaked:
        bad_other.append(f"{r}: {leaked}")
check(records and not bad_listen, f"a hallgató socketet egyik gyermek sem örökölte {bad_listen or ''}")
check(records and not bad_tcp, f"a motor TCP-kapcsolatait egyik gyermek sem örökölte {bad_tcp or ''}")
check(records and not bad_sock, f"a motor egyetlen socketjét sem örökölte gyermek {bad_sock or ''}")
check(records and not bad_other, f"a motor ≥3-as leíróiból (cső, fájl) sem örökölt semmit {bad_other or ''}")
ws.s.close()

print("SIKERES" if fails == 0 else f"{fails} HIBA")
sys.exit(1 if fails else 0)
