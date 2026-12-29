# NetWire 1.5 - ZeroTier for MP (network `4c0878bbe8b51ed6`)

ZeroTier makes one private virtual LAN over the internet. Every device on the MP network gets a fixed
ZeroTier IP (10.147.x.x) and reaches the others peer to peer when it can, through CGNAT, with no port
forwarding. UDP works, so the MP direct path (1922-1932), udp-bench (1939) and the featured open.mp /
SA-MP servers (7777-7780) all go through.

**MP network ID: `4c0878bbe8b51ed6`.** Every new device is approved once by the MP team at
[my.zerotier.com](https://my.zerotier.com) -> Networks -> `4c0878bbe8b51ed6` -> Members -> tick **Auth**.

| Device | How |
|---|---|
| Windows PC | Installer from the website ([PC page](https://mpsamp-open.github.io/pc.html#zerotier), the official signed ZeroTier One 1.16.x MSI, also in release v5.02.98 as `ZeroTier.One.msi`), then tray icon -> Join New Network -> `4c0878bbe8b51ed6`. Or one command in PowerShell (Run as administrator): `irm https://mpsamp-open.github.io/net/zerotier/zerotier-win.ps1 \| iex` |
| Android / iPhone | **ZeroTier One** app (Google Play / App Store) -> + -> `4c0878bbe8b51ed6`. It runs as a VPN, so Termux needs no root; the Termux broker is then on the phone's ZeroTier IP |
| Linux PC / Pi / VPS / Oracle | `curl -fsSLO https://mpsamp-open.github.io/net/zerotier/mp-zerotier.sh && sudo bash mp-zerotier.sh join` |
| macOS | [zerotier.com/download](https://www.zerotier.com/download/), join the same ID |

## Featured servers and the home broker

Run the broker / servers on the home box as usual (listening on 0.0.0.0). Members of the network join
them at `<home ZeroTier IP>:7777` (open.mp), `:1922` (MP direct) and the broker at `<home ZT IP>:1883`.

Players who are **not** on ZeroTier need a door: a VPS with a public IP, near them (Singapore / Manila
for Asia), also on the network:

```sh
sudo bash mp-zerotier.sh gateway <home ZeroTier IP>      # on the VPS
bash ../cgnat/duckdns-mp.sh pin <VPS_PUBLIC_IP>          # region name -> VPS
```

The gateway forwards TCP 1883 / 8883 / 8884 and UDP 1922-1932, 1939, 7777-7780 to the home box over
ZeroTier (systemd service, survives reboots). A 20 s health check refuses connections while the home box
is offline, so the game falls back to the public lobby at once. Open those ports plus UDP 9993 in the VPS
firewall. Same design as `../cgnat/mp-gateway.sh` (WireGuard) and `../tailscale/` (Tailscale).

## Commands (`mp-zerotier.sh`)

| Command | What |
|---|---|
| `join [id]` | install ZeroTier One, join (default `4c0878bbe8b51ed6`), print the ZeroTier IP and a `net/wires.txt` line |
| `gateway <home ZT IP>` | VPS door for normal players, see above |
| `peers` | DIRECT = peer to peer (good), RELAY = through ZeroTier roots (slower) |
| `ping <ZT IP>` / `status` | latency / network + gateway state |
| `off` / `leave` | remove the gateway / leave the network |

`zerotier-join.sh` still works (same as `join`).

## Ping

ZeroTier adds almost nothing on a DIRECT path. Through the gateway the ping is player -> VPS + VPS ->
home, so the VPS must be close to the players. Add a member to `net/wires.txt` so it shows on the
Network page (the GitHub runners are not on the network, so a `zerotier` wire is checked by a member
running `mpnetd watch`):

```
zt-home | zerotier | mp | 10.147.17.5:1922 | MP LAN over ZeroTier
```
