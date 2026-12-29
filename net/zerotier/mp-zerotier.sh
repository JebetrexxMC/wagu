#!/usr/bin/env bash
# NetWire 1.5 - ZeroTier lane for MP: one private virtual LAN for the home broker, the featured 24/7 servers,
# PCs and phones, plus an optional VPS gateway so normal players (not on ZeroTier) reach a home box behind CGNAT.
# Default MP network: 4c0878bbe8b51ed6 (ZEROTIER_NETWORK=... or a 2nd argument to use another one).
#
#   any Linux box (home PC / Pi / VPS / Oracle)  mp-zerotier.sh join            -> on the MP ZeroTier LAN, prints its IP
#   Windows PC                                   zerotier-win.ps1 (installs ZeroTier One 1.16.x MSI + joins)
#   phone                                        ZeroTier One app (Play Store / App Store), join 4c0878bbe8b51ed6
#   VPS near the players (Singapore / Manila)    mp-zerotier.sh gateway <home ZT IP> -> DNATs the MP ports to home
#   any box                                      mp-zerotier.sh status | peers | ping <ZT IP> | leave | off
#
# Every new device must be approved once at my.zerotier.com -> Networks -> 4c0878bbe8b51ed6 -> Members (Auth).
# Ping: ZeroTier goes peer to peer when it can (DIRECT in `peers`); RELAY = through ZeroTier roots, slower.
# For Asia players the gateway VPS must be in Asia - a far VPS adds its distance to every packet.
set -euo pipefail
NET_DEFAULT=4c0878bbe8b51ed6
TCP_PORTS="${GW_TCP:-1883 8883 8884}"             # MQTT, MQTT TLS, website WSS
UDP_PORTS="${GW_UDP:-1922:1932 1939 7777:7780}"   # MP direct UDP, udp-bench echo, featured open.mp / SA-MP servers
ENV=/etc/mp-zerotier.env; [ -r "$ENV" ] && . "$ENV"
NET="${ZEROTIER_NETWORK:-${ZT_NET:-$NET_DEFAULT}}"
SELF="$(readlink -f "$0")"
die() { echo "mp-zerotier: $*" >&2; exit 1; }
root() { [ "$(id -u)" = 0 ] || die "run as root (sudo)"; }
zc() { zerotier-cli "$@"; }
checknet() { [[ "$1" =~ ^[0-9a-fA-F]{16}$ ]] || die "network id must be 16 hex characters"; }
install_zt() {
  command -v zerotier-cli >/dev/null || { echo "installing ZeroTier One..."; curl -fsSL https://install.zerotier.com | bash; }
  systemctl enable --now zerotier-one >/dev/null 2>&1 || true
  for _ in $(seq 1 15); do zc info >/dev/null 2>&1 && return; sleep 1; done; die "zerotier-one service not running"
}
zt_ip()  { zc get "$NET" ip4 2>/dev/null | head -1 || true; }
zt_dev() { local d; d=$(zc get "$NET" portDeviceName 2>/dev/null || true); [ -n "$d" ] && [ "$d" != "-" ] || d="zt+"; echo "$d"; }
join() {
  checknet "$NET"; install_zt
  zc join "$NET" >/dev/null; zc set "$NET" allowDNS=0 >/dev/null 2>&1 || true
  echo "node $(zc info | awk '{print $3}') joined $NET"
  echo "approve it once: my.zerotier.com -> Networks -> $NET -> Members -> tick Auth"
  for _ in $(seq 1 60); do
    ip=$(zt_ip); ip=${ip%%/*}
    [ -n "$ip" ] && [ "$ip" != "-" ] && { echo "ZeroTier IP: $ip  (device $(zt_dev))"
      echo "Network page wire (net/wires.txt):  zt-$(hostname -s) | zerotier | mp | $ip:1922 | MP over ZeroTier"
      echo "MP LAN / featured servers on this box: friends on the network join $ip:7777 (open.mp) / $ip:1922 (MP)"; return 0; }
    sleep 2
  done
  echo "no IP yet (not approved?) - check: zerotier-cli listnetworks"
}
pickipt() { IPT=iptables; $IPT -w -t nat -L -n >/dev/null 2>&1 || IPT=iptables-legacy
            $IPT -w -t nat -L -n >/dev/null 2>&1 || die "iptables not working (apt install iptables)"; }
ipt() { $IPT -w "$@"; }
pubif() { ip -4 route get 1.1.1.1 | sed -n 's/.* dev \([^ ]*\).*/\1/p'; }
pubip() { curl -fsS4 --max-time 6 https://api.ipify.org 2>/dev/null || echo "<VPS_IP>"; }

rules() {   # MODE up|down ; HOME_ZT + ZTIF from $ENV
  pickipt; local o z="${ZTIF:-zt+}"; o=$(pubif)
  for spec in "nat MPZT_PRE PREROUTING" "nat MPZT_POST POSTROUTING" "filter MPZT_FWD FORWARD" "filter MPZT_DOWN NONE" "mangle MPZT_MSS FORWARD"; do
    set -- $spec
    ipt -t "$1" -S "$3" 2>/dev/null | grep -- "-j $2\$" | sed 's/^-A //' | while read -r r; do eval "ipt -t $1 -D $r"; done || true
    ipt -t "$1" -F "$2" 2>/dev/null || true; ipt -t "$1" -X "$2" 2>/dev/null || true
  done
  [ "${MODE:-up}" = down ] && { echo "gateway rules removed"; return; }
  [ -n "${HOME_ZT:-}" ] || die "no home address (run: mp-zerotier.sh gateway <home ZT IP>)"
  sysctl -qw net.ipv4.ip_forward=1
  ipt -t nat -N MPZT_PRE; ipt -t nat -A PREROUTING -i "$o" -j MPZT_PRE
  for p in $TCP_PORTS; do ipt -t nat -A MPZT_PRE -p tcp --dport "$p" -j DNAT --to-destination "$HOME_ZT"; done
  for p in $UDP_PORTS; do ipt -t nat -A MPZT_PRE -p udp --dport "$p" -j DNAT --to-destination "$HOME_ZT"; done
  # replies must come back through the VPS: masquerade to the VPS's ZeroTier IP (no routes needed at home)
  ipt -t nat -N MPZT_POST; ipt -t nat -A POSTROUTING -j MPZT_POST; ipt -t nat -A MPZT_POST -o "$z" -d "$HOME_ZT" -j MASQUERADE
  ipt -N MPZT_FWD; ipt -I FORWARD 1 -j MPZT_FWD; ipt -N MPZT_DOWN; ipt -A MPZT_FWD -j MPZT_DOWN
  ipt -A MPZT_FWD -i "$o" -o "$z" -d "$HOME_ZT" -j ACCEPT
  ipt -A MPZT_FWD -i "$z" -o "$o" -s "$HOME_ZT" -j ACCEPT
  ipt -t mangle -N MPZT_MSS; ipt -t mangle -A FORWARD -j MPZT_MSS
  ipt -t mangle -A MPZT_MSS -o "$z" -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || true
  echo "gateway up: $o tcp[$TCP_PORTS] udp[$UDP_PORTS] -> $HOME_ZT over ZeroTier ($z)"
}

health() {   # home offline -> refuse at once so the game falls back to the public lobby
  pickipt; ipt -L MPZT_DOWN -n >/dev/null 2>&1 || { echo "no gateway rules"; return 1; }
  local st=down have z="${ZTIF:-zt+}"; ping -c 1 -W 3 "$HOME_ZT" >/dev/null 2>&1 && st=up; st="${GW_FORCE:-$st}"
  have=$(ipt -S MPZT_DOWN | grep -c '^-A' || true)
  if [ $st = down ] && [ "$have" = 0 ]; then
    ipt -A MPZT_DOWN -o "$z" -p tcp -j REJECT --reject-with tcp-reset
    ipt -A MPZT_DOWN -o "$z" -p udp -j REJECT --reject-with icmp-port-unreachable
    logger -t mp-zerotier "home offline - refusing, players use the public lobby" 2>/dev/null || true
  elif [ $st = up ] && [ "$have" != 0 ]; then ipt -F MPZT_DOWN; logger -t mp-zerotier "home back online" 2>/dev/null || true; fi
  echo "home $st"
}

case "${1:-}" in
  join) root; [ -n "${2:-}" ] && NET="$2"; join ;;
  gateway)
    root; command -v iptables >/dev/null || { apt-get update -qq && apt-get install -y -qq iptables; }
    H="${2:-}"; [[ "$H" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "usage: mp-zerotier.sh gateway <home box ZeroTier IP> (run 'join' on the home box first)"
    [ -n "$(zt_ip)" ] && [ "$(zt_ip)" != "-" ] || { NET="${3:-$NET}"; join; }
    ZTIF=$(zt_dev); HOME_ZT="$H"
    printf 'ZT_NET=%s\nHOME_ZT=%s\nZTIF=%s\nGW_TCP="%s"\nGW_UDP="%s"\n' "$NET" "$HOME_ZT" "$ZTIF" "$TCP_PORTS" "$UDP_PORTS" > "$ENV"
    [ "$SELF" = /usr/local/sbin/mp-zerotier ] || install -m 755 "$SELF" /usr/local/sbin/mp-zerotier
    printf '[Unit]\nDescription=MP ZeroTier gateway rules\nAfter=zerotier-one.service network-online.target\nWants=zerotier-one.service\n[Service]\nType=oneshot\nRemainAfterExit=yes\nExecStartPre=/bin/sleep 5\nExecStart=/usr/local/sbin/mp-zerotier rules\nExecStop=/usr/bin/env MODE=down /usr/local/sbin/mp-zerotier rules\n[Install]\nWantedBy=multi-user.target\n' > /etc/systemd/system/mp-zerotier.service
    printf '[Unit]\nDescription=MP ZeroTier gateway: home online check\n[Service]\nType=oneshot\nExecStart=/usr/local/sbin/mp-zerotier health\n' > /etc/systemd/system/mp-zerotier-health.service
    printf '[Unit]\nDescription=MP ZeroTier gateway: home check every 20 s\n[Timer]\nOnBootSec=40s\nOnUnitActiveSec=20s\nAccuracySec=2s\n[Install]\nWantedBy=timers.target\n' > /etc/systemd/system/mp-zerotier-health.timer
    systemctl daemon-reload; systemctl enable --now mp-zerotier.service mp-zerotier-health.timer >/dev/null
    systemctl restart mp-zerotier.service
    echo "open in the VPS provider firewall: TCP $TCP_PORTS, UDP ${UDP_PORTS//:/-}, and UDP 9993 (ZeroTier direct path)"
    echo "point the region name at this VPS:  bash ../cgnat/duckdns-mp.sh pin $(pubip)"
    ping -c 3 -W 3 "$HOME_ZT" || true ;;
  rules) MODE="${2:-${MODE:-up}}" rules ;;
  health) health ;;
  peers) zc peers 2>/dev/null | awk 'NR==1||$4=="LEAF"' || zc listpeers ;;
  ping) [ -n "${2:-}" ] || die "usage: mp-zerotier.sh ping <ZT IP>"; ping -c 5 "$2" ;;
  status)
    zc info 2>/dev/null || { echo "zerotier-one not running"; exit 1; }
    zc listnetworks 2>/dev/null
    [ -n "${HOME_ZT:-}" ] && { health | sed 's/^/  /'; pickipt; echo "--- forwarded (packets / port):"; ipt -t nat -L MPZT_PRE -n -v 2>/dev/null | awk 'NR>2{print "  "$1"\t"$4" "$NF}'; } || true ;;
  leave) root; zc leave "${2:-$NET}" ;;
  off) root; systemctl disable --now mp-zerotier-health.timer mp-zerotier.service 2>/dev/null || true; MODE=down rules 2>/dev/null || true
       echo "MP ZeroTier gateway off (still on the network: mp-zerotier.sh leave)" ;;
  *) sed -n '2,15p' "$0" ;;
esac
