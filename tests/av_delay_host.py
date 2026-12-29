#!/usr/bin/env python3
"""A késést átadó segédprogram (src/av_delay_host.cpp) próbája úgy, ahogy a böngésző indítja: csövön, hosszal kezdődő
üzenetekkel. Használat: tests/av_delay_host.py <aqulify-av-delay[.exe]>
A Windows-változat WSL-ből is futtatható; a saját Aqulify-mappa ilyenkor is ideiglenes, a valódihoz nem nyúl."""
import json, os, random, shutil, struct, subprocess, sys, tempfile, threading, time

exe = os.path.abspath(sys.argv[1]); win = exe.endswith(".exe"); fails = 0
wsl = win and os.name != "nt"
root = tempfile.mkdtemp(prefix="aq-av-", dir="/mnt/c/Users/Public" if wsl else None)
home = os.path.join(root, "Aqulify" if win else "aqulify"); os.mkdir(home); path = os.path.join(home, "av-delay.txt")
if wsl: exe = shutil.copy(exe, root)
env = dict(os.environ)
if win:
    env["APPDATA"] = subprocess.run(["wslpath", "-w", root], capture_output=True, text=True).stdout.strip() if wsl else root
    if wsl: env["WSLENV"] = "APPDATA"
else: env["XDG_CONFIG_HOME"] = root


def check(ok, text):
    global fails
    fails += not ok; print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)


class Engine:
    """A futó motor jele: Windowson a mutexe (külön kis folyamatban), máshol a zárolt fájl."""
    def __init__(self):
        if win:
            ps = "$m = New-Object Threading.Mutex($false, 'Local\\AqulifyEngine'); [Console]::Out.WriteLine('kesz'); [void][Console]::In.ReadLine(); $m.Dispose()"
            self.p = subprocess.Popen(["/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe" if wsl else "powershell", "-NoProfile", "-Command", ps], stdin=subprocess.PIPE, stdout=subprocess.PIPE); self.p.stdout.readline()
        else:
            import fcntl
            self.f = open(os.path.join(home, "av-delay.lock"), "w"); fcntl.flock(self.f, fcntl.LOCK_EX)
    def stop(self):
        if win: self.p.stdin.write(b"\n"); self.p.stdin.close(); self.p.wait(10)
        else: self.f.close()


def put(b):
    """Atomi csere, mint a motorban. Windowson az éppen olvasott fájl cseréje elbukhat: a motor is újrapróbálja."""
    with open(path + ".tmp", "wb") as f: f.write(b)
    for _ in range(50):
        try: os.replace(path + ".tmp", path); return
        except OSError: time.sleep(0.02)
    raise SystemExit("a fájl nem cserélhető")


class Host:
    def __init__(self):
        self.p = subprocess.Popen([exe, "chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        self.got, self.raw = [], b""; threading.Thread(target=self.read, daemon=True).start()
    def read(self):
        while True:
            h = self.p.stdout.read(4)
            if len(h) < 4: self.raw += h; return
            n = struct.unpack("=I", h)[0]
            if n > 64: self.raw += h; return                    # ekkora üzenet nem jöhet: ez már hiba
            self.got.append(self.p.stdout.read(n))
    def last(self): return json.loads(self.got[-1]) if self.got else None
    def wait(self, ms, limit=5, on=True):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            if self.last() == {"v": 1, "on": on, "ms": ms}: return True
            time.sleep(0.05)
        return False
    def end(self):
        try: self.p.stdin.close()
        except OSError: pass
        try: return self.p.wait(5) == 0
        except subprocess.TimeoutExpired: self.p.kill(); return False


try:
    h = Host(); fut = win and h.wait(0, 2)     # a gépen épp fut egy telepített Aqulify: a „nem fut” esetek itt nem próbálhatók
    if fut: print("  [KIHAGYVA] ezen a gépen most fut az Aqulify, ezért a leállított motor esete nem próbálható")
    check(fut or h.wait(0, on=False), "nem fut a motor: on = false, 0")
    e = Engine(); check(h.wait(0), "elindul a motor, de még nincs fájl: on = true, 0")
    put(b"478\n"); check(h.wait(478), "új szám: 478")
    n = len(h.got); put(b"478\n"); time.sleep(1.3); check(len(h.got) == n, "ugyanaz a szám: nem küldi újra")
    for bad in (b"", b"\n", b"-5\n", b"9999\n", b"12a\n", b'5,"x":1\n', b"1" * 100000, b"\x00\x01\x02", b"\xff\xfe4\x007\x00"):
        put(b"478\n"); h.wait(478); put(bad)
        check(h.wait(0), f"hibás tartalom ({bad[:12]!r}): 0, és fut tovább")
    put(b"264\n"); check(h.wait(264), "a hiba után a jó számot újra átadja")
    rnd = random.Random(7)
    for blob in (struct.pack("=I", 0xFFFFFFFF), struct.pack("=I", 0), b"\x00" * 9, b'{"cmd":"read","path":"C:\\\\x"}', bytes(rnd.randrange(256) for _ in range(3_000_000))):
        h.p.stdin.write(blob); h.p.stdin.flush()
    put(b"700\n"); check(h.wait(700) and h.p.poll() is None, "3 MB szemét a bemeneten: figyelmen kívül hagyja, a szám közben is átmegy")
    os.remove(path); check(h.wait(0), "törölt fájl: 0")
    put(b"333\n"); h.wait(333); e.stop(); check(fut or h.wait(0, on=False), "a motor leállt vagy összeomlott: a régi szám nem marad érvényben"); e = Engine(); check(h.wait(333), "a motor újra fut: visszatér")
    check(all(json.loads(x).keys() == {"v", "on", "ms"} and 0 <= json.loads(x)["ms"] <= 8000 for x in h.got) and not h.raw, f"mind a {len(h.got)} üzenet szabályos, más bájt nem ment ki")
    check(h.end() and h.p.stderr.read() == b"", "a bemenet lezárására kilép, hibaüzenet nélkül")
    put(b"150\n"); h = Host(); check(h.wait(150), "induláskor a meglévő számot küldi")
    check(h.end(), "második indítás és kilépés is rendben")
    if not win:
        os.remove(path); os.mkfifo(path); h = Host(); check(h.wait(0) and h.end(), "cső a fájl helyén: nem akad el, 0"); os.remove(path)
        secret = os.path.join(root, "titok"); open(secret, "w").write("555\n"); os.symlink(secret, path); h = Host(); check(h.wait(0) and h.end(), "hivatkozás a fájl helyén: nem követi, 0"); os.remove(path)
        os.mkdir(path); h = Host(); check(h.wait(0) and h.end(), "mappa a fájl helyén: 0")
    if not wsl:
        h = Host(); time.sleep(3); u0 = open(f"/proc/{h.p.pid}/stat").read().split()[13:15]; time.sleep(10); u1 = open(f"/proc/{h.p.pid}/stat").read().split()[13:15]
        used = (sum(map(int, u1)) - sum(map(int, u0))) * 1000 / os.sysconf("SC_CLK_TCK"); check(used <= 20, f"CPU-idő 10 s alatt: {used:.0f} ms"); h.end()
    e.stop()
finally:
    shutil.rmtree(root, ignore_errors=True)
print("MINDEN OK" if not fails else f"{fails} HIBA"); sys.exit(1 if fails else 0)
