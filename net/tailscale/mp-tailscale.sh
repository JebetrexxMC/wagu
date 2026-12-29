#!/usr/bin/env bash
# NetWire 1.5 - Tailscale lane for MP: the home broker + featured 24/7 servers behind Converge (or any) CGNAT,
# reached through a VPS near the players (Singapore / Manila for Asia) over Tailscale instead of a hand-made
# WireGuard tunnel. Same idea as net/cgnat/mp-gateway.sh, but: no keys to copy, no UDP port to open on either
# side (Tailscale punches through CGNAT), Tailscale SSH to every box (`tailscale set --ssh`, then `ssh <name>`).
#
#   home box (Linux PC / Pi behind CGNAT)      mp-tailscale.sh home            -> joins the tailnet as mp-home, SSH on
#   phone broker (Termux)                      install the Tailscale Android app, log in, keep it on (no root needed)
#   VPS with a public IP, near the players     mp-tailscale.sh gateway [mp-home] -> DNATs the MP ports to the home box
#   no VPS? broker only (TCP)                  mp-tailscale.sh funnel          -> mqtts://<home>.<tailnet>.ts.net:8443
#   any box                                    mp-tailscale.sh status | ping [name] | off
#
# Env: TS_AUTHKEY (tskey-auth-..., optional: log in without the browser), TS_HOSTNAME, GW_TCP, GW_UDP.
# Ping = player -> VPS + VPS -> home. Tailscale is WireGuard underneath: on a direct path it adds no delay over
# mp-gateway.sh. If `mp-tailscale.sh ping` says "via DERP", the path is relayed and slower - keep the VPS and the
# home box on UDP-friendly networks. The VPS must be NEAR THE PLAYERS: a Frankfurt box for Asia players adds
# ~150 ms each way. Game UDP (direct path 1922-1932, servers 7777-7780) needs the gateway; Funnel is TCP only.
set -euo pipefail
TCP_PORTS="${GW_TCP:-1883 8883 8884}"             # MQTT, MQTT TLS, website WSS
UDP_PORTS="${GW_UDP:-1922:1932 1939 7777:7780}"   # MP direct UDP, udp-bench echo, featured open.mp / SA-MP servers
ENV=/etc/mp-tailscale.env; [ -r "$ENV" ] && . "$ENV"
SELF="$(readlink -f "$0")"
die() { echo "mp-tailscale: $*" >&2; exit 1; }
root() { [ "$(id -u)" = 0 ] || die "run as root (sudo)"; }
install_ts() {
  command -v tailscale >/dev/null || { echo "installing Tailscale..."; curl -fsSL https://tailscale.com/install.sh | sh; }
  systemctl enable --now tailscaled >/dev/null 2>&1 || true
}
up() {   # $1 = hostname
  local a=(--ssh --hostname "${TS_HOSTNAME:-$1}" --accept-dns=false)
  [ -n "${TS_AUTHKEY:-}" ] && a+=(--auth-key "$TS_AUTHKEY")
  tailscale up "${a[@]}" || tailscale set --ssh --hostname "${TS_HOSTNAME:-$1}"
  tailscale set --ssh
}
ts_ip() { tailscale ip -4 "$1" 2>/dev/null | head -1; }
pickipt() { IPT=iptables; $IPT -w -t nat -L -n >/dev/null 2>&1 || IPT=iptables-legacy
            $IPT -w -t nat -L -n >/dev/null 2>&1 || die "iptables not working (apt install iptables)"; }
ipt() { $IPT -w "$@"; }
pubif() { ip -4 route get 1.1.1.1 | sed -n 's/.* dev \([^ ]*\).*/\1/p'; }
pubip() { curl -fsS4 --max-time 6 https://api.ipify.org 2>/dev/null || echo "<VPS_IP>"; }

rules() {   # $1 up|down ; HOME_TS from $ENV
  pickipt; local o; o=$(pubif)
  for spec in "nat MPTS_PRE PREROUTING" "nat MPTS_POST POSTROUTING" "filter MPTS_FWD FORWARD" "filter MPTS_DOWN NONE" "mangle MPTS_MSS FORWARD"; do
    set -- $spec
    ipt -t "$1" -S "$3" 2>/dev/null | grep -- "-j $2\$" | sed 's/^-A //' | while read -r r; do eval "ipt -t $1 -D $r"; done || true
    ipt -t "$1" -F "$2" 2>/dev/null || true; ipt -t "$1" -X "$2" 2>/dev/null || true
  done
  [ "${MODE:-up}" = down ] && { echo "gateway rules removed"; return; }
  [ -n "${HOME_TS:-}" ] || die "no home address (run: mp-tailscale.sh gateway <home-name>)"
  sysctl -qw net.ipv4.ip_forward=1
  ipt -t nat -N MPTS_PRE; ipt -t nat -A PREROUTING -i "$o" -j MPTS_PRE
  for p in $TCP_PORTS; do ipt -t nat -A MPTS_PRE -p tcp --dport "$p" -j DNAT --to-destination "$HOME_TS"; done
  for p in $UDP_PORTS; do ipt -t nat -A MPTS_PRE -p udp --dport "$p" -j DNAT --to-destination "$HOME_TS"; done
  # Tailscale only accepts packets from tailnet addresses: masquerade to the VPS's 100.x address
  ipt -t nat -N MPTS_POST; ipt -t nat -A POSTROUTING -j MPTS_POST; ipt -t nat -A MPTS_POST -o tailscale0 -d "$HOME_TS" -j MASQUERADE
  ipt -N MPTS_FWD; ipt -I FORWARD 1 -j MPTS_FWD; ipt -N MPTS_DOWN; ipt -A MPTS_FWD -j MPTS_DOWN
  ipt -A MPTS_FWD -i "$o" -o tailscale0 -d "$HOME_TS" -j ACCEPT
  ipt -A MPTS_FWD -i tailscale0 -o "$o" -s "$HOME_TS" -j ACCEPT
  ipt -t mangle -N MPTS_MSS; ipt -t mangle -A FORWARD -j MPTS_MSS
  ipt -t mangle -A MPTS_MSS -o tailscale0 -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || true
  echo "gateway up: $o tcp[$TCP_PORTS] udp[$UDP_PORTS] -> $HOME_TS over Tailscale (servers see the VPS tailnet IP)"
}

health() {   # home offline -> refuse at once so the game falls back to the public lobby (like mp-gateway.sh)
  pickipt; ipt -L MPTS_DOWN -n >/dev/null 2>&1 || { echo "no gateway rules"; return 1; }
  local st=down have; tailscale ping -c 1 --timeout 3s "$HOME_TS" >/dev/null 2>&1 && st=up; st="${GW_FORCE:-$st}"
  have=$(ipt -S MPTS_DOWN | grep -c '^-A' || true)
  if [ $st = down ] && [ "$have" = 0 ]; then
    ipt -A MPTS_DOWN -o tailscale0 -p tcp -j REJECT --reject-with tcp-reset
    ipt -A MPTS_DOWN -o tailscale0 -p udp -j REJECT --reject-with icmp-port-unreachable
    logger -t mp-tailscale "home offline - refusing, players use the public lobby" 2>/dev/null || true
  elif [ $st = up ] && [ "$have" != 0 ]; then ipt -F MPTS_DOWN; logger -t mp-tailscale "home back online" 2>/dev/null || true; fi
  echo "home $st"
}

case "${1:-}" in
  home)
    root; install_ts; up mp-home
    echo "home box on the tailnet: $(tailscale ip -4 | head -1)  (SSH: ssh $(tailscale status --self --json 2>/dev/null | sed -n 's/.*"HostName": *"\([^"]*\)".*/\1/p' | head -1 || echo mp-home))"
    echo "keep the broker + servers listening on 0.0.0.0 (the MP kit does). On the Asia VPS run:"
    echo "  sudo bash mp-tailscale.sh gateway ${TS_HOSTNAME:-mp-home}" ;;
  gateway)
    root; install_ts; up mp-gw-asia; command -v iptables >/dev/null || { apt-get update -qq && apt-get install -y -qq iptables; }
    H="${2:-mp-home}"; HOME_TS=$(ts_ip "$H"); [ -n "$HOME_TS" ] || HOME_TS="$H"
    [[ "$HOME_TS" =~ ^100\. ]] || die "can't find '$H' on the tailnet (is the home box / phone app on and logged in to the same tailnet?)"
    printf 'HOME_TS=%s\nGW_TCP="%s"\nGW_UDP="%s"\n' "$HOME_TS" "$TCP_PORTS" "$UDP_PORTS" > "$ENV"
    [ "$SELF" = /usr/local/sbin/mp-tailscale ] || install -m 755 "$SELF" /usr/local/sbin/mp-tailscale
    printf '[Unit]\nDescription=MP Tailscale gateway rules\nAfter=tailscaled.service network-online.target\nWants=tailscaled.service\n[Service]\nType=oneshot\nRemainAfterExit=yes\nExecStart=/usr/local/sbin/mp-tailscale rules\nExecStop=/usr/bin/env MODE=down /usr/local/sbin/mp-tailscale rules\n[Install]\nWantedBy=multi-user.target\n' > /etc/systemd/system/mp-tailscale.service
    printf '[Unit]\nDescription=MP Tailscale gateway: home online check\n[Service]\nType=oneshot\nExecStart=/usr/local/sbin/mp-tailscale health\n' > /etc/systemd/system/mp-tailscale-health.service
    printf '[Unit]\nDescription=MP Tailscale gateway: home check every 20 s\n[Timer]\nOnBootSec=40s\nOnUnitActiveSec=20s\nAccuracySec=2s\n[Install]\nWantedBy=timers.target\n' > /etc/systemd/system/mp-tailscale-health.timer
    systemctl daemon-reload; systemctl enable --now mp-tailscale.service mp-tailscale-health.timer >/dev/null
    systemctl restart mp-tailscale.service
    echo "open in the VPS provider firewall: TCP $TCP_PORTS, UDP ${UDP_PORTS//:/-} (Tailscale itself needs nothing open)"
    echo "point the region name at this VPS:  bash ../cgnat/duckdns-mp.sh pin $(pubip)"
    tailscale ping -c 3 "$HOME_TS" || true ;;
  rules) MODE="${2:-${MODE:-up}}" rules ;;
  health) health ;;
  funnel)   # broker only, no VPS: Tailscale Funnel = public TCP on 443/8443/10000 (no UDP, so no direct path / game UDP)
    root; install_ts; up "${TS_HOSTNAME:-mp-home}"
    tailscale funnel --bg --yes --tls-terminated-tcp=8443 tcp://127.0.0.1:1883
    N=$(tailscale status --self --json | sed -n 's/.*"DNSName": *"\([^"]*\)\.".*/\1/p' | head -1)
    echo "broker on the internet: mqtts://$N:8443 (TLS by Tailscale, plain MQTT 1883 behind it)"
    echo "for a region in regions.txt / broker.txt add:  host=mqtts://$N:8443"
    echo "off: tailscale funnel --tls-terminated-tcp=8443 off" ;;
  ping) tailscale ping -c 5 "${2:-mp-home}" ;;
  status)
    tailscale status 2>/dev/null | head -20 || echo "tailscale not running"
    [ -n "${HOME_TS:-}" ] && { health | sed 's/^/  /'; pickipt; echo "--- forwarded (packets / port):"; ipt -t nat -L MPTS_PRE -n -v 2>/dev/null | awk 'NR>2{print "  "$1"\t"$4" "$NF}'; }
    tailscale funnel status 2>/dev/null | sed 's/^/  funnel: /' || true ;;
  off) root; systemctl disable --now mp-tailscale-health.timer mp-tailscale.service 2>/dev/null || true; MODE=down rules 2>/dev/null || true
       tailscale funnel reset 2>/dev/null || true; echo "MP Tailscale gateway / funnel off (Tailscale itself stays on: tailscale down)" ;;
  *) sed -n '2,20p' "$0" ;;
esac
