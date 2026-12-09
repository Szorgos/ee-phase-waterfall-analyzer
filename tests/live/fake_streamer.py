#!/usr/bin/env python3
"""Ál-streamer a streamer-felderítés élő tesztjeihez: a gép magánhálózati címén SSDP-keresésre (M-SEARCH) válaszol,
és HTTP-n kiszolgálja a leíró-XML-t. Hangot nem ad, lejátszást nem fogad (csak a felismeréshez kell).

Két eszköz ugyanazon az IP-n, eltérő UDN-nel (a motor két külön sort ad belőlük):
  - "Teszt nappali": UPnP MediaRenderer + OpenHome Product szolgáltatás (névvel megjelenő címkék);
  - "Teszt konyha":  gyártói (ZonePlayer) gyökéreszköz beágyazott MediaRendererrel (a felületen általános címke).
A név egy HTML-töredéket is tartalmaz: a felületnek szövegként kell mutatnia, nem jelölésként.

Indítás: python3 -I tests/live/fake_streamer.py  ->  első sor a kimeneten: "READY <ip> <http-port>"; leállítás: SIGTERM.
"""
import http.server
import signal
import socket
import struct
import sys
import threading

GROUP, SSDP_PORT = "239.255.255.250", 1900
UDN_A = "uuid:aq-teszt-streamer-0001"
UDN_B = "uuid:aq-teszt-streamer-0002"


def private_ip():
    """A kimenő útvonal forráscíme (UDP connect nem küld csomagot); csak RFC 1918 magáncím jó."""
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


DESC_A = f"""<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>
<device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
<friendlyName>Teszt nappali &lt;b&gt;x&lt;/b&gt;</friendlyName><manufacturer>Teszt Gyarto</manufacturer>
<modelName>TS-1</modelName><UDN>{UDN_A}</UDN>
<serviceList>
<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><serviceId>urn:upnp-org:serviceId:AVTransport</serviceId></service>
<service><serviceType>urn:av-openhome-org:service:Product:1</serviceType><serviceId>urn:av-openhome-org:serviceId:Product</serviceId></service>
</serviceList></device></root>
"""

DESC_B = f"""<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>
<device><deviceType>urn:schemas-upnp-org:device:ZonePlayer:1</deviceType>
<friendlyName>Teszt konyha</friendlyName><manufacturer>Teszt Gyarto</manufacturer><modelName>TS-2</modelName>
<UDN>{UDN_B}</UDN>
<deviceList><device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
<friendlyName>Teszt konyha renderer</friendlyName><UDN>{UDN_B}_MR</UDN></device></deviceList>
</device></root>
"""


class Desc(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = {"/a.xml": DESC_A, "/b.xml": DESC_B}.get(self.path)
        if body is None:
            self.send_error(404)
            return
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", 'text/xml; charset="utf-8"')
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *a):
        pass


def main():
    ip = private_ip()
    httpd = http.server.ThreadingHTTPServer((ip, 0), Desc)
    hport = httpd.server_address[1]
    threading.Thread(target=httpd.serve_forever, daemon=True).start()

    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    rx.bind(("", SSDP_PORT))
    rx.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                  struct.pack("4s4s", socket.inet_aton(GROUP), socket.inet_aton(ip)))
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    tx.bind((ip, 0))   # a válasz forráscíme egyezzen a LOCATION címével

    def reply(st, udn, path, to):
        msg = ("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\n"
               f"LOCATION: http://{ip}:{hport}{path}\r\nSERVER: Linux/1 UPnP/1.0 AqTeszt/1\r\n"
               f"ST: {st}\r\nUSN: {udn}::{st}\r\n\r\n")
        tx.sendto(msg.encode("ascii"), to)

    signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))
    print(f"READY {ip} {hport}", flush=True)
    while True:
        data, src = rx.recvfrom(4096)
        text = data.decode("latin-1", "replace")
        if not text.startswith("M-SEARCH"):
            continue
        st = next((l.split(":", 1)[1].strip() for l in text.split("\r\n") if l.upper().startswith("ST:")), "")
        if st in ("urn:schemas-upnp-org:device:MediaRenderer:1", "ssdp:all"):
            reply("urn:schemas-upnp-org:device:MediaRenderer:1", UDN_A, "/a.xml", src)
            reply("urn:schemas-upnp-org:device:MediaRenderer:1", UDN_B, "/b.xml", src)
        if st in ("urn:av-openhome-org:service:Product:1", "ssdp:all"):
            reply("urn:av-openhome-org:service:Product:1", UDN_A, "/a.xml", src)


if __name__ == "__main__":
    main()
