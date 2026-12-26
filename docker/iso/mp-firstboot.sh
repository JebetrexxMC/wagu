#!/bin/bash
# MP 5.02.99: first boot of the Ubuntu 26.04.1 PC installed by the MP autoinstall (make_seed.sh / make_usb.sh).
# Runs once (mp-firstboot.service), as root, with the network up:
#   1. the HiveMQ kit of the website (the same HiveMQ/install.sh a VPS uses): HiveMQ broker, mp_server built
#      from source, the 4 MP servers as systemd services (mp-server, mp-bcw, mp-mw3, mp-rp), ufw, tuning
#   2. PC crossplay: mp-server gets --samp-port 7777 (systemd drop-in) and ufw opens 7777/udp
# Settings: /etc/mp-firstboot.conf (REGION, SAMP_PORT, EXTRA_ARGS, SITE). Log: /var/log/mp-firstboot.log
# Run again by hand:  sudo rm /var/lib/mp-firstboot.done && sudo systemctl start mp-firstboot
set -u
exec > >(tee -a /var/log/mp-firstboot.log) 2>&1
REGION=Asia; SAMP_PORT=7777; EXTRA_ARGS=""; SITE=https://mpsamp-open.github.io; KIT_REPO=https://github.com/JebetrexxMC/wagu; KIT_REF=main
[ -f /etc/mp-firstboot.conf ] && . /etc/mp-firstboot.conf
say() { echo "[mp-firstboot] $(date '+%F %T') $*"; }
export DEBIAN_FRONTEND=noninteractive

say "waiting for the internet"
for i in $(seq 1 60); do curl -fsI --max-time 10 "$SITE/" >/dev/null 2>&1 && break; sleep 5; done
command -v git >/dev/null && command -v curl >/dev/null || { apt-get update -qq; apt-get install -y -qq git curl ca-certificates; }

say "getting the HiveMQ kit (HiveMQ/ of $KIT_REPO $KIT_REF, else $SITE/downloads/HiveMQ-kit.tar.gz)"
K=/opt/mp-firstboot/kit; rm -rf "$K"
if git clone -q --depth 1 --branch "$KIT_REF" --filter=blob:none --sparse "$KIT_REPO" "$K" </dev/null && git -C "$K" sparse-checkout set HiveMQ </dev/null && [ -f "$K/HiveMQ/install.sh" ]; then :
else rm -rf "$K"; mkdir -p "$K"; curl -fsSL --retry 5 "$SITE/downloads/HiveMQ-kit.tar.gz" | tar -xz -C "$K" && [ -f "$K/HiveMQ/install.sh" ] || exit 1; fi

say "installing: HiveMQ broker + mp_server (built here, $(uname -m)) + the 4 MP servers, region $REGION"
# the first boot also runs cloud-init and apt's daily update: wait until apt is free, then up to 3 tries
# (not by process name: unattended-upgrade-shutdown runs all the time) - try apt's own fcntl locks
apt_free() { python3 -c 'import fcntl,sys
for p in ("/var/lib/dpkg/lock-frontend","/var/lib/dpkg/lock","/var/lib/apt/lists/lock","/var/cache/apt/archives/lock"):
    try: f=open(p,"a")
    except OSError: continue
    try: fcntl.lockf(f,fcntl.LOCK_EX|fcntl.LOCK_NB); fcntl.lockf(f,fcntl.LOCK_UN)
    except OSError: sys.exit(1)' 2>/dev/null; }
ok=0
for try in 1 2 3; do
    for i in $(seq 1 120); do apt_free && break; [ $i = 1 ] && say "waiting for apt (another apt-get runs)"; sleep 5; done
    (cd "$K/HiveMQ" && bash ./install.sh --region "$REGION" </dev/null) && { ok=1; break; }
    say "HiveMQ/install.sh failed (try $try of 3)"; sleep 20
done
[ $ok = 1 ] || exit 1

for n in mp-server mp-bcw mp-mw3 mp-rp; do
    U=/etc/systemd/system/$n.service; [ -f "$U" ] || continue
    sp=""; [ "$n" = mp-server ] && sp="$SAMP_PORT"
    [ -n "$sp" ] || [ -n "$EXTRA_ARGS" ] || continue
    ex="$(sed -n 's/^ExecStart=//p' "$U" | head -1)"
    [ -n "$sp" ] && ex="$ex --samp-port $sp"
    [ -n "$EXTRA_ARGS" ] && ex="$ex $EXTRA_ARGS"
    mkdir -p "$U.d"; printf '# MP first boot: PC crossplay port + extra flags (/etc/mp-firstboot.conf)\n[Service]\nExecStart=\nExecStart=%s\n' "$ex" > "$U.d/mp-firstboot.conf"
    [ -n "$sp" ] && ufw allow "$sp"/udp >/dev/null 2>&1
    systemctl daemon-reload; systemctl try-restart "$n"
    say "$n: $ex"
done
sleep 3
systemctl --no-pager --lines=0 status mp-server hivemq 2>/dev/null | grep -E '^\S|Active:' || true
ss -lunp 2>/dev/null | grep -E ':(1922|1930|1931|1932|'"${SAMP_PORT:-7777}"')\b' || true
mkdir -p /var/lib; date > /var/lib/mp-firstboot.done
systemctl disable mp-firstboot.service >/dev/null 2>&1 || true
IP="$(hostname -I 2>/dev/null | awk '{print $1}')"
say "done. MP server on ${IP:-this PC}: UDP 1922 (phones), ${SAMP_PORT:-off} (PC SA-MP / open.mp), MQTT 1883. Logs: journalctl -u mp-server"
echo "MP-FIRSTBOOT-DONE" > /dev/console 2>/dev/null || true
