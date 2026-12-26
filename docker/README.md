# docker/ (5.02)

Same layout as [open.mp's docker folder](https://github.com/openmultiplayer/open.mp/tree/master/docker), for the MP server
(`server/mp_server`, with the built-in open.mp / SA-MP crossplay). Both Ubuntu 26.04 and Debian 12 are here.

| Folder / script | What it does |
|---|---|
| `build.sh` | Builds `server/mp_server` in a `build_<distro>` container (repo mounted at `/code`). `DISTRO=debian-12`, `UBUNTU_VERSION=26.04` (default), `CONFIG=Debug`, `BUILD_TESTS=1` (+ `test/sampgate_test`) |
| `run.sh` | Builds if needed, then runs the server in a `run_<distro>` container. UDP 1922 = phones, UDP 7777 = PC players (SA-MP 0.3.7 / open.mp launcher). `MP_PORT`, `MP_NAME`, `MP_MAX`, `SAMP_PORT` (0 = off), `SAMP_MAX`, `REGION`. Data in `docker/data/` |
| `build_ubuntu-26.04/`, `build_debian-12/` | Build images (g++, make) + `docker-entrypoint.sh` |
| `run_ubuntu-26.04/`, `run_debian-12/` | Small run images |
| `omp/run_omp.sh` | A real open.mp server (official Linux build, 32-bit, i386 runtimes) in Ubuntu 26.04 / Debian 12, for crossplay tests (`OMP_PORT`, `OMP_VERSION`). Runs with `--security-opt seccomp=unconfined`: Docker's default seccomp filter stops the 32-bit server's UDP socket |
| `iso/get_iso.sh` | Downloads `ubuntu-26.04.1-live-server-amd64.iso` (the [archive.org](https://archive.org/details/ubuntu-26.04.1-live-server-amd64) one): from the wagu release v4.13.45 mirror (2 parts, SHA-256), or archive.org (SHA-1) |
| `iso/run_qemu.sh` | Boots that ISO in QEMU (KVM when available) with a disk; UDP 1922 / 7777 and SSH (2222) forwarded. `AUTO=1` = the hands-free install below, `INSTALL_ONLY=1`, `BOOT_ONLY=1`, `NOGUI=1`, `RAM`, `CPUS`, `DISK` |
| `iso/make_seed.sh` | 5.02.99: the autoinstall answers (nocloud `user-data` + `meta-data` in `iso/out/seed/`) and a small `iso/out/mp-seed.iso` with the label `CIDATA` |
| `iso/make_usb.sh` | 5.02.99: downloads + checks the ISO, then makes `iso/out/ubuntu-26.04.1-mp-autoinstall-amd64.iso`: the same archive.org ISO with the seed inside and `autoinstall` on the boot line. `./make_usb.sh /dev/sdX` also writes it to a USB stick |
| `iso/mp-firstboot.sh` | 5.02.99: runs once on the first start of the installed PC: gets the HiveMQ kit and runs `HiveMQ/install.sh` (the same as on a VPS: builds `mp_server`, systemd services, the HiveMQ broker, ufw), then adds UDP 7777 for PC players |

```
cd docker
./build.sh                         # Ubuntu 26.04
DISTRO=debian-12 ./build.sh        # Debian 12
./run.sh                           # MP LAN Server on 1922 + PC players on 7777
omp/run_omp.sh                     # an open.mp server on 7777 (for testing, use SAMP_PORT=7778 ./run.sh next to it)
BUILD_TESTS=1 ./build.sh && ../test/sampgate_test 127.0.0.1 7777
iso/get_iso.sh && iso/run_qemu.sh  # full Ubuntu 26.04.1 VM
```

`run.sh` uses an existing `server/mp_server`: build it with `build.sh` for the same distro (a binary built on a newer
system may not start in the Debian 12 image).

## Hands-free Ubuntu 26.04.1 on a home PC (5.02.99)

The archive.org `ubuntu-26.04.1-live-server-amd64` ISO installs itself with Ubuntu's autoinstall (no questions), and
the first start sets up the MP server like a VPS: `mp_server` as the systemd service `mp-server` (UDP 1922 phones,
UDP 7777 PC players), the HiveMQ broker from `HiveMQ/install.sh`, and the firewall (ufw) opened for them.

**Warning: the install erases the biggest disk of the PC.** Use a PC (or a VM) where nothing on that disk is needed.

Linux (needs `xorriso`, `curl`, `openssl`; Ubuntu/Debian: `sudo apt install xorriso`):

```
cd docker/iso
REGION=Asia ./make_usb.sh             # -> out/ubuntu-26.04.1-mp-autoinstall-amd64.iso + out/password.txt
sudo ./make_usb.sh /dev/sdX           # the same + writes it to the USB stick /dev/sdX (check with lsblk!)
AUTO=1 ./run_qemu.sh                  # or: install + start it in QEMU (KVM) to try it first
```

Options: `PASSWORD=...` (else a random one in `out/password.txt`), `SSH_KEY="ssh-ed25519 ..."`, `REGION`,
`HOSTNAME_MP=mp-server`, `SAMP_PORT=7777` (`0` = no PC port), `EXTRA_ARGS` (extra `mp_server` options),
`SERIAL=1` (console on the serial port, for headless machines).

Windows: make the ISO on Linux / WSL (`wsl` then the lines above), then write
`out\ubuntu-26.04.1-mp-autoinstall-amd64.iso` to the stick with [Rufus](https://rufus.ie) (choose **DD image mode**
when it asks) or [balenaEtcher](https://etcher.balena.io). Boot the PC from the stick (F12 / F11 / Esc boot menu).

Other way, without changing the ISO: write the normal archive.org ISO to one stick and copy `out/mp-seed.iso`
(label `CIDATA`) to a second stick or a small partition. The installer finds it; then it asks once
"Continue with autoinstall? (yes|no)": type `yes`.

After about 10-20 minutes (download speed) the PC turns off/reboots by itself. On the first start it builds the server
(a few minutes more, the console shows `MP-FIRSTBOOT-DONE`). Log in as `ubuntu` with the password from
`out/password.txt`; `systemctl status mp-server`, `journalctl -u mp-firstboot`. To play from the internet, forward
UDP 1922 (and 7777) on the router to the PC.

Tested for real in `.github/workflows/termux-ubuntu.yml` (job `pc`): the ISO from the v4.13.45 mirror,
`make_usb.sh`, installed by QEMU/KVM into a qcow2 with no keyboard, booted, then `mp_server` answers on the forwarded
UDP 1922 (the job prints the round trip).
