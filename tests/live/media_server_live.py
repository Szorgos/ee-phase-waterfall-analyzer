#!/usr/bin/env python3
"""Élő próba: a streamer-médiakiszolgáló (include/upnp_media_server.hpp) egy külön folyamatban fut
(build/test_media_server --serve), és ez a szkript – ál-streamerként, valódi HTTP-kliensként – letölti a fájlt.

Ellenőrzi:
  - a teljes letöltés SHA-256-ja egyezik a fájléval (a mérés módja: hashlib.sha256 a letöltött bájtokon és a fájlon);
  - HEAD: a Content-Length a fájl mérete; DLNA-fejlécek;
  - folytatás Range-dzsel (két darab), és egy véletlen közbenső darab bájtra egyezik;
  - rossz token: 404; %2e%2e az útban: 400; a cím nem tartalmazza a fájlnevet;
  - idegen cím: ha a kiszolgáló egy másik streamercímre van beállítva, a mi kapcsolatunkat válasz nélkül bontja,
    és ezt számolja és naplózza.

Használat: python3 -I tests/live/media_server_live.py <build-mappa> [--port N] [--file F ...]
A --port 0 (alap): a rendszer választ szabad portot. Hang nem szól; a fájlokat csak olvassuk.
"""
import hashlib
import http.client
import json
import os
import random
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
fails = 0


def check(cond, msg):
    global fails
    print(("  [OK]   " if cond else "  [HIBA] ") + msg, flush=True)
    if not cond:
        fails += 1


def start(binary, path, peer, port):
    p = subprocess.Popen([binary, "--serve", path, "--peer", peer, "--port", str(port)], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    line = p.stdout.readline()
    if not line:
        print(p.stderr.read())
        raise SystemExit("a kiszolgáló nem indult")
    return p, json.loads(line)


def stop(p):
    p.stdin.close()
    out = p.stdout.read()
    err = p.stderr.read()
    p.wait(timeout=15)
    lines = [l for l in out.strip().splitlines() if l.startswith("{")]
    return (json.loads(lines[-1]) if lines else {}), err


def fetch(info, method, path, headers=None, sink=None):
    """(állapot, fejlécek, törzs vagy None ha sink kapta, bájtszám); a törzset 1 MiB-os darabokban olvassa."""
    c = http.client.HTTPConnection(info["ip"], info["port"], timeout=20)
    c.request(method, path, headers=headers or {})
    r = c.getresponse()
    hdr = {k.lower(): v for k, v in r.getheaders()}
    body = b"" if sink is None else None
    n = 0
    while True:
        chunk = r.read(1 << 20)
        if not chunk:
            break
        n += len(chunk)
        if sink is None:
            body += chunk
        else:
            sink(chunk)
    c.close()
    return r.status, hdr, body, n


def sha_file(path, first=0, length=None):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        f.seek(first)
        left = length
        while True:
            chunk = f.read(1 << 20 if left is None else min(1 << 20, left))
            if not chunk:
                break
            h.update(chunk)
            if left is not None:
                left -= len(chunk)
                if left <= 0:
                    break
    return h.hexdigest()


def run_file(binary, path, port):
    size = os.path.getsize(path)
    print(f"\n== {os.path.basename(path)} ({size} bájt)")
    p, info = start(binary, path, "self", port)
    url = info["url"]
    mpath = url[url.index("/", 7):]
    tok = mpath.split("/")[2]
    check(os.path.splitext(os.path.basename(path))[0] not in url and len(tok) == 32, f"a cím fájlnév nélküli: {mpath[:3]}<token>/{mpath.split('/')[-1]}")
    # teljes letöltés
    h = hashlib.sha256()
    t0 = time.monotonic()
    st, hdr, _, n = fetch(info, "GET", mpath, sink=h.update)
    dt = time.monotonic() - t0
    want = sha_file(path)
    check(st == 200 and n == size and h.hexdigest() == want,
          f"teljes letöltés: {n} bájt, {dt:.2f} s, SHA-256 {'egyezik' if h.hexdigest() == want else 'ELTÉR'} ({want[:16]}…)")
    check(hdr.get("content-type") == info["mime"] and hdr.get("accept-ranges") == "bytes", f"Content-Type {hdr.get('content-type')}, Accept-Ranges")
    check(hdr.get("transfermode.dlna.org") == "Streaming" and "DLNA.ORG_OP=01" in hdr.get("contentfeatures.dlna.org", ""), "DLNA-fejlécek")
    # HEAD
    st, hdr, body, _ = fetch(info, "HEAD", mpath)
    check(st == 200 and hdr.get("content-length") == str(size) and body == b"", "HEAD: a hossz a fájl mérete, törzs nélkül")
    # folytatás két darabban (ahogy a streamer szünet vagy tekerés után)
    cut = size // 3
    h2 = hashlib.sha256()
    st1, hdr1, _, n1 = fetch(info, "GET", mpath, {"Range": f"bytes=0-{cut - 1}"}, sink=h2.update)
    st2, hdr2, _, n2 = fetch(info, "GET", mpath, {"Range": f"bytes={cut}-"}, sink=h2.update)
    check(st1 == 206 and st2 == 206 and n1 + n2 == size and h2.hexdigest() == want and
          hdr2.get("content-range") == f"bytes {cut}-{size - 1}/{size}", "két Range-darab összerakva: SHA-256 egyezik")
    rnd = random.Random(size)
    a = rnd.randrange(0, max(1, size - 4096))
    ln = min(4096, size - a)
    st, hdr, body, _ = fetch(info, "GET", mpath, {"Range": f"bytes={a}-{a + ln - 1}"})
    check(st == 206 and hashlib.sha256(body).hexdigest() == sha_file(path, a, ln), f"közbenső darab ({a}–{a + ln - 1}) bájtra egyezik")
    st, _, _, _ = fetch(info, "GET", mpath, {"Range": f"bytes={size}-"})
    check(st == 416, "a méretnél kezdődő Range: 416")
    # rossz token, %2e%2e
    wrong = mpath.replace(tok, ("b" if tok[0] == "a" else "a") + tok[1:])
    st, _, body, _ = fetch(info, "GET", wrong)
    check(st == 404 and body == b"", "rossz token: 404, üres törzs")
    st, _, _, _ = fetch(info, "GET", f"/m/{tok}/%2e%2e/%2e%2e/etc/passwd")
    check(st == 400, "%2e%2e az útban: 400")
    stats, err = stop(p)
    check(stats.get("bytes", 0) >= 2 * size and stats.get("rejectedPeer", -1) == 0, f"számlálók: {stats}")
    return info


def run_foreign(binary, path, port):
    print("\n== idegen cím (a kiszolgáló egy másik streamercímre van beállítva)")
    p, info = start(binary, path, "other", port)
    url = info["url"]
    mpath = url[url.index("/", 7):]
    got = None
    try:
        st, _, body, _ = fetch(info, "GET", mpath)
        got = f"{st}, {len(body)} bájt"
    except (http.client.RemoteDisconnected, ConnectionResetError, ConnectionAbortedError, BrokenPipeError) as e:
        got = type(e).__name__
    check(got in ("RemoteDisconnected", "ConnectionResetError", "ConnectionAbortedError", "BrokenPipeError"),
          f"a {info['ip']} címről a kapcsolat válasz nélkül bontva ({got}; a beállított streamer: {info['peer']})")
    stats, err = stop(p)
    check(stats.get("rejectedPeer", 0) >= 1 and stats.get("served", -1) == 0, f"számolva, semmi nem ment ki: {stats}")
    check("elutasított kapcsolat" in err and mpath.split("/")[2] not in err, "naplózva, a token nincs a naplóban")


def main():
    args = sys.argv[1:]
    build = args[0] if args and not args[0].startswith("--") else "build"
    port = 0
    files = []
    i = 0
    while i < len(args):
        if args[i] == "--port":
            port = int(args[i + 1])
            i += 1
        elif args[i] == "--file":
            files.append(args[i + 1])
            i += 1
        i += 1
    if not files:
        files = [os.path.join(ROOT, "tests", "data", "player_stereo44.flac"), os.path.join(ROOT, "tests", "data", "player_stereo44.mp3")]
    binary = os.path.join(build if os.path.isabs(build) else os.path.join(os.getcwd(), build), "test_media_server")
    for f in files:
        run_file(binary, f, port)
    run_foreign(binary, files[0], port)
    print("\nAZ ÉLŐ PRÓBA SIKERES" if fails == 0 else f"\n{fails} HIBA")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
