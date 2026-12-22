#!/usr/bin/env python3
"""Ál-renderer (UPnP MediaRenderer) a streamer-cél élő tesztjéhez (streamer_target_live.py). Hangot nem ad: a kapott
címről valóban letölti a fájlt (SHA-256-ot számol), és a lejátszást csak időben játssza el.

Szolgáltatások: leíró-XML, SCPD, AVTransport, RenderingControl, ConnectionManager (SOAP), GENA (SUBSCRIBE / NOTIFY
LastChange-dzsel), SSDP-válasz (MediaRenderer:1, ssdp:all, upnp:rootdevice, uuid:<UDN>).

Hibamódok (kapcsolók):
  --no-next          nincs SetNextAVTransportURI (az SCPD-ben sincs; a hívásra 401)
  --no-mute          nincs GetMute / SetMute (az SCPD-ben sincs; a hívásra 401): a streamer_target-ben nincs "muted"
  --no-events        a SUBSCRIBE-ra 501 (a motor lekérdezéssel dolgozik)
  --reject-wav       a WAV-ra 714 (Illegal MIME-type), pedig a Sink-listában szerepel
  --slow BPS         a letöltés lassú (bájt / s)
  --no-fetch         a Play után nem tölt le (a motornak "no_fetch" hibát kell jeleznie)
  --error500         a SetAVTransportURI-ra HTTP 500, SOAP-hiba nélkül
  --lose-playing     a Play után TRANSITIONING, 1,5 s múlva PLAYING, de erről nem küld eseményt (elveszett NOTIFY)
  --vanish-after S   az első Play után S másodperccel eltűnik (HTTP, SSDP), --vanish-for másodpercre; utána új
                     porton tér vissza ugyanazzal az UDN-nel, alapállapotban (mint egy újraindult eszköz)
  --takeover-after S az első Play után S másodperccel „másik vezérlő” idegen címet tesz be és lejátssza

Napló (--log): JSON-sorok, pl. {"ev":"action","name":"Play"}, {"ev":"fetch","uri":…,"sha256":…,"bytes":…}.
Indítás: python3 -I fake_renderer.py --log x.jsonl [kapcsolók]  ->  első sor: "READY <ip> <port> <udn>". Leállítás: SIGTERM.
"""
import argparse
import hashlib
import html
import http.client
import http.server
import json
import queue
import re
import signal
import socket
import struct
import sys
import threading
import time
import urllib.parse
import urllib.request
import uuid
import xml.etree.ElementTree as ET

GROUP, SSDP_PORT = "239.255.255.250", 1900
AVT = "urn:schemas-upnp-org:service:AVTransport:1"
RCS = "urn:schemas-upnp-org:service:RenderingControl:1"
CM = "urn:schemas-upnp-org:service:ConnectionManager:1"
RENDERER = "urn:schemas-upnp-org:device:MediaRenderer:1"
SINK = ",".join([
    "http-get:*:audio/flac:*", "http-get:*:audio/x-flac:*", "http-get:*:audio/wav:*", "http-get:*:audio/x-wav:*",
    "http-get:*:audio/L16;rate=192000;channels=2:*", "http-get:*:audio/L24;rate=192000;channels=2:*", "http-get:*:audio/mpeg:*",
])


def private_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.0.2.1", 9))
        ip = s.getsockname()[0]
    finally:
        s.close()
    a, b = (int(x) for x in ip.split(".")[:2])
    if not (a == 10 or (a == 172 and 16 <= b <= 31) or (a == 192 and b == 168)):
        sys.exit(f"nincs magánhálózati cím (kaptam: {ip})")
    return ip


def hms(sec):
    sec = max(0.0, sec)
    h, r = divmod(int(sec), 3600)
    m, s = divmod(r, 60)
    return f"{h}:{m:02d}:{s:02d}.{int((sec - int(sec)) * 1000):03d}"


def parse_hms(t):
    m = re.match(r"^(\d+):(\d{1,2}):(\d{1,2})(\.\d+)?$", t.strip())
    if not m:
        return None
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3)) + (float(m.group(4)) if m.group(4) else 0.0)


class Renderer:
    def __init__(self, args, ip):
        self.a = args
        self.ip = ip
        self.udn = args.udn
        self.lock = threading.RLock()
        self.logf = open(args.log, "a", encoding="utf-8")
        self.reset()
        self.subs = {}          # sid -> {"svc", "cb", "seq"}
        self.first_play = None
        self.port = 0
        self.httpd = None
        self.online = False
        self.fetch_gen = 0
        self.go_at = None       # --lose-playing: ekkor lesz a TRANSITIONING-ból PLAYING
        self.again_at = None    # --lose-playing: a TRANSITIONING esemény megismétlése
        self.nq = queue.Queue()
        threading.Thread(target=self.notifier, daemon=True).start()

    def reset(self):
        self.state = "NO_MEDIA_PRESENT"
        self.uri, self.meta, self.next_uri, self.next_meta = "", "", "", ""
        self.pos_base, self.started = 0.0, None
        self.vol, self.mute = 40, False

    def log(self, **kw):
        kw["t"] = round(time.time(), 3)
        with self.lock:
            self.logf.write(json.dumps(kw, ensure_ascii=False) + "\n")
            self.logf.flush()

    # ---- idő
    def pos(self):
        if self.state == "PLAYING" and self.started is not None:
            return min(self.a.track_sec, self.pos_base + time.time() - self.started)
        return min(self.a.track_sec, self.pos_base)

    def set_state(self, st):
        if st == "PLAYING" and self.state != "PLAYING":
            self.started = time.time()
        if st != "PLAYING" and self.state == "PLAYING":
            self.pos_base = self.pos()
            self.started = None
        self.state = st

    # ---- letöltés
    def fetch(self, uri):
        if self.a.no_fetch or not uri.startswith("http://"):
            return
        self.fetch_gen += 1
        gen = self.fetch_gen

        def run():
            t0 = time.time()
            h = hashlib.sha256()
            n = 0
            try:
                with urllib.request.urlopen(uri, timeout=30) as r:
                    while True:
                        chunk = r.read(16384 if self.a.slow else 65536)
                        if not chunk:
                            break
                        h.update(chunk)
                        n += len(chunk)
                        if self.a.slow:
                            time.sleep(len(chunk) / self.a.slow)
                self.log(ev="fetch", uri=uri, sha256=h.hexdigest(), bytes=n, ms=int((time.time() - t0) * 1000), gen=gen)
            except Exception as e:  # noqa: BLE001 – a napló kapja
                self.log(ev="fetch_error", uri=uri, error=str(e)[:200], bytes=n)
        threading.Thread(target=run, daemon=True).start()

    # ---- események
    def last_change(self, svc):
        if svc == "avt":
            inner = (f'<TransportState val="{self.state}"/><AVTransportURI val="{html.escape(self.uri)}"/>'
                     f'<CurrentTrackURI val="{html.escape(self.uri)}"/><NextAVTransportURI val="{html.escape(self.next_uri)}"/>'
                     f'<CurrentTrackDuration val="{hms(self.a.track_sec)}"/>')
            ns = "urn:schemas-upnp-org:metadata-1-0/AVT/"
        else:
            inner = f'<Volume channel="Master" val="{self.vol}"/><Mute channel="Master" val="{1 if self.mute else 0}"/>'
            ns = "urn:schemas-upnp-org:metadata-1-0/RCS/"
        ev = f'<Event xmlns="{ns}"><InstanceID val="0">{inner}</InstanceID></Event>'
        return ('<?xml version="1.0"?><e:propertyset xmlns:e="urn:schemas-upnp-org:event-1-0"><e:property><LastChange>'
                + html.escape(ev) + "</LastChange></e:property></e:propertyset>")

    def notify(self, svc_only=None):
        """Az események sorban mennek ki (egy szál), hogy a SEQ sorrendje megmaradjon."""
        with self.lock:
            for sid, s in self.subs.items():
                if svc_only in (None, s["svc"]):
                    self.nq.put((sid, s["cb"], s["seq"], self.last_change(s["svc"])))
                    s["seq"] += 1

    def notifier(self):
        while True:
            self.send_notify(*self.nq.get())

    def send_notify(self, sid, cb, seq, body):
        try:
            u = urllib.parse.urlsplit(cb)
            c = http.client.HTTPConnection(u.hostname, u.port or 80, timeout=3)
            data = body.encode("utf-8")
            c.request("NOTIFY", u.path or "/", body=data, headers={
                "Content-Type": 'text/xml; charset="utf-8"', "NT": "upnp:event", "NTS": "upnp:propchange",
                "SID": sid, "SEQ": str(seq), "Content-Length": str(len(data)), "Connection": "close"})
            r = c.getresponse()
            r.read()
            self.log(ev="notify", sid=sid, seq=seq, status=r.status)
            c.close()
        except Exception as e:  # noqa: BLE001
            self.log(ev="notify_error", error=str(e)[:200])

    # ---- időzítő: a szám vége, eltűnés, átvétel
    def ticker(self):
        vanished_at = None
        taken = False
        while True:
            time.sleep(0.1)
            if self.again_at is not None and time.time() >= self.again_at:
                self.again_at = None
                self.notify("avt")   # TRANSITIONING még egyszer: a Play válasza után biztosan megérkezik
            with self.lock:
                if self.go_at is not None and time.time() >= self.go_at:
                    self.go_at = None
                    if self.state == "TRANSITIONING":
                        self.set_state("PLAYING")   # esemény nélkül
                        self.log(ev="silent_playing")
                if self.state == "PLAYING" and self.pos() >= self.a.track_sec:
                    if self.next_uri:
                        self.uri, self.meta, self.next_uri, self.next_meta = self.next_uri, self.next_meta, "", ""
                        self.pos_base, self.started = 0.0, time.time()
                        self.log(ev="advance", uri=self.uri)
                        self.fetch(self.uri)
                    else:
                        self.set_state("STOPPED")
                        self.pos_base = 0.0
                        self.log(ev="ended", uri=self.uri)
                    changed = True
                else:
                    changed = False
            if changed:
                self.notify("avt")
            if self.first_play is None:
                continue
            el = time.time() - self.first_play
            if self.a.takeover_after and not taken and el >= self.a.takeover_after:
                taken = True
                with self.lock:
                    self.uri = f"http://{self.ip}:{self.port}/idegen.flac"
                    self.meta, self.next_uri = "", ""
                    self.pos_base = 0.0
                    self.set_state("PLAYING")
                    self.log(ev="takeover", uri=self.uri)
                self.notify("avt")
            if self.a.vanish_after and vanished_at is None and el >= self.a.vanish_after:
                vanished_at = time.time()
                self.go_offline()
            if vanished_at is not None and self.online is False and time.time() - vanished_at >= self.a.vanish_for:
                self.go_online(0, restart=True)   # új port
                self.a.vanish_after = 0

    # ---- HTTP
    def go_online(self, port, restart=False):
        with self.lock:
            if restart:
                self.reset()   # újraindult eszköz: alapállapot, feliratkozás nélkül
            self.subs = {}
        handler = make_handler(self)
        self.httpd = http.server.ThreadingHTTPServer((self.ip, port), handler)
        self.httpd.daemon_threads = True
        self.port = self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.online = True
        self.log(ev="online", port=self.port)

    def go_offline(self):
        self.online = False
        h, self.httpd = self.httpd, None
        if h:
            h.shutdown()
            h.server_close()
        self.log(ev="offline")

    def desc(self):
        def svc(t, key):
            ev = f"<eventSubURL>/evt/{key}</eventSubURL>"
            return (f"<service><serviceType>{t}</serviceType><serviceId>urn:upnp-org:serviceId:{key}</serviceId>"
                    f"<SCPDURL>/scpd/{key}.xml</SCPDURL><controlURL>/ctl/{key}</controlURL>{ev}</service>")
        return (f'<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor>'
                f"</specVersion><device><deviceType>{RENDERER}</deviceType><friendlyName>{html.escape(self.a.name)}</friendlyName>"
                f"<manufacturer>Teszt Gyarto</manufacturer><modelName>AL-1</modelName><UDN>{self.udn}</UDN><serviceList>"
                + svc(AVT, "avt") + svc(RCS, "rcs") + svc(CM, "cm") + "</serviceList></device></root>")

    def scpd(self, key):
        acts = {
            "avt": ["SetAVTransportURI", "Play", "Pause", "Stop", "Seek", "GetTransportInfo", "GetPositionInfo", "GetMediaInfo"]
                   + ([] if self.a.no_next else ["SetNextAVTransportURI"]),
            "rcs": ["GetVolume", "SetVolume"] + ([] if self.a.no_mute else ["GetMute", "SetMute"]),
            "cm": ["GetProtocolInfo"],
        }.get(key)
        if acts is None:
            return None
        body = "".join(f"<action><name>{a}</name></action>" for a in acts)
        return f'<?xml version="1.0"?><scpd xmlns="urn:schemas-upnp-org:service-1-0"><actionList>{body}</actionList></scpd>'

    def soap(self, key, action, args):
        """(http_status, out_args | upnp_error_code)"""
        with self.lock:
            self.log(ev="action", svc=key, name=action, args={k: v[:300] for k, v in args.items()})
            if key == "avt":
                if action == "SetAVTransportURI":
                    if self.a.error500:
                        return 500, "raw"
                    u, m = args.get("CurrentURI", ""), args.get("CurrentURIMetaData", "")
                    if self.a.reject_wav and (u.lower().endswith(".wav") or "audio/wav" in m or "audio/x-wav" in m):
                        return 500, 714
                    self.uri, self.meta, self.next_uri, self.next_meta = u, m, "", ""
                    self.pos_base, self.started = 0.0, None
                    self.state = "STOPPED"
                    return 200, {}
                if action == "SetNextAVTransportURI":
                    if self.a.no_next:
                        return 500, 401
                    self.next_uri, self.next_meta = args.get("NextURI", ""), args.get("NextURIMetaData", "")
                    if self.next_uri:
                        self.fetch(self.next_uri)
                    return 200, {}
                if action == "Play":
                    if not self.uri:
                        return 500, 701
                    if self.state == "PLAYING":
                        return 200, {}
                    if self.state != "PAUSED_PLAYBACK":
                        self.pos_base = 0.0
                        self.fetch(self.uri)
                    if self.a.lose_playing:
                        self.set_state("TRANSITIONING")
                        self.again_at, self.go_at = time.time() + 0.4, time.time() + 1.5
                        return 200, {}
                    self.set_state("PLAYING")
                    if self.first_play is None:
                        self.first_play = time.time()
                    return 200, {}
                if action == "Pause":
                    if self.state != "PLAYING":
                        return 500, 701
                    self.set_state("PAUSED_PLAYBACK")
                    return 200, {}
                if action == "Stop":
                    self.set_state("STOPPED")
                    self.pos_base = 0.0
                    return 200, {}
                if action == "Seek":
                    t = parse_hms(args.get("Target", ""))
                    if t is None or t > self.a.track_sec:
                        return 500, 711
                    was = self.state
                    self.set_state("PAUSED_PLAYBACK" if was == "PLAYING" else was)
                    self.pos_base = t
                    if was == "PLAYING":
                        self.set_state("PLAYING")
                    return 200, {}
                if action == "GetTransportInfo":
                    return 200, {"CurrentTransportState": self.state, "CurrentTransportStatus": "OK", "CurrentSpeed": "1"}
                if action == "GetPositionInfo":
                    p = self.pos()
                    return 200, {"Track": "1" if self.uri else "0", "TrackDuration": hms(self.a.track_sec), "TrackMetaData": self.meta,
                                 "TrackURI": self.uri, "RelTime": hms(p), "AbsTime": hms(p), "RelCount": "2147483647",
                                 "AbsCount": "2147483647"}
                if action == "GetMediaInfo":
                    return 200, {"NrTracks": "1" if self.uri else "0", "MediaDuration": hms(self.a.track_sec), "CurrentURI": self.uri,
                                 "CurrentURIMetaData": self.meta, "NextURI": self.next_uri, "NextURIMetaData": self.next_meta,
                                 "PlayMedium": "NETWORK", "RecordMedium": "NOT_IMPLEMENTED", "WriteStatus": "NOT_IMPLEMENTED"}
            if key == "rcs":
                if action == "GetVolume":
                    return 200, {"CurrentVolume": str(self.vol)}
                if action == "SetVolume":
                    try:
                        self.vol = max(0, min(100, int(args.get("DesiredVolume", ""))))
                    except ValueError:
                        return 500, 402
                    return 200, {}
                if action == "GetMute" and not self.a.no_mute:
                    return 200, {"CurrentMute": "1" if self.mute else "0"}
                if action == "SetMute" and not self.a.no_mute:
                    self.mute = args.get("DesiredMute", "0") in ("1", "true")
                    return 200, {}
            if key == "cm" and action == "GetProtocolInfo":
                return 200, {"Source": "", "Sink": SINK}
            return 500, 401


def soap_reply(svc_type, action, out):
    body = "".join(f"<{k}>{html.escape(v)}</{k}>" for k, v in out.items())
    return ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
            f'<u:{action}Response xmlns:u="{svc_type}">{body}</u:{action}Response></s:Body></s:Envelope>')


def soap_fault(code):
    return ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><s:Fault><faultcode>s:Client</faultcode>'
            '<faultstring>UPnPError</faultstring><detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0">'
            f"<errorCode>{code}</errorCode><errorDescription>Hiba {code}</errorDescription></UPnPError></detail></s:Fault>"
            "</s:Body></s:Envelope>")


def local(tag):
    return tag.rsplit("}", 1)[-1]


def make_handler(r):
    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def out(self, code, body=b"", ctype='text/xml; charset="utf-8"', extra=None):
            self.send_response(code)
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            if body or code == 200:
                self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            if body and self.command != "HEAD":
                self.wfile.write(body)
            self.close_connection = True

        def do_GET(self):
            if self.path == "/desc.xml":
                return self.out(200, r.desc().encode())
            m = re.match(r"^/scpd/(\w+)\.xml$", self.path)
            if m and r.scpd(m.group(1)):
                return self.out(200, r.scpd(m.group(1)).encode())
            self.out(404)

        def do_POST(self):
            m = re.match(r"^/ctl/(avt|rcs|cm)$", self.path)
            n = int(self.headers.get("Content-Length", "0") or 0)
            data = self.rfile.read(n) if 0 < n <= 1 << 20 else b""
            if not m:
                return self.out(404)
            key = m.group(1)
            try:
                root = ET.fromstring(data)
                body = next(c for c in root if local(c.tag) == "Body")
                act = list(body)[0]
                action = local(act.tag)
                args = {local(c.tag): (c.text or "") for c in act}
            except Exception:  # noqa: BLE001
                return self.out(400)
            code, res = r.soap(key, action, args)
            if res == "raw":
                return self.out(500, b"belso hiba", "text/plain")
            if isinstance(res, int):
                return self.out(500, soap_fault(res).encode())
            svc_type = {"avt": AVT, "rcs": RCS, "cm": CM}[key]
            self.out(200, soap_reply(svc_type, action, res).encode())
            if key in ("avt", "rcs") and action.startswith("Set") or action in ("Play", "Pause", "Stop", "Seek"):
                r.notify(key)

        def do_SUBSCRIBE(self):
            m = re.match(r"^/evt/(avt|rcs|cm)$", self.path)
            if not m:
                return self.out(404)
            if r.a.no_events:
                r.log(ev="subscribe_refused")
                return self.out(501)
            sid = self.headers.get("SID")
            with r.lock:
                if sid:
                    if sid not in r.subs:
                        return self.out(412)
                    r.log(ev="renew", sid=sid)
                    return self.out(200, extra={"SID": sid, "TIMEOUT": "Second-1800"})
                cb = re.findall(r"<([^>]+)>", self.headers.get("CALLBACK", ""))
                if not cb or self.headers.get("NT") != "upnp:event":
                    return self.out(412)
                sid = "uuid:" + str(uuid.uuid4())
                r.subs[sid] = {"svc": m.group(1), "cb": cb[0], "seq": 0}
                r.log(ev="subscribe", svc=m.group(1), callback=cb[0])
            self.out(200, extra={"SID": sid, "TIMEOUT": "Second-1800"})
            threading.Timer(0.2, r.notify, args=(m.group(1),)).start()

        def do_UNSUBSCRIBE(self):
            sid = self.headers.get("SID", "")
            with r.lock:
                ok = r.subs.pop(sid, None) is not None
            r.log(ev="unsubscribe", ok=ok)
            self.out(200 if ok else 412)

        def log_message(self, *a):
            pass
    return H


def ssdp_loop(r):
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    rx.bind(("", SSDP_PORT))
    rx.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, struct.pack("4s4s", socket.inet_aton(GROUP), socket.inet_aton(r.ip)))
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    tx.bind((r.ip, 0))
    while True:
        data, src = rx.recvfrom(4096)
        text = data.decode("latin-1", "replace")
        if not text.startswith("M-SEARCH") or not r.online:
            continue
        st = next((l.split(":", 1)[1].strip() for l in text.split("\r\n") if l.upper().startswith("ST:")), "")
        sts = {"ssdp:all": [RENDERER], RENDERER: [RENDERER], "upnp:rootdevice": ["upnp:rootdevice"], r.udn: [r.udn]}.get(st, [])
        for s in sts:
            usn = r.udn if s == r.udn else f"{r.udn}::{s}"
            msg = ("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\n"
                   f"LOCATION: http://{r.ip}:{r.port}/desc.xml\r\nSERVER: Linux/1 UPnP/1.0 AqAlRenderer/1\r\n"
                   f"ST: {s}\r\nUSN: {usn}\r\n\r\n")
            tx.sendto(msg.encode("ascii"), src)
            r.log(ev="ssdp_reply", st=s, port=r.port)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--log", required=True)
    p.add_argument("--udn", default="uuid:aq-al-renderer-" + uuid.uuid4().hex[:12])
    p.add_argument("--name", default="Ál-renderer")
    p.add_argument("--track-sec", type=float, default=4.0)
    p.add_argument("--no-next", action="store_true")
    p.add_argument("--no-mute", action="store_true")
    p.add_argument("--no-events", action="store_true")
    p.add_argument("--reject-wav", action="store_true")
    p.add_argument("--slow", type=float, default=0.0)
    p.add_argument("--no-fetch", action="store_true")
    p.add_argument("--error500", action="store_true")
    p.add_argument("--lose-playing", action="store_true")
    p.add_argument("--vanish-after", type=float, default=0.0)
    p.add_argument("--vanish-for", type=float, default=6.0)
    p.add_argument("--takeover-after", type=float, default=0.0)
    a = p.parse_args()
    r = Renderer(a, private_ip())
    r.go_online(0)
    threading.Thread(target=ssdp_loop, args=(r,), daemon=True).start()
    threading.Thread(target=r.ticker, daemon=True).start()
    signal.signal(signal.SIGTERM, lambda *x: sys.exit(0))
    print(f"READY {r.ip} {r.port} {r.udn}", flush=True)
    while True:
        time.sleep(1)


if __name__ == "__main__":
    main()
