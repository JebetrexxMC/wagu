#!/bin/bash
# 5.02: boots the Ubuntu 26.04.1 live server ISO in QEMU (install once into disk.qcow2, then it boots
# from the disk). Ports 1922/udp (MP) and 7777/udp (SA-MP / open.mp crossplay) reach the VM, 2222 = SSH.
# Manual install, inside the VM:  git clone https://github.com/JebetrexxMC/wagu && cd wagu/server && make
#                 ./mp_server 1922 "MP LAN Server" 100 Asia --persistent --samp-port 7777
# 5.02.99: AUTO=1 = hands-free: make_usb.sh builds the autoinstall ISO, the VM installs Ubuntu by itself
#   (disk erased, powers off when done), then boots from the disk; on that first boot mp-firstboot.sh
#   installs the HiveMQ broker + mp_server (systemd, UDP 1922 + 7777). Login: ubuntu / out/password.txt
#   AUTO=1 NOGUI=1 ./run_qemu.sh          RAM=4096 CPUS=4 DISK=40G ./run_qemu.sh      NOGUI=1 for a serial console
#   AUTO=1 INSTALL_ONLY=1 / BOOT_ONLY=1   just one of the 2 steps (the CI test runs them separately)
cd "$(dirname "$0")" || exit 1
NAME=ubuntu-26.04.1-live-server-amd64.iso
command -v qemu-system-x86_64 >/dev/null || { echo "Install QEMU: sudo apt install qemu-system-x86 qemu-utils"; exit 1; }
accel=(); [ -w /dev/kvm ] && accel=(-enable-kvm -cpu host)
[ -w /dev/kvm ] || echo "no /dev/kvm: the VM runs without hardware virtualisation (very slow)"
gui=(); [ "$NOGUI" = 1 ] && gui=(-nographic)
net=(-nic "user,model=virtio-net-pci,hostfwd=tcp::${SSH_PORT:-2222}-:22,hostfwd=udp::${MP_PORT:-1922}-:1922,hostfwd=udp::${SAMP_FWD:-7777}-:7777")
vm() { qemu-system-x86_64 "${accel[@]}" -m "${RAM:-4096}" -smp "${CPUS:-2}" -drive file=disk.qcow2,if=virtio "$@" "${net[@]}" "${gui[@]}"; }
[ "$BOOT_ONLY" = 1 ] && AUTO=1   # BOOT_ONLY = start the installed disk (never the ISO again)
if [ "$AUTO" = 1 ]; then
    AUTO_ISO=out/ubuntu-26.04.1-mp-autoinstall-amd64.iso
    if [ "$BOOT_ONLY" != 1 ]; then
        [ -f "$AUTO_ISO" ] || SERIAL="${SERIAL:-$NOGUI}" SHUTDOWN="${SHUTDOWN:-poweroff}" ./make_usb.sh || exit 1
        [ -f disk.qcow2 ] && [ "$KEEP_DISK" != 1 ] && { echo "disk.qcow2 exists: the autoinstall erases it (KEEP_DISK=1 to keep and skip)"; rm -f disk.qcow2; }
        if [ ! -f disk.qcow2 ]; then
            qemu-img create -f qcow2 disk.qcow2 "${DISK:-30G}" || exit 1
            echo "installing Ubuntu 26.04.1 + MP (hands-free, 10-20 min with KVM) ..."
            vm -cdrom "$AUTO_ISO" -boot order=d -no-reboot || exit 1
        fi
    fi
    [ "$INSTALL_ONLY" = 1 ] && exit 0
    echo "booting the installed Ubuntu (first boot installs the MP servers: mp-firstboot, ~5-15 min)"
    exec qemu-system-x86_64 "${accel[@]}" -m "${RAM:-4096}" -smp "${CPUS:-2}" -drive file=disk.qcow2,if=virtio -boot order=c "${net[@]}" "${gui[@]}"
fi
[ -f "$NAME" ] || ./get_iso.sh || exit 1
[ -f disk.qcow2 ] || qemu-img create -f qcow2 disk.qcow2 "${DISK:-30G}" || exit 1
exec qemu-system-x86_64 "${accel[@]}" -m "${RAM:-4096}" -smp "${CPUS:-2}" \
    -drive file=disk.qcow2,if=virtio -cdrom "$NAME" -boot order=dc \
    "${net[@]}" "${gui[@]}"
