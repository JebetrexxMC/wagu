#!/usr/bin/env bash
# NetWire 1.5 - Cloudflare home lane: the home broker + featured servers behind Converge CGNAT, reached by players
# on the Cloudflare One (WARP) app through Cloudflare's nearest city (Manila / Singapore for Asia) - no VPS, no port
# forward. The 24/7 GitHub runner already has 10.77.0.1 (server/cloudflare_tunnel.sh, secret CF_TUNNEL_TOKEN);
# the home box gets 10.77.0.2 from a SECOND tunnel. The mod already uses any 10.77.0.x host it finds in the
# lobby listing ("^ip", src/net/online.cpp), so nothing changes in the game.
#
#   home box (Linux PC / Pi, root)    CF_HOME_TOKEN=eyJ... mp-cloudflare.sh home   -> 10.77.0.2 via Cloudflare, systemd
#   any box running a tunnel          mp-cloudflare.sh check   -> which Cloudflare cities the tunnel uses + ping to them
#                                     mp-cloudflare.sh status | off
#   phone host (Termux)               no script: the Cloudflare One app gives the phone 100.96.x.x (WARP-to-WARP)
#
# Do NOT reuse CF_TUNNEL_TOKEN here: that tunnel routes 10.77.0.1 to the runner; a 2nd copy at home would get
# half of the runner's players. Make a new tunnel "mp-home" with the private network 10.77.0.2/32 (README.md).
# Ping = player -> nearest Cloudflare city -> Cloudflare backbone -> the city the home tunnel uses -> home.
# Both in Manila: about the same as a direct PH connection. The token is kept in /etc/mp-cloudflare.env (0600).
set -euo pipefail
IP="${CF_HOME_IP:-10.77.0.2}"
ENV=/etc/mp-cloudflare.env; [ -r "$ENV" ] && . "$ENV"
BIN=/usr/local/bin/cloudflared
METRICS=127.0.0.1:20242
LOG=/var/log/mp-cloudflared.log
die() { echo "mp-cloudflare: $*" >&2; exit 1; }
root() { [ "$(id -u)" = 0 ] || die "run as root (sudo)"; }
arch() { case "$(uname -m)" in x86_64) echo amd64;; aarch64|arm64) echo arm64;; armv7l|armv6l) echo arm;; i?86) echo 386;; *) die "unknown CPU $(uname -m)";; esac; }
install_cf() {
  command -v cloudflared >/dev/null && { BIN=$(command -v cloudflared); return; }
  echo "installing cloudflared ($(arch))..."
  curl -fsSL -o "$BIN.tmp" "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-$(arch)"
  chmod 755 "$BIN.tmp"; mv "$BIN.tmp" "$BIN"; "$BIN" --version
}
addr_up() {   # fixed address on a dummy card: the broker / servers listen on 0.0.0.0 so they answer on it too
  ip -4 addr show 2>/dev/null | grep -q " $IP/" && return
  ip link add mpcf0 type dummy 2>/dev/null || true
  ip addr add "$IP/32" dev mpcf0 2>/dev/null || true
  ip link set mpcf0 up
}
cities() {   # IATA codes of the Cloudflare data centres the tunnel is connected to
  { grep -ho 'location=[a-z]*[0-9]*' "$LOG" 2>/dev/null; journalctl -u mp-cloudflared --no-pager -n 400 2>/dev/null | grep -o 'location=[a-z]*[0-9]*'; true; } \
    | sed 's/location=//; s/[0-9]*$//' | sort | uniq -c | awk '{printf "%s%s(x%s)", (NR>1?" ":""), toupper($2), $1}'
}
asia() { case "$1" in *MNL*|*SIN*|*HKG*|*NRT*|*KIX*|*TPE*|*ICN*|*BKK*|*KUL*|*CGK*|*SGN*|*HAN*|*CEB*|*CRK*|*DVO*|*MFM*) return 0;; esac; return 1; }

case "${1:-}" in
  home)
    root; [ -n "${2:-}" ] && CF_HOME_TOKEN="$2"
    [ -n "${CF_HOME_TOKEN:-}" ] || die "set CF_HOME_TOKEN=eyJ... (token of the NEW tunnel 'mp-home', see README.md)"
    [[ "$CF_HOME_TOKEN" == eyJ* ]] || die "the tunnel token starts with eyJ (copy only the part after --token)"
    install_cf; addr_up
    umask 077; printf 'CF_HOME_TOKEN=%s\nCF_HOME_IP=%s\n' "$CF_HOME_TOKEN" "$IP" > "$ENV"; umask 022
    SELF="$(readlink -f "$0")"; [ "$SELF" = /usr/local/sbin/mp-cloudflare ] || install -m 755 "$SELF" /usr/local/sbin/mp-cloudflare
    cat > /etc/systemd/system/mp-cloudflared.service <<UNIT
[Unit]
Description=MP Cloudflare home lane (tunnel mp-home, $IP)
After=network-online.target
Wants=network-online.target
[Service]
EnvironmentFile=$ENV
ExecStartPre=/usr/local/sbin/mp-cloudflare addr
ExecStart=/bin/sh -c 'TUNNEL_TOKEN="\$CF_HOME_TOKEN" exec $BIN tunnel --no-autoupdate --protocol auto --metrics $METRICS --logfile $LOG run'
Restart=always
RestartSec=5
[Install]
WantedBy=multi-user.target
UNIT
    systemctl daemon-reload; systemctl enable --now mp-cloudflared >/dev/null; systemctl restart mp-cloudflared
    for _ in $(seq 1 20); do n=$(curl -fs "http://$METRICS/metrics" 2>/dev/null | awk '/^cloudflared_tunnel_ha_connections /{print $2}'); [ "${n:-0}" -ge 1 ] 2>/dev/null && break; sleep 1; done
    echo "home lane up: $IP via Cloudflare, ${n:-0} edge connections"
    echo "players on the Cloudflare One app (team wagu-mp, split tunnel 10.77.0.0/24) reach: broker $IP:1883, MP $IP:1922, open.mp $IP:7777"
    sleep 3; "$0" check || true ;;
  addr) addr_up ;;
  check)
    c=$(cities); [ -n "$c" ] || { echo "no tunnel connections in the log yet (mp-cloudflare.sh status)"; exit 1; }
    echo "Cloudflare cities this tunnel uses: $c"
    if asia "$c"; then echo "good: an Asia city - Asia players on the app stay inside Asia"
    else echo "the tunnel lands outside Asia: Asia players get that distance added (check the ISP route / try --protocol http2)"; fi
    t=$(curl -so /dev/null -w '%{time_connect}' --max-time 4 https://1.1.1.1/cdn-cgi/trace 2>/dev/null || echo 0)
    awk -v t="$t" 'BEGIN{ if (t > 0) printf "  TCP connect to the nearest Cloudflare (1.1.1.1): %.0f ms\n", t*1000 }'
    curl -fs https://1.1.1.1/cdn-cgi/trace 2>/dev/null | sed -n 's/^colo=/  this box is served by Cloudflare: /p' ;;
  status)
    systemctl is-active mp-cloudflared 2>/dev/null | sed 's/^/service: /' || true
    n=$(curl -fs "http://$METRICS/metrics" 2>/dev/null | awk '/^cloudflared_tunnel_ha_connections /{print $2}')
    echo "edge connections: ${n:-0}  address: $(ip -4 addr show mpcf0 2>/dev/null | awk '/inet /{print $2}' || echo none)"
    c=$(cities); [ -n "$c" ] && echo "cities: $c" || true ;;
  off) root; systemctl disable --now mp-cloudflared 2>/dev/null || true; ip link del mpcf0 2>/dev/null || true
       echo "MP Cloudflare home lane off (token kept in $ENV - delete it to forget)" ;;
  *) sed -n '2,18p' "$0" ;;
esac
