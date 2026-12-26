#!/bin/bash
# MP 5.02.99: a hands-free Ubuntu 26.04.1 + MP server installer for an x86-64 PC (USB stick or VM).
# Takes the official live server ISO (get_iso.sh: archive.org / the v4.13.45 mirror, SHA-256 checked), puts
# the autoinstall seed (make_seed.sh) inside it as /nocloud and adds "autoinstall" to the boot menu, so the
# stick installs Ubuntu, then on the first boot the HiveMQ broker + mp_server (systemd, UDP 1922 + 7777).
# Boot records (BIOS + UEFI, hybrid USB) are kept as they are (xorriso -boot_image any replay).
#
#   ./make_usb.sh                      -> docker/iso/out/ubuntu-26.04.1-mp-autoinstall-amd64.iso
#   ./make_usb.sh /dev/sdX             ... and write it to that USB stick (Linux, everything on it is erased)
#   SERIAL=1 (serial console, headless QEMU / CI)  TIMEOUT=5 (boot menu seconds)  + make_seed.sh settings
#
# Windows: copy the .iso to Windows, then Rufus (rufus.ie): pick the stick + the .iso, Start, and choose
# "Write in DD Image mode" when it asks (or balenaEtcher: Flash from file). Boot the PC from the stick
# (F12 / F11 / Esc boot menu). WARNING: the install ERASES the PC's largest disk without asking.
set -eu
cd "$(dirname "$0")"
NAME=ubuntu-26.04.1-live-server-amd64.iso
OUT="${OUT:-out}"; export OUT
AUTO="$OUT/ubuntu-26.04.1-mp-autoinstall-amd64.iso"
command -v xorriso >/dev/null || { echo "needs xorriso:  sudo apt install xorriso   (Windows: run this in WSL)"; exit 1; }
[ -f "$NAME" ] || ./get_iso.sh
./make_seed.sh
W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
xorriso -osirrox on -indev "$NAME" -extract /boot/grub/grub.cfg "$W/grub.cfg" >/dev/null 2>&1
chmod u+w "$W/grub.cfg"
CMD='autoinstall ds=nocloud\\;s=/cdrom/nocloud/'
[ "${SERIAL:-0}" = 1 ] && CMD="$CMD console=tty0 console=ttyS0,115200n8"
# every "linux /casper/vmlinuz ... ---" entry gets the autoinstall options; the menu waits TIMEOUT s
sed -i -E "s#^(\s*linux\s+/casper/[^ ]*vmlinuz[^-]*)---#\1 $CMD ---#; s#^set timeout=.*#set timeout=${TIMEOUT:-5}#" "$W/grub.cfg"
grep -q autoinstall "$W/grub.cfg" || { echo "grub.cfg of the ISO has no casper/vmlinuz entry - cannot patch"; cat "$W/grub.cfg"; exit 1; }
# the first entry (the default) is named for what it does now
sed -i '0,/^menuentry "[^"]*"/s//menuentry "MP: install Ubuntu 26.04.1 + MP server (ERASES the disk)"/' "$W/grub.cfg"
echo "--- boot menu (first entry is the default)"; grep -nE 'menuentry|linux|timeout' "$W/grub.cfg" | head -8
rm -f "$AUTO"
xorriso -indev "$NAME" -outdev "$AUTO" \
    -map "$OUT/seed" /nocloud \
    -map "$W/grub.cfg" /boot/grub/grub.cfg \
    -boot_image any replay >/dev/null 2>&1 || { echo "xorriso failed"; exit 1; }
ls -l "$AUTO"
if [ -n "${1:-}" ]; then
    [ -b "$1" ] || { echo "$1 is not a block device"; exit 1; }
    echo "writing $AUTO to $1 (ALL DATA ON $1 IS ERASED) in 5 s - Ctrl+C to stop"; sleep 5
    sudo dd if="$AUTO" of="$1" bs=4M status=progress oflag=sync && sync && echo "USB stick ready: boot the PC from it"
else
    echo "USB:  sudo dd if=docker/iso/$AUTO of=/dev/sdX bs=4M status=progress oflag=sync   (or Rufus DD mode / balenaEtcher on Windows)"
    echo "VM:   AUTO=1 ./run_qemu.sh"
fi
