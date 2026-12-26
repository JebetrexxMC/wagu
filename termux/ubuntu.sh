#!/usr/bin/env bash
# mp-ubuntu (MP 5.02.99): a real Ubuntu 26.04 userland on the phone (Termux), and the MP servers built
# and run inside it. Same data and settings as the Termux server (~/mp-server, server.conf), same
# runner (restart on crash, wake-lock, Termux:Boot / cron), and never two servers on one port: switching
# to Ubuntu stops the Termux-native mp_server, `mp-server ubuntu stop` switches back.
#
# Ubuntu: the official Ubuntu Base 26.04.1 arm64 tarball from cdimage.ubuntu.com (checked with SHA-256),
# installed with proot-distro 5 (`proot-distro install <tarball> --name mp-ubuntu`) or, with an older
# proot-distro, run with proot directly. The mp_server inside is a native arm64 build (g++ -O2, no CPU
# emulation): the game packets go through the phone's own network stack, so the ping is the real
# network round trip. proot only intercepts system calls (a few microseconds each, measured by the CI).
#
#   mp-server ubuntu install     download + check Ubuntu 26.04.1, apt the build tools, build mp_server inside
#   mp-server ubuntu start       run the MP servers in Ubuntu (stops the Termux-native ones)
#   mp-server ubuntu stop        back to the Termux-native servers
#   mp-server ubuntu status      which side runs, Ubuntu version, UDP answer + local RTT of port 1922
#   mp-server ubuntu shell       a root shell in the phone's Ubuntu
#   mp-server ubuntu update      apt upgrade + newest server source + rebuild + restart
#   mp-server ubuntu ping [host] [port] [count]   UDP query round trip (default 127.0.0.1 1922 20)
#   mp-server ubuntu tunnel [on|off|status|log|samp on|samp off]   playit.gg UDP tunnel (nearest relay)
#   mp-server ubuntu broker [on|off|status]       mosquitto MQTT broker in Ubuntu (1883 / 8883)
#   mp-server ubuntu iso [dir]   download + check the Ubuntu 26.04.1 live-server amd64 ISO (for a PC)
#   mp-server ubuntu remove      delete the Ubuntu userland (server data stays)
# (mpadmin ubuntu ... and mp-ubuntu ... are the same commands.)
#
# Env: MP_UBUNTU_BACKEND=pd|proot (default: pd when proot-distro 5+ is there), MP_UBUNTU_NAME (mp-ubuntu),
#      MP_SRC_DIR (a wagu checkout to build from, for tests), MP_RAW (where the helper files come from).
set -u
VER=26.04.1
UNAME="${MP_UBUNTU_NAME:-mp-ubuntu}"
D="$HOME/mp-server"
U="$D/ubuntu"
SITE="https://mpsamp-open.github.io"
RAW="${MP_RAW:-https://raw.githubusercontent.com/JebetrexxMC/wagu/main}"
BASE_URL="https://cdimage.ubuntu.com/ubuntu-base/releases/26.04/release"
# SHA-256 of the official files (cdimage.ubuntu.com/ubuntu-base/releases/26.04/release/SHA256SUMS)
SHA_arm64=5a1906794ced63a71a8119c3f211ef5f0bbe0a243001b4bbd41fdf80c5b219fd
SHA_amd64=a496a960472ce474a59590b8987d3a1135d3cbef1991f3b1abe8cacfea8bf85a
PLAYIT_URL_BASE="https://github.com/JebetrexxMC/wagu/releases/download/playit-mp"
TERMUX=0; case "${PREFIX:-}" in *com.termux*) TERMUX=1;; esac
P="${PREFIX:-/usr}"
STORE="$([ $TERMUX = 1 ] && echo "$P/var/lib/mp-ubuntu" || echo "$HOME/.mp-ubuntu")"
RF="$STORE/rootfs"   # rootfs of the proot backend

say()  { printf '\033[1;36m[mp-ubuntu]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[mp-ubuntu]\033[0m %s\n' "$*"; }
die()  { printf '\033[1;31m[mp-ubuntu]\033[0m %s\n' "$*" >&2; exit 1; }
has()  { command -v "$1" >/dev/null 2>&1; }
pkgi() { if [ $TERMUX = 1 ]; then pkg install -y "$@" </dev/null >/dev/null 2>&1 || pkg install -y "$@" </dev/null; elif has apt-get; then sudo apt-get install -y -qq "$@" </dev/null >/dev/null; fi; }

arch() {
    case "$(uname -m)" in
        aarch64|arm64) echo arm64;; armv7l|armv8l|arm*) echo armhf;; x86_64|amd64) echo amd64;; *) uname -m;;
    esac
}
pd_major() { has proot-distro && proot-distro --version 2>/dev/null | grep -o '[0-9]\+' | head -1; }
backend() {
    if [ -n "${MP_UBUNTU_BACKEND:-}" ]; then echo "$MP_UBUNTU_BACKEND"; return; fi
    [ -f "$U/backend" ] && { cat "$U/backend"; return; }
    local m; m="$(pd_major)"; if [ -n "$m" ] && [ "$m" -ge 5 ]; then echo pd; else echo proot; fi
}
installed() {
    case "$(backend)" in
        pd) proot-distro list 2>/dev/null | grep -qw "$UNAME" ;;
        *)  [ -x "$RF/usr/bin/apt-get" ] ;;
    esac
}

# ub [-i] CMD... : run a command inside Ubuntu, working dir ~/mp-server (bound to the same path inside)
ub() {
    local tty=0; [ "${1:-}" = -i ] && { tty=1; shift; }
    mkdir -p "$U/run"
    local f="$U/run/cmd.$$.$RANDOM.sh"
    { echo 'export LANG=C.UTF-8 DEBIAN_FRONTEND=noninteractive'; printf 'cd %q 2>/dev/null || cd /root\n' "$D"
      printf 'rm -f %q\n' "$f"; printf 'exec'; printf ' %q' "$@"; echo; } > "$f"
    case "$(backend)" in
        pd)
            local b=(); [ $TERMUX = 1 ] || b=(--bind "$D:$D")     # Termux: the Termux home is bound by proot-distro itself
            if [ $tty = 1 ]; then proot-distro login "$UNAME" "${b[@]}" -- bash "$f"
            else exec_or proot-distro login "$UNAME" "${b[@]}" -- bash "$f"; fi ;;
        *)
            local b=(-b /dev -b /proc -b /sys -b "$D"); [ -d /sdcard ] && b+=(-b /sdcard)
            # Android forbids hard links (dpkg needs them): proot fakes them there; on Linux they just work
            local L2S=; [ $TERMUX = 1 ] && L2S=--link2symlink
            [ $TERMUX = 1 ] && [ -d "$P/tmp" ] && b+=(-b "$P/tmp:/tmp")
            exec_or env -i HOME=/root TERM="${TERM:-xterm}" PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
                PROOT_NO_SECCOMP="${PROOT_NO_SECCOMP:-}" PROOT_TMP_DIR="${TMPDIR:-/tmp}" \
                "$(command -v proot)" --kill-on-exit $L2S -0 -r "$RF" "${b[@]}" -w /root /bin/bash "$f" ;;
    esac
}
exec_or() { if [ "${UB_EXEC:-0}" = 1 ]; then exec "$@"; else "$@"; fi; }
ub_sh() { ub bash -c "$1"; }

fetch_rootfs() {   # -> path of the checked tarball
    local a f sum want
    a="$(arch)"; f="ubuntu-base-$VER-base-$a.tar.gz"
    mkdir -p "$STORE"
    want="$(curl -fsSL --retry 3 "$BASE_URL/SHA256SUMS" </dev/null | grep " \*\?$f\$" | cut -d' ' -f1)"
    local pin; pin="$(eval echo "\${SHA_$a:-}")"
    [ -n "$want" ] || want="$pin"
    [ -n "$want" ] || die "no SHA-256 for $f (cdimage.ubuntu.com not reachable?)"
    [ -n "$pin" ] && [ "$want" != "$pin" ] && warn "SHA256SUMS on cdimage differs from the one in this script (Ubuntu re-spun the tarball) - using cdimage's"
    if [ -f "$STORE/$f" ] && echo "$want  $STORE/$f" | sha256sum -c - >/dev/null 2>&1; then echo "$STORE/$f"; return; fi
    say "downloading Ubuntu Base $VER ($a, ~30 MB) from cdimage.ubuntu.com" >&2
    curl -fL --retry 5 -C - -o "$STORE/$f.part" "$BASE_URL/$f" </dev/null >&2 || die "download failed"
    sum="$(sha256sum "$STORE/$f.part" | cut -d' ' -f1)"
    [ "$sum" = "$want" ] || { rm -f "$STORE/$f.part"; die "SHA-256 mismatch ($sum, want $want) - run again"; }
    mv -f "$STORE/$f.part" "$STORE/$f"
    say "SHA-256 ok: $want" >&2
    echo "$STORE/$f"
}

install_userland() {
    local tb b; b="$(backend)"
    if [ $TERMUX = 1 ]; then
        say "Termux packages (proot-distro, proot, curl, python)"
        pkg update -y -o Dpkg::Options::=--force-confnew </dev/null >/dev/null 2>&1 || true
        pkgi proot-distro proot curl python
        [ -z "${MP_UBUNTU_BACKEND:-}" ] && [ ! -f "$U/backend" ] && b="$(backend)"
    else
        has proot || pkgi proot
    fi
    mkdir -p "$U"; echo "$b" > "$U/backend"
    if installed; then say "Ubuntu userland already there ($b)"; return 0; fi
    tb="$(fetch_rootfs)" || exit 1
    case "$b" in
        pd)
            say "installing it with proot-distro as '$UNAME'"
            proot-distro install "$tb" --name "$UNAME" </dev/null || die "proot-distro install failed" ;;
        *)
            has proot || die "proot is missing (pkg install proot)"
            say "unpacking it into $RF (proot)"
            rm -rf "$RF"; mkdir -p "$RF"
            proot --link2symlink -0 tar --no-same-owner -xzf "$tb" -C "$RF" --exclude='dev/*' 2>/dev/null \
                || tar --no-same-owner -xzf "$tb" -C "$RF" --exclude='dev/*' || die "unpack failed"
            mkdir -p "$RF/dev" "$RF/proc" "$RF/sys" "$RF/tmp" "$RF/root"; chmod 1777 "$RF/tmp" ;;
    esac
}

# first-time setup inside Ubuntu: DNS, apt as root in proot, build tools
prepare_inside() {
    say "inside Ubuntu: DNS, apt, build tools (g++ make python3) - a few minutes on the first run"
    ub_sh '
set -e
getent hosts archive.ubuntu.com >/dev/null 2>&1 || { rm -f /etc/resolv.conf; printf "nameserver 1.1.1.1\nnameserver 8.8.8.8\n" > /etc/resolv.conf; }
grep -q localhost /etc/hosts 2>/dev/null || printf "127.0.0.1 localhost\n::1 localhost\n" >> /etc/hosts
echo "APT::Sandbox::User \"root\";" > /etc/apt/apt.conf.d/01mp-proot
printf "path-exclude /usr/share/man/*\npath-exclude /usr/share/doc/*\npath-include /usr/share/doc/*/copyright\n" > /etc/dpkg/dpkg.cfg.d/01mp-nodoc
apt-get update -qq
apt-get install -y -qq --no-install-recommends ca-certificates curl git g++ make python3 openssl procps tzdata >/tmp/mp-apt.log 2>&1 || { tail -n 25 /tmp/mp-apt.log; exit 1; }
. /etc/os-release; echo "Ubuntu inside: $PRETTY_NAME ($(uname -m)), $(g++ --version | head -1)"
' || die "apt inside Ubuntu failed (check the internet, then run again)"
}

PARTS="server src/net third_party/mbedtls third_party/pawn-amx third_party/sqlite third_party/puff third_party/unrar third_party/omp-raknet"
get_source() {   # the server source tree -> $U/src (server/, src/net, third_party/ - what server/Makefile needs)
    rm -rf "$U/src.new"; mkdir -p "$U/src.new"
    if [ -n "${MP_SRC_DIR:-}" ]; then
        say "source: $MP_SRC_DIR"
        (cd "$MP_SRC_DIR" && tar --exclude=server/obj --exclude=server/mp_server -cf - $PARTS) | tar -xf - -C "$U/src.new" || die "copy of $MP_SRC_DIR failed"
    else
        say "getting the server source (github.com/JebetrexxMC/wagu: $PARTS)"
        if ! ub_sh "set -e; cd '$U'; rm -rf src.git; git clone -q --depth 1 --filter=blob:none --sparse https://github.com/JebetrexxMC/wagu src.git </dev/null
                    cd src.git; git sparse-checkout set $PARTS </dev/null; cd ..; for p in $PARTS; do mkdir -p src.new/\$(dirname \$p); cp -a src.git/\$p src.new/\$p; done; rm -rf src.git"; then
            warn "git failed - using the Termux copy ($D/src)"
            [ -f "$D/src/third_party/pawn-amx/amx.c" ] || die "no complete server source (run: mp-server update)"
            (cd "$D/src" && tar --exclude=server/obj --exclude=server/mp_server -cf - $PARTS) | tar -xf - -C "$U/src.new" || die "copy failed"
        fi
    fi
    [ -f "$U/src.new/server/Makefile" ] && [ -f "$U/src.new/third_party/pawn-amx/amx.c" ] || die "the server source is incomplete"
    rm -rf "$U/src"; mv "$U/src.new" "$U/src"
}

build_inside() {
    say "building mp_server inside Ubuntu (native $(arch), g++ -O2; the first build takes 5-15 min on a phone)"
    ub_sh "set -e; cd '$U/src/server'; make -s -j\$(nproc) CXX=g++ CC=gcc AR=ar >'$U/build.log' 2>&1 || { tail -n 30 '$U/build.log'; exit 1; }
           cp mp_server '$U/mp_server.new'; chmod 755 '$U/mp_server.new'; mv -f '$U/mp_server.new' '$U/mp_server'" || die "build failed (log: $U/build.log)"
    say "built: $U/mp_server"
}

mpserver() { if has mp-server; then mp-server "$@"; elif [ -x "$HOME/.local/bin/mp-server" ]; then "$HOME/.local/bin/mp-server" "$@"; else warn "mp-server is not installed: curl -fsSL $SITE/install.sh | bash"; return 1; fi; }

need_termux_server() {
    [ -f "$D/server.conf" ] && [ -x "$D/run.sh" ] && grep -q 'ubuntu/login.sh' "$D/run.sh" && return 0
    say "installing / updating the MP server runner first (mp-server, the Termux install)"
    if [ -n "${MP_INSTALL_SH:-}" ]; then bash "$MP_INSTALL_SH" </dev/null || die "install.sh failed"
    else curl -fsSL "$RAW/termux/install.sh" | bash || curl -fsSL "$SITE/install.sh" | bash || die "install.sh failed"; fi
}

write_login() {   # $U/login.sh CMD... = run CMD inside Ubuntu (used by run.sh for every mp_server start)
    local self; self="$(command -v mp-ubuntu 2>/dev/null || echo "$0")"
    cat > "$U/login.sh" <<EOF
#!$(command -v bash)
# generated by mp-ubuntu: runs a command inside the phone's Ubuntu 26.04 ($UNAME, backend in $U/backend)
export MP_UBUNTU_NAME="$UNAME" UB_EXEC=1
exec "$self" exec "\$@"
EOF
    chmod 755 "$U/login.sh"
}

cmd_install() {
    need_termux_server
    install_userland
    prepare_inside
    get_source
    build_inside
    write_login
    get_playit_helper >/dev/null 2>&1 || true
    say "Ubuntu $VER is ready. Start the servers in it:  mp-server ubuntu start   (back to Termux: mp-server ubuntu stop)"
}

cmd_start() {
    [ -x "$U/mp_server" ] || { say "not installed yet - installing"; cmd_install; }
    write_login
    say "switching the MP servers to Ubuntu (the Termux-native ones stop first: same ports)"
    mpserver stop >/dev/null 2>&1 || true
    echo ubuntu > "$D/mode"
    mpserver start
    extras_start
}
cmd_stop() {
    say "switching the MP servers back to Termux-native"
    tunnel_off quiet; broker_off quiet
    mpserver stop >/dev/null 2>&1 || true
    echo termux > "$D/mode"
    if [ "${1:-}" = all ]; then say "all stopped"; else mpserver start; fi
}

cmd_status() {
    local m; m="$(cat "$D/mode" 2>/dev/null || echo termux)"
    echo "MP servers run on: $m   (mp-server ubuntu start|stop to switch)"
    if installed; then
        echo "Ubuntu userland: $UNAME, backend $(backend), $(ub_sh '. /etc/os-release; echo "$PRETTY_NAME, $(uname -m)"' 2>/dev/null)"
    else echo "Ubuntu userland: not installed (mp-server ubuntu install)"; fi
    [ -x "$U/mp_server" ] && echo "Ubuntu mp_server: $U/mp_server ($(date -r "$U/mp_server" '+%F %T' 2>/dev/null))"
    mpserver status 2>/dev/null | sed -n '2,6p'
    . "$D/server.conf" 2>/dev/null
    cmd_ping 127.0.0.1 "${PORT:-1922}" 10 2>/dev/null | tail -n 2
    [ -f "$U/tunnel.on" ] && tunnel_status
    [ -f "$U/broker.on" ] && broker_status
}

# ---------------------------------------------------------------- UDP query probe (PKT_QUERY -> PKT_INFO)
probe_py() {
    cat > "$U/mp_probe.py" <<'PY'
#!/usr/bin/env python3
# MP UDP probe: PKT_QUERY (type 14 + uint32 time) -> PKT_INFO (type 15, proto, players, max, region, name)
# Prints each round trip and min / avg / max. Exit 0 = the server answered.
import socket, struct, sys, time
host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
port = int(sys.argv[2]) if len(sys.argv) > 2 else 1922
n = int(sys.argv[3]) if len(sys.argv) > 3 else 20
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.0)
rtts, info = [], None
for i in range(n):
    t = int(time.time() * 1000) & 0xFFFFFFFF
    t0 = time.perf_counter()
    s.sendto(struct.pack("<BI", 14, t), (host, port))
    try:
        while True:
            d, _ = s.recvfrom(4096)
            if d[:1] == b"\x0f" and len(d) >= 42 and struct.unpack("<I", d[1:5])[0] == t: break
        rtts.append((time.perf_counter() - t0) * 1000.0)
        proto, pl, mx, rg = struct.unpack("<HBBB", d[5:10]); info = (proto, pl, mx, rg, d[10:42].split(b"\0")[0].decode(errors="replace"))
    except socket.timeout:
        print("  #%d timeout" % (i + 1)); continue
    time.sleep(0.05)
if not rtts:
    print("no answer from %s:%d (UDP)" % (host, port)); sys.exit(1)
print("server: %r proto %d players %d/%d region %d" % (info[4], info[0], info[1], info[2], info[3]))
print("UDP %s:%d  %d/%d answered  rtt min %.3f avg %.3f max %.3f ms" % (host, port, len(rtts), n, min(rtts), sum(rtts) / len(rtts), max(rtts)))
PY
    chmod 755 "$U/mp_probe.py"
}
cmd_ping() {
    mkdir -p "$U"; probe_py
    local h="${1:-127.0.0.1}" p="${2:-1922}" n="${3:-20}"
    if has python3; then python3 "$U/mp_probe.py" "$h" "$p" "$n"   # Termux python: no proot in the measuring path
    elif installed; then ub python3 "$U/mp_probe.py" "$h" "$p" "$n"
    else die "needs python3 (pkg install python)"; fi
}

# ---------------------------------------------------------------- playit.gg tunnel (in Ubuntu: the agent is a glibc build)
get_playit_helper() {
    mkdir -p "$U/playit" "$U/playit-samp"
    if [ -n "${MP_SRC_DIR:-}" ] && [ -f "$MP_SRC_DIR/server/playit_agent.py" ]; then cp "$MP_SRC_DIR/server/playit_agent.py" "$U/playit/playit_agent.py"
    else curl -fsSL "$RAW/server/playit_agent.py" -o "$U/playit/playit_agent.py.new" </dev/null && mv -f "$U/playit/playit_agent.py.new" "$U/playit/playit_agent.py" \
         || cp "$U/src/server/playit_agent.py" "$U/playit/playit_agent.py" 2>/dev/null; fi
    [ -f "$U/playit/playit_agent.py" ] || return 1
    grep -q PLAYIT_KEEP_LOCAL "$U/playit/playit_agent.py" || { warn "playit_agent.py is too old for the phone (no PLAYIT_KEEP_LOCAL)"; return 1; }
    cp "$U/playit/playit_agent.py" "$U/playit-samp/playit_agent.py"
}
phone_id() { local m; m="$(getprop ro.product.model 2>/dev/null || hostname 2>/dev/null || echo phone)"; printf '%s-%s' "$m" "$(id -u)" | tr -c 'A-Za-z0-9_-' '_' | cut -c1-40; }
tunnel_loop() {   # tunnel_loop mp|samp (runs in the background, restarts the helper)
    local w="$1" dir port keep name noagent
    . "$D/server.conf"
    if [ "$w" = samp ]; then dir="$U/playit-samp"; port="${SAMP_PORT:-7777}"; keep=0; name="MP phone PC crossplay"; noagent=1
    else dir="$U/playit"; port="${PORT:-1922}"; keep=1; name="MP phone server"; noagent=0; fi
    echo $$ > "$dir/loop.pid"
    command -v termux-wake-lock >/dev/null && termux-wake-lock 2>/dev/null
    while [ -f "$U/tunnel.on" ] && { [ "$w" = mp ] || [ -f "$U/tunnel-samp.on" ]; }; do
        ub env OMP_DIR="$U/playit" OMP_PORT="$port" PLAYIT_BIN_URL="$PLAYIT_URL_BASE/mp-playitd-linux-$( [ "$(arch)" = amd64 ] && echo amd64 || echo aarch64)" \
            PLAYIT_TOPIC="${MP_PLAYIT_TOPIC_ROOT:-thirtyfox/mp5/playit-phone}/$(phone_id)/$w" PLAYIT_KEY_FILE="$U/playit/agent.key" PLAYIT_CLAIM_NOW=1 \
            PLAYIT_LINK_MIN=15 PLAYIT_KEEP_LOCAL=$keep PLAYIT_TUNNEL_NAME="$name" PLAYIT_NO_AGENT=$noagent \
            python3 -u "$dir/playit_agent.py" >> "$dir/helper.log" 2>&1
        tail -n 400 "$dir/helper.log" > "$dir/helper.log.t" 2>/dev/null && mv -f "$dir/helper.log.t" "$dir/helper.log"
        sleep 5
    done
    rm -f "$dir/loop.pid"
}
loop_up() { [ -f "$1/loop.pid" ] && kill -0 "$(cat "$1/loop.pid")" 2>/dev/null; }
tunnel_on() {
    [ -x "$U/mp_server" ] || die "mp-server ubuntu install first"
    get_playit_helper || die "could not get server/playit_agent.py"
    . "$D/server.conf"
    touch "$U/tunnel.on"
    local self; self="$(command -v mp-ubuntu 2>/dev/null || echo "$0")"
    loop_up "$U/playit" || nohup "$self" tunnel-loop mp </dev/null >/dev/null 2>&1 &
    if [ -f "$U/tunnel-samp.on" ]; then loop_up "$U/playit-samp" || nohup "$self" tunnel-loop samp </dev/null >/dev/null 2>&1 & fi
    say "playit tunnel starting (UDP ${PORT:-1922} -> nearest playit relay). First time: open the playit.gg claim link below."
    local i; for i in $(seq 1 20); do sleep 3; grep -qE '"addr": "[^"]+"|"claim_url": "http' "$U/playit/playit.json" 2>/dev/null && break; done
    tunnel_status
}
tunnel_off() {
    rm -f "$U/tunnel.on"
    local d; for d in "$U/playit" "$U/playit-samp"; do [ -f "$d/loop.pid" ] && kill "$(cat "$d/loop.pid")" 2>/dev/null; rm -f "$d/loop.pid"; done
    pkill -f "playit_agent.py" 2>/dev/null; pkill -f "playit-linux-amd64 --secret" 2>/dev/null
    [ "${1:-}" = quiet ] || say "playit tunnel stopped"
}
tunnel_status() {
    local f
    for f in "$U/playit/playit.json" "$U/playit-samp/playit.json"; do
        [ -f "$f" ] || continue
        python3 - "$f" <<'PY' 2>/dev/null || grep -E '"(state|addr|claim_url|note)"' "$f"
import json, sys
d = json.load(open(sys.argv[1])); w = "PC crossplay (SA-MP)" if "samp" in sys.argv[1] else "MP server"
print("playit %s: %s  port %s" % (w, d.get("state"), d.get("port")))
if d.get("addr"): print("  tunnel address (players join here): %s" % d["addr"])
if d.get("claim_url"): print("  link your playit.gg account (free): %s" % d["claim_url"])
if d.get("note"): print("  " + d["note"])
PY
    done
    [ -f "$U/playit/playit.json" ] || echo "playit tunnel: no status yet (log: mp-server ubuntu tunnel log)"
}
cmd_tunnel() {
    case "${1:-status}" in
        on) tunnel_on;; off) tunnel_off;; status) tunnel_status;;
        log) tail -n 40 "$U/playit/helper.log" "$U/playit/logs/playit.log" 2>/dev/null;;
        samp) case "${2:-on}" in on) touch "$U/tunnel-samp.on"; tunnel_on;; *) rm -f "$U/tunnel-samp.on"; [ -f "$U/playit-samp/loop.pid" ] && kill "$(cat "$U/playit-samp/loop.pid")"; rm -f "$U/playit-samp/playit.port"; say "PC crossplay tunnel off (mp-server restart: SA-MP back on SAMP_PORT)";; esac;;
        *) echo "mp-server ubuntu tunnel on|off|status|log|samp on|samp off";;
    esac
}

# ---------------------------------------------------------------- mosquitto broker in Ubuntu (like docs/termux-broker.sh)
broker_loop() {
    echo $$ > "$U/broker.pid"
    while [ -f "$U/broker.on" ]; do ub mosquitto -c "$U/mosquitto/mp.conf" >> "$U/mosquitto/run.log" 2>&1; sleep 2; done
    rm -f "$U/broker.pid"
}
broker_on() {
    installed || die "mp-server ubuntu install first"
    mkdir -p "$U/mosquitto"
    ub_sh "command -v mosquitto >/dev/null || apt-get install -y -qq mosquitto >/dev/null; mosquitto_passwd -c -b '$U/mosquitto/pw' mp '${MP_BROKER_PASS:-M6oehkIzqcJKSTalT8nL}'" || die "mosquitto install failed"
    printf 'listener 1883 0.0.0.0\nlistener 8883 0.0.0.0\nallow_anonymous false\npassword_file %s\npersistence false\nlog_dest file %s\n' "$U/mosquitto/pw" "$U/mosquitto/mosquitto.log" > "$U/mosquitto/mp.conf"
    # one broker on 1883: the Termux one (docs/termux-broker.sh) stops
    pkill -f mp-broker/loop.sh 2>/dev/null; pkill -x mosquitto 2>/dev/null; sleep 1
    touch "$U/broker.on"
    local self; self="$(command -v mp-ubuntu 2>/dev/null || echo "$0")"
    [ -f "$U/broker.pid" ] && kill -0 "$(cat "$U/broker.pid")" 2>/dev/null || nohup "$self" broker-loop </dev/null >/dev/null 2>&1 &
    sleep 3; broker_status
}
broker_off() { rm -f "$U/broker.on"; [ -f "$U/broker.pid" ] && kill "$(cat "$U/broker.pid")" 2>/dev/null; rm -f "$U/broker.pid"; pkill -f "mosquitto -c $U/mosquitto" 2>/dev/null; [ "${1:-}" = quiet ] || say "Ubuntu broker stopped (the Termux one: ~/mp-broker.sh start)"; }
broker_status() { if pgrep -f "mosquitto -c $U/mosquitto" >/dev/null; then echo "mosquitto (Ubuntu) running on 1883 / 8883, user mp"; else echo "mosquitto (Ubuntu) not running"; fi; }

extras_start() {   # after a phone restart / mp-server start: tunnel + broker come back when they were on
    [ "$(cat "$D/mode" 2>/dev/null)" = ubuntu ] || return 0
    local self; self="$(command -v mp-ubuntu 2>/dev/null || echo "$0")"
    [ -f "$U/tunnel.on" ] && { loop_up "$U/playit" || nohup "$self" tunnel-loop mp </dev/null >/dev/null 2>&1 & }
    [ -f "$U/tunnel.on" ] && [ -f "$U/tunnel-samp.on" ] && { loop_up "$U/playit-samp" || nohup "$self" tunnel-loop samp </dev/null >/dev/null 2>&1 & }
    [ -f "$U/broker.on" ] && { [ -f "$U/broker.pid" ] && kill -0 "$(cat "$U/broker.pid")" 2>/dev/null || nohup "$self" broker-loop </dev/null >/dev/null 2>&1 & }
    return 0
}

cmd_update() {
    installed || { cmd_install; return; }
    ub_sh 'apt-get update -qq && apt-get -y -qq upgrade >/dev/null && echo "apt upgrade done"' || warn "apt upgrade failed"
    get_source; build_inside; write_login; get_playit_helper >/dev/null 2>&1 || true
    [ "$(cat "$D/mode" 2>/dev/null)" = ubuntu ] && { mpserver restart; extras_start; }
}

cmd_iso() {
    local dir="${1:-$HOME/mp-iso}" free
    mkdir -p "$dir"
    cat <<'EOF'
Note: ubuntu-26.04.1-live-server-amd64.iso is for x86-64 PCs. A phone has an ARM CPU, so it cannot boot it;
running it in QEMU here would emulate every x86 instruction (10-50x slower) and the server ping would
suffer badly. The phone's real Ubuntu is the arm64 one above (mp-server ubuntu install).
This downloads + checks the ISO so you can copy it to a PC / USB stick (docker/iso/make_usb.sh builds a
stick that installs Ubuntu + the MP server + the broker by itself).
EOF
    free="$(df -Pk "$dir" | awk 'NR==2{print int($4/1024/1024)}')"
    [ "${free:-0}" -ge 6 ] || die "needs ~6 GB free in $dir (has ${free} GB)"
    curl -fsSL "$RAW/docker/iso/get_iso.sh" -o "$dir/get_iso.sh" </dev/null || die "download of get_iso.sh failed"
    (cd "$dir" && bash ./get_iso.sh) || die "ISO download failed"
    [ $TERMUX = 1 ] && [ -d "$HOME/storage/downloads" ] && say "copy to Downloads:  cp $dir/*.iso ~/storage/downloads/"
}

cmd_remove() {
    cmd_stop all
    case "$(backend)" in pd) proot-distro remove "$UNAME" </dev/null;; *) chmod -R u+w "$RF" 2>/dev/null; rm -rf "$RF";; esac
    rm -rf "$U/src" "$U/mp_server" "$U/backend" "$U/login.sh"; say "Ubuntu userland removed (server data in $D kept)"
}

case "${1:-status}" in
    install) cmd_install;;
    start) cmd_start;;
    stop) cmd_stop "${2:-}";;
    restart) mpserver restart; extras_start;;
    status) cmd_status;;
    shell|login) installed || die "mp-server ubuntu install first"; ub -i bash -l;;
    exec) shift; ub "$@";;
    update) cmd_update;;
    rebuild) get_source; build_inside;;
    ping) shift; cmd_ping "$@";;
    tunnel) shift; cmd_tunnel "$@";;
    tunnel-loop) tunnel_loop "${2:-mp}";;
    broker) case "${2:-status}" in on) broker_on;; off) broker_off;; *) broker_status;; esac;;
    broker-loop) broker_loop;;
    extras-start) extras_start;;
    iso) shift; cmd_iso "$@";;
    remove) cmd_remove;;
    *) sed -n '2,28p' "$0";;
esac
