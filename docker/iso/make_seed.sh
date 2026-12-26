#!/bin/bash
# MP 5.02.99: the autoinstall seed (cloud-init NoCloud) for the Ubuntu 26.04.1 live server ISO.
# Writes docker/iso/out/seed/{user-data,meta-data} and out/mp-seed.iso (a small CIDATA disk).
# The installed PC gets: user "ubuntu" (password below), OpenSSH, and on its first boot mp-firstboot.sh:
# the HiveMQ kit (broker + mp_server + the 4 MP servers as systemd services, ufw) + PC crossplay on 7777.
#
#   ./make_seed.sh                      random password (printed, saved in out/password.txt)
#   PASSWORD=secret SSH_KEY="ssh-ed25519 AAAA..." REGION=Asia HOSTNAME_MP=mp-server ./make_seed.sh
#   SERIAL=1  the installed system prints to the serial port (headless QEMU)
#   SHUTDOWN=poweroff  (default reboot: after the install the PC starts from its disk)
#   EXTRA_ARGS=--no-online  extra mp_server flags (the CI test uses it: not listed in the lobby)
#   DISK_MATCH=largest|ssd  which disk to wipe (default: the largest one). THE WHOLE DISK IS ERASED.
set -eu
cd "$(dirname "$0")"
OUT="${OUT:-out}"; mkdir -p "$OUT/seed"
REGION="${REGION:-Asia}"; HN="${HOSTNAME_MP:-mp-server}"; HN="${HN%%.*}"
SAMP_PORT="${SAMP_PORT-7777}"; EXTRA_ARGS="${EXTRA_ARGS:-}"; SHUTDOWN="${SHUTDOWN:-reboot}"
# kernel consoles of the installed PC: screen last (= /dev/console) on a PC, serial last with SERIAL=1 (VM / CI)
CONS="console=ttyS0,115200n8 console=tty0"; [ "${SERIAL:-0}" = 1 ] && CONS="console=tty0 console=ttyS0,115200n8"
case "$HN" in ""|localhost|*[!A-Za-z0-9-]*) HN=mp-server;; esac
if [ -z "${PASSWORD:-}" ]; then
    PASSWORD="$(tr -dc 'A-Za-z0-9' </dev/urandom | head -c 12 || true)"
    echo "$PASSWORD" > "$OUT/password.txt"; chmod 600 "$OUT/password.txt"
    echo "login: ubuntu / $PASSWORD   (saved in docker/iso/$OUT/password.txt)"
fi
HASH="$(openssl passwd -6 "$PASSWORD")"
b64() { base64 -w0 "$1"; }
SVC="$(mktemp)"; CONF="$(mktemp)"; trap 'rm -f "$SVC" "$CONF"' EXIT
cat > "$SVC" <<'EOF'
[Unit]
Description=MP first boot: HiveMQ kit + MP servers (once)
After=network-online.target
Wants=network-online.target
ConditionPathExists=!/var/lib/mp-firstboot.done

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/mp-firstboot.sh
RemainAfterExit=yes
TimeoutStartSec=0
StandardOutput=journal+console
StandardError=journal+console

[Install]
WantedBy=multi-user.target
EOF
printf 'REGION=%q\nSAMP_PORT=%q\nEXTRA_ARGS=%q\nKIT_REF=%q\n' "$REGION" "$SAMP_PORT" "$EXTRA_ARGS" "${KIT_REF:-main}" > "$CONF"
KEYS=""; [ -n "${SSH_KEY:-}" ] && KEYS="    authorized-keys:
      - \"$SSH_KEY\""
cat > "$OUT/seed/user-data" <<EOF
#cloud-config
# MP 5.02.99 autoinstall (Ubuntu 26.04.1 live server, amd64) - made by docker/iso/make_seed.sh
autoinstall:
  version: 1
  interactive-sections: []
  refresh-installer:
    update: false
  locale: en_US.UTF-8
  keyboard:
    layout: us
  timezone: Asia/Manila
  source:
    id: ubuntu-server-minimal
  network:
    version: 2
    ethernets:
      all-eth:
        match:
          name: "e*"
        dhcp4: true
        optional: true
  storage:
    layout:
      name: direct
      match:
        size: ${DISK_MATCH:-largest}
  identity:
    hostname: $HN
    username: ubuntu
    realname: MP server
    password: "$HASH"
  ssh:
    install-server: true
    allow-pw: true
$KEYS
  packages:
    - curl
    - git
    - ca-certificates
    - python3
    - ufw
    - make
    - g++
  late-commands:
    # the MP first boot service (docker/iso/mp-firstboot.sh): HiveMQ kit + mp_server + PC crossplay port
    - echo $(b64 mp-firstboot.sh) | base64 -d > /target/usr/local/sbin/mp-firstboot.sh
    - chmod 755 /target/usr/local/sbin/mp-firstboot.sh
    - echo $(b64 "$SVC") | base64 -d > /target/etc/systemd/system/mp-firstboot.service
    - echo $(b64 "$CONF") | base64 -d > /target/etc/mp-firstboot.conf
    - curtin in-target --target=/target -- systemctl enable mp-firstboot.service
    - sed -i 's/^#\?GRUB_TERMINAL=.*/GRUB_TERMINAL="console serial"/; s/^GRUB_CMDLINE_LINUX_DEFAULT=.*/GRUB_CMDLINE_LINUX_DEFAULT="$CONS"/' /target/etc/default/grub
    - curtin in-target --target=/target -- update-grub
  shutdown: $SHUTDOWN
EOF
printf 'instance-id: mp-%s\nlocal-hostname: %s\n' "$(date +%s)" "$HN" > "$OUT/seed/meta-data"
if command -v xorriso >/dev/null; then
    xorriso -as genisoimage -quiet -output "$OUT/mp-seed.iso" -volid CIDATA -joliet -rock "$OUT/seed/user-data" "$OUT/seed/meta-data" 2>/dev/null
elif command -v cloud-localds >/dev/null; then cloud-localds "$OUT/mp-seed.iso" "$OUT/seed/user-data" "$OUT/seed/meta-data"
else echo "(no xorriso / cloud-localds: skipped mp-seed.iso; the seed files are in $OUT/seed)"; fi
echo "seed: docker/iso/$OUT/seed/user-data + meta-data$([ -f "$OUT/mp-seed.iso" ] && echo ", docker/iso/$OUT/mp-seed.iso (CIDATA)")"
