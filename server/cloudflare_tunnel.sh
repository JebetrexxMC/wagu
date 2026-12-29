#!/usr/bin/env bash
# 5.02.60: optional Cloudflare Tunnel (cloudflared) next to playit / frp, run by mp-247-servers.yml.
# It gives the 24/7 runner a FIXED private address on Cloudflare's network: 10.77.0.1
# (a dummy network card on the runner, so the address never changes between shifts).
# Players who run the free "Cloudflare One" app (WARP, Android / iOS / PC) logged in to our Zero Trust team
# join the open.mp crossplay server at 10.77.0.1:7778 (PC) or 10.77.0.1:7780 (phones) - over Wi-Fi,
# mobile data or LAN, no open port, no playit needed.
# NOTE: Cloudflare does not move the server. The runner is still in a GitHub data centre (US / EU), so the
# ping from the Philippines stays about the same as the distance (~180-250 ms to the US). See
# docs/CLOUDFLARE_TUTORIAL.md. A ~50 ms ping needs a server in Asia (Singapore / Manila VPS).
#
#   ./cloudflare_tunnel.sh start    set up 10.77.0.1, download cloudflared, run the tunnel (needs CF_TUNNEL_TOKEN)
#   ./cloudflare_tunnel.sh status   print whether the tunnel is connected
#   ./cloudflare_tunnel.sh stop
#
# Env: CF_TUNNEL_TOKEN (secret, from dash.cloudflare.com > Zero Trust > Networks > Tunnels > your tunnel)
#      CF_TUNNEL_IP (default 10.77.0.1) - must match the "CIDR route" added to the tunnel (10.77.0.1/32)
#      CLOUDFLARE (variable): off = never start it
cd "$(dirname "$0")" || exit 1
mkdir -p logs
IP="${CF_TUNNEL_IP:-10.77.0.1}"
BIN="$PWD/cloudflared"
PIDF=logs/cloudflared.pid

running() { [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null; }

case "${1:-start}" in
  start)
    [ "${CLOUDFLARE:-auto}" = off ] && { echo "cloudflare: off (variable CLOUDFLARE)"; exit 0; }
    [ -n "${CF_TUNNEL_TOKEN:-}" ] || { echo "cloudflare: no CF_TUNNEL_TOKEN secret - skipped"; exit 0; }
    running && exit 0
    # fixed address on the runner: the servers listen on 0.0.0.0, so they answer on 10.77.0.1 too
    if ! ip -4 addr show 2>/dev/null | grep -q " $IP/"; then
      sudo ip link add mpcf0 type dummy 2>/dev/null || true
      sudo ip addr add "$IP/32" dev mpcf0 2>/dev/null || true
      sudo ip link set mpcf0 up 2>/dev/null || true
    fi
    if [ ! -x "$BIN" ]; then
      curl -fsSL -o "$BIN" https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-amd64 \
        && chmod +x "$BIN" || { echo "cloudflare: download failed"; exit 0; }
    fi
    # the token goes through the environment (TUNNEL_TOKEN), never on the command line / in the log
    TUNNEL_TOKEN="$CF_TUNNEL_TOKEN" nohup "$BIN" tunnel --no-autoupdate --protocol quic --metrics 127.0.0.1:20241 run \
      > logs/cloudflared.log 2>&1 &
    echo $! > "$PIDF"
    PORT=$(grep -xE '[0-9]{2,5}' playit.port 2>/dev/null || echo "${OMP_PORT:-7778}")
    echo "cloudflare: tunnel started - players with the Cloudflare One app join $IP:$PORT (PC) / $IP:${OMP_MOBILE_PORT:-7780} (phones)"
    ;;
  status)
    if running; then
      n=$(curl -fs 127.0.0.1:20241/metrics 2>/dev/null | awk '/^cloudflared_tunnel_ha_connections /{print $2}')
      c=$(grep -o 'location=[a-z]*' logs/cloudflared.log 2>/dev/null | sed 's/location=//' | sort -u | tr 'a-z\n' 'A-Z ' | sed 's/ $//')
      echo "cloudflare: running, ${n:-?} edge connections ($IP)${c:+ via $c}"   # NetWire 1.5: which Cloudflare cities
    else echo "cloudflare: not running"; fi
    ;;
  stop)
    running && kill "$(cat "$PIDF")" 2>/dev/null; rm -f "$PIDF"; echo "cloudflare: stopped"
    ;;
esac
exit 0
