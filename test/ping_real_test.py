#!/usr/bin/env python3
# 5.02.99: real ping test. Starts ./server/mp_server, puts a UDP delay proxy in front of it that adds a known
# one-way delay each way, and measures PKT_PING -> PKT_PONG and PKT_QUERY -> PKT_INFO the way the phone does.
# Pass: direct ping is ~0-2 ms (MP adds nothing of its own) and through the proxy it is 35 +- 5 ms
# (the number shown equals the real network round trip, not 0 and not inflated).
#   python3 test/ping_real_test.py [path/to/mp_server]
import os, socket, struct, subprocess, sys, threading, time, heapq, statistics

PKT_PING, PKT_PONG, PKT_QUERY, PKT_INFO = 10, 11, 14, 15
SRV = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "server", "mp_server")
SPORT, PPORT = 47321, 47322
ONE_WAY_MS = 17.5          # 35 ms round trip
now_ms = lambda: time.monotonic() * 1000.0


class DelayProxy(threading.Thread):
    """client <-> proxy:PPORT <-> server:SPORT, every datagram held ONE_WAY_MS in each direction."""
    def __init__(self, delay_ms):
        super().__init__(daemon=True)
        self.d = delay_ms / 1000.0
        self.front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); self.front.bind(("127.0.0.1", PPORT))
        self.back = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); self.back.bind(("127.0.0.1", 0))
        self.front.setblocking(False); self.back.setblocking(False)
        self.client = None; self.q = []; self.seq = 0; self.stop = False

    def run(self):
        import select
        while not self.stop:
            t = time.monotonic()
            while self.q and self.q[0][0] <= t:
                _, _, sock, data, addr = heapq.heappop(self.q); sock.sendto(data, addr)
            wait = max(0.0, min(0.002, (self.q[0][0] - t) if self.q else 0.002))
            r, _, _ = select.select([self.front, self.back], [], [], wait)
            for s in r:
                data, addr = s.recvfrom(65536)
                if s is self.front: self.client = addr; dst = (self.back, ("127.0.0.1", SPORT))
                elif self.client: dst = (self.front, self.client)
                else: continue
                self.seq += 1; heapq.heappush(self.q, (time.monotonic() + self.d, self.seq, dst[0], data, dst[1]))


def measure(port, kind, n=20):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.0)
    rtts = []
    for i in range(n):
        tag = (int(now_ms()) & 0xFFFFFFFF)
        t0 = now_ms()
        s.sendto(struct.pack("<BI", PKT_PING if kind == "ping" else PKT_QUERY, tag), ("127.0.0.1", port))
        while True:
            try: d, _ = s.recvfrom(4096)
            except socket.timeout: d = None; break
            if len(d) >= 5 and d[0] == (PKT_PONG if kind == "ping" else PKT_INFO) and struct.unpack_from("<I", d, 1)[0] == tag: break
        if d is not None: rtts.append(now_ms() - t0)
        time.sleep(0.05)
    s.close()
    return rtts


def report(name, r, lo, hi):
    if not r: print(f"FAIL {name}: no answer"); return False
    med = statistics.median(r)
    ok = lo <= med <= hi
    print(f"{'PASS' if ok else 'FAIL'} {name}: median {med:.2f} ms  min {min(r):.2f}  max {max(r):.2f}  "
          f"({len(r)} replies, want {lo}-{hi} ms)")
    return ok


def main():
    srv = subprocess.Popen([SRV, str(SPORT), "Ping Test", "10", "--no-online", "--no-feed"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd="/tmp")
    try:
        time.sleep(1.5)
        if srv.poll() is not None: print("FAIL: mp_server exited", srv.returncode); return 1
        px = DelayProxy(ONE_WAY_MS); px.start()
        ok = True
        ok &= report("direct PKT_PING", measure(SPORT, "ping"), 0.0, 2.0)
        ok &= report("direct PKT_QUERY", measure(SPORT, "query"), 0.0, 2.0)
        ok &= report("35 ms link PKT_PING", measure(PPORT, "ping"), 30.0, 40.0)
        ok &= report("35 ms link PKT_QUERY", measure(PPORT, "query"), 30.0, 40.0)
        px.stop = True
        print("ALL PASS" if ok else "SOME FAILED")
        return 0 if ok else 1
    finally:
        srv.terminate()
        try: srv.wait(3)
        except subprocess.TimeoutExpired: srv.kill()


if __name__ == "__main__":
    sys.exit(main())
