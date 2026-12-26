# mpadmin - MP admin console for Termux

One console on the phone for the VPS, its firewall, the global VPS network and MP's logs. It talks to the VPS
through the HiveMQ broker and `omp_autobot` (no SSH needed), and uses the
[Termux add-ons](https://github.com/orgs/termux/repositories):

| Termux part | used for |
|---|---|
| [termux-app](https://github.com/termux/termux-app) + [termux-packages](https://github.com/termux/termux-packages) | python, curl, openssh |
| [termux-api](https://github.com/termux/termux-api) / [termux-api-package](https://github.com/termux/termux-api-package) | notifications (firewall installed, VPS switched, no VPS answers), battery, wifi in `status` |
| [termux-services](https://github.com/termux/termux-services) | the edge client as a background service `mp-edge` (`sv up/down`, log in `$PREFIX/var/log/sv/mp-edge`) |
| [termux-boot](https://github.com/termux/termux-boot) | starts `mp-edge` after a phone restart |
| [termux-widget](https://github.com/termux/termux-widget) | 6 home-screen buttons (Admin, Status, Firewall, Firewall install, Fastest VPS, Logs) |
| [proot-distro](https://github.com/termux/proot-distro) | `mpadmin lab`: global center + 2 VPS test in Debian on the phone |
| [termux-auth](https://github.com/termux/termux-auth) | `mpadmin lock`: a password for Termux |

## Install

```bash
curl -fsSL https://raw.githubusercontent.com/JebetrexxMC/wagu/main/tools/termux_admin/mpadmin.sh -o $PREFIX/bin/mpadmin && chmod +x $PREFIX/bin/mpadmin && mpadmin setup
```

`setup` asks once for: the global center URL (or VPS seeds), the VPS SSH login (optional), and the VPS broker
login for the bot (host `mpsamp.duckdns.org`, user `admin`, bot name = the VPS host name or `all`).

## Use

| command | what |
|---|---|
| `mpadmin` | menu |
| `mpadmin fw install` | xdp-firewall with the MP rules on the VPS (the bot builds it, a few minutes); `fw status`, `fw off` |
| `mpadmin bot botupdate` | newest omp_autobot on the VPS (needed once before `fw`, older bots answer "unknown command") |
| `mpadmin status` | phone battery / wifi, bot ping, firewall, fastest VPS |
| `mpadmin edge once` / `on` / `off` / `log` | fastest VPS now / in the background with notifications |
| `mpadmin log` | copies mp_log.txt and aml_crashlog.txt to Downloads/mp-logs-... to send |
| `mpadmin ssh key` | SSH key for the VPS (password once), then `mpadmin ssh run 'uptime'` or `mpadmin ssh login` |
| `mpadmin lab` | Debian (proot-distro) test of the global VPS network on the phone |
| `mpadmin ubuntu ...` | 5.02.99: the MP server inside a real Ubuntu 26.04 on the phone (below); `mpadmin ubuntu` alone = its menu, also `U` in the main menu |

The VPS side needs `omp_autobot` running (installed by `install_247.sh` / the HiveMQ kit). On the VPS itself the
same firewall is in the HiveMQ web console menu `x` (install), `X` (status), `f` (off).

## MP server in a real Ubuntu 26.04 on the phone (5.02.99)

`mp-server ubuntu ...` (= `mp-ubuntu ...` = `mpadmin ubuntu ...`, the script is `termux/ubuntu.sh`) puts the
official **Ubuntu Base 26.04.1 arm64** (from cdimage.ubuntu.com, SHA-256 checked) into Termux with
[proot-distro](https://github.com/termux/proot-distro) (or plain `proot` with `MP_UBUNTU_BACKEND=proot`), installs
g++ / make / python3 with apt inside it, and builds `mp_server` natively there (arm64, `-O2`). It runs with the same
settings and data as the Termux server (`~/mp-server/server.conf`, the same saves, port 1922, PC players 7777), under
the same runner, wake-lock and 5-min cron check. Only one runs: `start` stops the Termux one, `stop` goes back to it.

```
mp-server ubuntu install     # Ubuntu 26.04.1 + apt + build mp_server inside (once, ~10 min, ~600 MB)
mp-server ubuntu start       # switch: the MP server now runs in Ubuntu (the Termux one stops)
mp-server ubuntu status      # mode, Ubuntu version, server answer + round trip
mp-server ubuntu ping        # 50 UDP pings to 127.0.0.1:1922 (min / avg / max ms)
mp-server ubuntu shell       # an Ubuntu root shell (apt works)
mp-server ubuntu update      # apt upgrade + new source + rebuild
mp-server ubuntu stop        # back to the Termux-native server
mp-server ubuntu tunnel on   # internet: playit.gg tunnel from inside Ubuntu (below); tunnel status / off / log
mp-server ubuntu broker on   # the MQTT broker (mosquitto, same as docs/termux-broker.sh) inside Ubuntu
mp-server ubuntu iso         # downloads + checks the PC ISO (only for a PC, see docker/README.md)
mp-server ubuntu remove      # deletes Ubuntu, back to Termux
```

**Internet (tunnel):** `tunnel on` runs `server/playit_agent.py` with the arm64 playit agent (release `playit-mp`)
inside Ubuntu, so the phone's UDP 1922 is reachable through the nearest playit.gg relay without opening the router
(the phone stays listed in the MP lobby the same way as the Termux server, the tunnel only adds the public address).
The first time it prints a playit claim link: open it once and log in with a free playit.gg account. Then
`mp-server ubuntu tunnel status` prints the address (for example `something.gl.joinmc.link:12345`) to share.
`tunnel samp on` adds a second tunnel for PC players on 7777 (the server then uses the public port as its SA-MP port).

**The ping, honestly:** inside the phone, Ubuntu adds only proot's overhead (the CI shows both round trips on
localhost, well under 1 ms). What players feel is the network between them and the phone: on the same Wi-Fi a few
ms; through a playit relay it is the way to the relay and back (Philippines -> nearest relay usually 30-60 ms,
depends on the line). Ubuntu itself does not make the internet faster; it makes the server a real Ubuntu build.
The amd64 PC ISO cannot run on the phone (ARM, no KVM); `iso` only downloads it for a PC.

Tested for real in `.github/workflows/termux-ubuntu.yml` (job `phone`, both backends): the termux-docker aarch64
image on an arm64 runner runs `termux/install.sh`, `mp-server ubuntu install / start`, kill + restart, the tunnel
helper, `stop`; the round trips are in the job summary.
