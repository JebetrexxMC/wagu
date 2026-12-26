#!/data/data/com.termux/files/usr/bin/bash
# MP 5.02.99 CI (.github/workflows/termux-ubuntu.yml): runs inside the termux/termux-docker:aarch64 image on an
# arm64 runner = a Termux like on the phone. Installs the Termux MP server (termux/install.sh), then the real
# Ubuntu 26.04.1 arm64 (termux/ubuntu.sh), builds mp_server inside Ubuntu, switches to it and checks that it
# answers on UDP 1922, with the round trip measured on both sides. Repo at /repo, results to /out.
#   BACKEND=pd|proot
set -u
export MP_UBUNTU_BACKEND="${BACKEND:-pd}" MP_SRC_DIR=/repo MP_UBUNTU_SH=/repo/termux/ubuntu.sh MP_INSTALL_SH=/repo/termux/install.sh
export MP_PLAYIT_TOPIC_ROOT=thirtyfox/mp5-ci/playit-phone
OUT=/out; mkdir -p "$OUT" 2>/dev/null || OUT="$HOME/out"; S="$OUT/summary-$MP_UBUNTU_BACKEND.md"
D="$HOME/mp-server"
step() { printf '\n\033[1;35m===== %s\033[0m\n' "$*"; }
fail() { echo "FAIL: $*"; echo "| result | FAIL: $* |" >> "$S"; tail -n 40 "$D/server.log" 2>/dev/null; exit 1; }
echo "## Termux -> Ubuntu 26.04 ($MP_UBUNTU_BACKEND backend, $(uname -m))" > "$S"; echo "| check | result |" >> "$S"; echo "|---|---|" >> "$S"
row() { echo "| $1 | $2 |" >> "$S"; echo "  -> $1: $2"; }

step "Termux packages"
# CI only: the main Termux repo, not a random mirror (one was half-synced in a run: "File has unexpected size")
[ -f "$PREFIX/etc/termux/mirrors/default" ] && ln -sf "$PREFIX/etc/termux/mirrors/default" "$PREFIX/etc/termux/chosen_mirrors"
echo "deb https://packages-cf.termux.dev/apt/termux-main stable main" > "$PREFIX/etc/apt/sources.list"
pkg update -y -o Dpkg::Options::=--force-confnew >/dev/null 2>&1 || true
pkg install -y python procps >/dev/null 2>&1 || pkg install -y python procps
row "Termux" "$(cat "$PREFIX/etc/motd" 2>/dev/null | grep -m1 -o 'Termux' || echo Termux) $(uname -m), $(python3 --version)"

step "test settings: not listed in the internet lobby, only the main server"
mkdir -p "$D"
cat > "$D/server.conf" <<'EOF'
NAME="MP CI test"
PORT=1922
MAX_PLAYERS=100
REGION=Asia
PASSWORD=
ICON=0
SERVER_LANG=English
ADMIN=Server
RUN_BCW=0
RUN_MW3=0
RUN_RP=0
SAMP_PORT=7777
EXTRA_ARGS="--no-online --no-announce"
EOF
(cd /repo && tar -czf "$HOME/src.tar.gz" server src/net third_party/mbedtls third_party/pawn-amx third_party/sqlite third_party/puff third_party/unrar third_party/omp-raknet)

step "1. Termux-native server (termux/install.sh)"
t0=$(date +%s); MP_SRC_TARBALL="$HOME/src.tar.gz" bash /repo/termux/install.sh </dev/null || fail "install.sh"
row "Termux-native build + start" "$(( $(date +%s) - t0 )) s"
sleep 4
r=$(mp-ubuntu ping 127.0.0.1 1922 100) || fail "Termux-native mp_server does not answer on UDP 1922"
echo "$r"; row "Termux-native mp_server, UDP 1922" "$(echo "$r" | tail -1)"

step "2. Ubuntu 26.04.1 install (mp-server ubuntu install)"
t0=$(date +%s); mp-server ubuntu install </dev/null || fail "mp-server ubuntu install"
row "Ubuntu install + apt + build inside" "$(( $(date +%s) - t0 )) s"
osr=$(mp-ubuntu exec bash -c '. /etc/os-release; echo "$PRETTY_NAME, $(uname -m), $(ldd --version | head -1)"') || fail "exec in Ubuntu"
row "inside" "$osr"
echo "$osr" | grep -q "26.04" || fail "not Ubuntu 26.04: $osr"
bin=$(mp-ubuntu exec bash -c 'od -An -tx1 -j18 -N2 ubuntu/mp_server | tr -d " "; ldd ubuntu/mp_server | grep -o "/[^ ]*libc.so.6"')
row "ubuntu/mp_server" "ELF machine $(echo "$bin" | head -1) (b700 = aarch64), $(echo "$bin" | tail -1)"

step "3. switch to Ubuntu (mp-server ubuntu start)"
mp-server ubuntu start </dev/null || fail "mp-server ubuntu start"
sleep 6
grep -q "starting mp_server (ubuntu)" "$D/server.log" || fail "the runner did not start the Ubuntu mp_server"
pgrep -f "^\./mp_server 1922" >/dev/null && fail "the Termux-native mp_server is still running (two servers on 1922)"
r=$(mp-ubuntu ping 127.0.0.1 1922 200) || fail "the Ubuntu mp_server does not answer on UDP 1922"
echo "$r"; row "Ubuntu mp_server, UDP 1922 (probe from Termux)" "$(echo "$r" | tail -1)"
r=$(mp-ubuntu exec python3 ubuntu/mp_probe.py 127.0.0.1 1922 100) && row "probe from inside Ubuntu" "$(echo "$r" | tail -1)"
mp-server status | tee -a "$OUT/status.txt"

step "4. crash -> the runner restarts it (in Ubuntu)"
pkill -f "ubuntu/mp_server 1922" ; sleep 7
r=$(mp-ubuntu ping 127.0.0.1 1922 20) || fail "not back after a crash"
row "restart after kill" "back: $(echo "$r" | tail -1)"

step "5. playit tunnel helper (agent download + run in Ubuntu; no playit account in CI)"
mp-server ubuntu tunnel on </dev/null; sleep 20; mp-ubuntu tunnel status
pv=$(mp-ubuntu exec bash -c 'B=ubuntu/playit/playit-linux-amd64; [ -x "$B" ] || { curl -fsSL https://github.com/JebetrexxMC/wagu/releases/download/playit-mp/mp-playitd-linux-aarch64 -o /tmp/playitd && chmod +x /tmp/playitd && B=/tmp/playitd; }; od -An -tx1 -j18 -N2 "$B" | tr -d " "; "$B" --help 2>&1 | head -1')
if [ "$(echo "$pv" | head -1)" = b700 ] && [ -n "$(echo "$pv" | sed -n 2p)" ]; then a="arm64 playitd runs in Ubuntu ($(echo "$pv" | sed -n 2p))"; else a="playitd check failed: $pv"; fi
c=$(grep -o '"claim_url": "[^"]*"' "$D/ubuntu/playit/playit.json" 2>/dev/null | cut -d'"' -f4)
row "playit tunnel" "$a; claim link made: ${c:-none} (an account link is needed for the address)"
mp-server ubuntu tunnel off </dev/null

step "6. back to Termux-native (mp-server ubuntu stop)"
mp-server ubuntu stop </dev/null; sleep 5
tail -n 1 "$D/server.log" | grep -q "(termux)" || grep "starting mp_server" "$D/server.log" | tail -2
r=$(mp-ubuntu ping 127.0.0.1 1922 20) || fail "Termux-native server not back"
row "back on Termux-native" "$(echo "$r" | tail -1)"
mp-server stop
row "result" "PASS"
cat "$S"
