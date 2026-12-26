#!/usr/bin/env python3
"""MP 5.02.99: real round-trip checks for an MP region server (python3 standard library only).

  mp-probe.py udp  HOST [PORT] [-n 20]                      game server: PKT_QUERY -> PKT_INFO over UDP
  mp-probe.py mqtt HOST [PORT] [--user mp --pass X] [--tls] broker: MQTT 3.1.1 CONNECT -> CONNACK
  mp-probe.py all  HOST [--user mp --pass X]                UDP 1922 1930 1931 1932 + MQTT 1883

UDP = what the mod's ping really is: the same 5-byte PKT_QUERY the server list sends (src/net/lan.cpp,
src/net/protocol.h: type 14 + uint32 time, packed), answered by mp_server with PKT_INFO (type 15 + time +
proto + players + max + region + name). The round trip is timed per packet: min / avg / max / loss.
--json prints one JSON line (the workflows put it in the run summary). Exit 0 = it answered.
"""
import argparse
import json
import socket
import ssl
import struct
import sys
import time

PKT_QUERY, PKT_INFO = 14, 15
REGIONS = ["Asia", "Europe", "NA", "Oceania"]


def udp_probe(host, port=1922, count=20, timeout=1.0, gap=0.1):
    ip = socket.gethostbyname(host)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(timeout)
    rtts, info = [], None
    for i in range(count):
        tag = (int(time.time() * 1000) + i) & 0xFFFFFFFF
        t0 = time.perf_counter()
        try:
            s.sendto(struct.pack("<BI", PKT_QUERY, tag), (ip, port))
            while True:
                data, src = s.recvfrom(2048)
                if len(data) >= 42 and data[0] == PKT_INFO and struct.unpack_from("<I", data, 1)[0] == tag:
                    rtts.append((time.perf_counter() - t0) * 1000.0)
                    proto, players, maxp, region = struct.unpack_from("<HBBB", data, 5)
                    name = data[10:42].split(b"\0", 1)[0].decode("utf-8", "replace")
                    info = {"proto": proto, "players": players, "max": maxp,
                            "region": REGIONS[region] if region < len(REGIONS) else region, "name": name}
                    break
        except socket.timeout:
            pass
        except OSError:
            pass
        time.sleep(gap)
    s.close()
    out = {"check": "udp", "host": host, "ip": ip, "port": port, "sent": count, "got": len(rtts),
           "loss_pct": round(100.0 * (count - len(rtts)) / count, 1)}
    if rtts:
        out.update(min_ms=round(min(rtts), 1), avg_ms=round(sum(rtts) / len(rtts), 1), max_ms=round(max(rtts), 1))
    if info:
        out["server"] = info
    return out


def _mqtt_str(s):
    b = s.encode()
    return struct.pack(">H", len(b)) + b


def mqtt_probe(host, port=1883, user="", password="", tls=False, timeout=8.0):
    ip = socket.gethostbyname(host)
    out = {"check": "mqtt", "host": host, "ip": ip, "port": port, "tls": tls}
    t0 = time.perf_counter()
    try:
        raw = socket.create_connection((ip, port), timeout=timeout)
    except OSError as e:
        out["error"] = "tcp: %s" % e
        return out
    out["tcp_ms"] = round((time.perf_counter() - t0) * 1000.0, 1)
    sock = raw
    try:
        if tls:
            ctx = ssl.create_default_context()
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
            sock = ctx.wrap_socket(raw, server_hostname=host)
        flags = 0x02 | (0x80 if user else 0) | (0x40 if password else 0)
        cid = "mpprobe%08x" % (int(time.time() * 1000) & 0xFFFFFFFF)
        var = _mqtt_str("MQTT") + bytes([4, flags]) + struct.pack(">H", 30)
        pay = _mqtt_str(cid) + (_mqtt_str(user) if user else b"") + (_mqtt_str(password) if password else b"")
        body = var + pay
        rem, n = b"", len(body)
        while True:
            d = n % 128
            n //= 128
            rem += bytes([d | (0x80 if n else 0)])
            if not n:
                break
        t1 = time.perf_counter()
        sock.sendall(bytes([0x10]) + rem + body)
        ack = b""
        while len(ack) < 4:
            chunk = sock.recv(4 - len(ack))
            if not chunk:
                break
            ack += chunk
        out["connack_ms"] = round((time.perf_counter() - t1) * 1000.0, 1)
        if len(ack) == 4 and ack[0] == 0x20:
            out["rc"] = ack[3]
            out["ok"] = ack[3] == 0
            names = {0: "accepted", 1: "bad protocol", 2: "client id refused", 3: "server unavailable",
                     4: "bad user name or password", 5: "not authorized"}
            out["result"] = names.get(ack[3], "rc %d" % ack[3])
            try:
                sock.sendall(b"\xe0\x00")   # DISCONNECT
            except OSError:
                pass
        else:
            out["error"] = "no CONNACK (got %r)" % ack
    except OSError as e:
        out["error"] = str(e)
    finally:
        sock.close()
    return out


def show(r, as_json):
    if as_json:
        print(json.dumps(r), flush=True)
        return
    if r["check"] == "udp":
        line = "UDP %s:%d  %d/%d answered (%.0f %% loss)" % (r["host"], r["port"], r["got"], r["sent"], r["loss_pct"])
        if r["got"]:
            line += "  rtt min %.1f / avg %.1f / max %.1f ms" % (r["min_ms"], r["avg_ms"], r["max_ms"])
        if "server" in r:
            sv = r["server"]
            line += "  [%s, %s, %d/%d players]" % (sv["name"], sv["region"], sv["players"], sv["max"])
    else:
        line = "MQTT %s:%d%s  " % (r["host"], r["port"], " (TLS)" if r["tls"] else "")
        line += ("tcp %.1f ms, CONNACK %.1f ms: %s" % (r["tcp_ms"], r["connack_ms"], r["result"])) if "result" in r \
            else "error: %s" % r.get("error")
    print(line, flush=True)


def main():
    ap = argparse.ArgumentParser(description="MP region server round-trip checks")
    ap.add_argument("check", choices=["udp", "mqtt", "all"])
    ap.add_argument("host")
    ap.add_argument("port", nargs="?", type=int)
    ap.add_argument("-n", "--count", type=int, default=20)
    ap.add_argument("--timeout", type=float, default=1.0)
    ap.add_argument("--user", default="")
    ap.add_argument("--pass", dest="password", default="")
    ap.add_argument("--tls", action="store_true")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--min-ok", type=int, default=1, help="udp: replies needed for exit 0")
    a = ap.parse_args()
    ok = True
    try:
        if a.check in ("udp", "all"):
            for p in ([a.port] if a.port and a.check == "udp" else [1922, 1930, 1931, 1932] if a.check == "all" else [1922]):
                r = udp_probe(a.host, p, a.count, a.timeout)
                show(r, a.json)
                if p == (a.port or 1922) and r["got"] < a.min_ok:
                    ok = False
        if a.check in ("mqtt", "all"):
            r = mqtt_probe(a.host, (a.port if a.check == "mqtt" and a.port else (8883 if a.tls else 1883)),
                           a.user, a.password, a.tls)
            show(r, a.json)
            if a.user and not r.get("ok"):
                ok = False
            if not a.user and "rc" not in r:   # no login given: any CONNACK = the broker is up
                ok = False
    except socket.gaierror as e:
        print("DNS: %s" % e, file=sys.stderr)
        ok = False
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
