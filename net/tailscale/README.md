# NetWire 1.5 - Tailscale lane (Asia region + featured servers)

The home line is behind Converge **CGNAT** (see `../cgnat/README.md`), so players can't reach the home
broker or the featured 24/7 servers directly. Tailscale connects your own machines through CGNAT with no
port forward and no keys to copy. Players don't install Tailscale: a VPS with a public IP is the door,
and it forwards the game ports to the home box over Tailscale.

```
player (PH / SG / ...) --internet--> VPS in Singapore or Manila --Tailscale--> home box (broker + servers)
```

## What it helps with (and what it doesn't)

- **Helps:** reaching the home box through CGNAT, Tailscale SSH to every box (`tailscale set --ssh`,
  then `ssh mp-home`), no WireGuard config, the home box can change IP / network.
- **Doesn't make the internet faster.** Tailscale is WireGuard underneath. On a direct path the ping is the
  same as `../cgnat/mp-gateway.sh`: player -> VPS + VPS -> home. PH players through a Singapore VPS:
  about 80-110 ms total. A Manila VPS is lower.
- **The VPS location decides the ping.** A box in Frankfurt or the US for Asia players adds 150+ ms each way.
- **"via DERP" in `mp-tailscale.sh ping`** = relayed, slower. Usually it turns direct after a few seconds;
  if not, the VPS firewall should allow UDP 41641 in.
- **Players can't join your tailnet** to play. A tailnet is only for your own devices (and people you invite).

## Setup

Home box (Linux PC / Pi on the home Wi-Fi, running the broker and the servers):

```sh
curl -fsSLO https://mpsamp-open.github.io/net/tailscale/mp-tailscale.sh
sudo bash mp-tailscale.sh home          # log in with the link it prints (or TS_AUTHKEY=tskey-auth-...)
```

Phone broker (Termux): install the **Tailscale** app from the Play Store, log in with the same account,
keep it connected. Rename the device to `mp-home` in the admin console.

VPS (Ubuntu / Debian, Singapore or Manila, public IPv4):

```sh
curl -fsSLO https://mpsamp-open.github.io/net/tailscale/mp-tailscale.sh
sudo bash mp-tailscale.sh gateway mp-home
bash ../cgnat/duckdns-mp.sh pin <VPS_PUBLIC_IP>     # point the region names at the VPS
```

Open on the VPS firewall / cloud security group: TCP 1883, 8883, 8884 and UDP 1922-1932, 1939,
7777-7780 (and UDP 41641 for a direct Tailscale path).

No VPS? Broker only, TCP only (no game UDP / servers): `sudo bash mp-tailscale.sh funnel` on the home box
gives `mqtts://<home>.<tailnet>.ts.net:8443`.

## Commands

| Command | What |
|---|---|
| `home` | install Tailscale, join as `mp-home`, Tailscale SSH on |
| `gateway [name]` | VPS: forward the MP ports to the home box, systemd service + 20 s health timer |
| `funnel` | home box: broker on Tailscale Funnel (TCP 8443) |
| `ping [name]` | direct or DERP, and the latency |
| `status` / `rules` / `health` | Tailscale status, re-apply the forward, check the home box now |
| `off` | remove the forward and the timers |

When the home box is offline the gateway rejects connections right away, so the game goes to the public
lobby instead of timing out. Change the ports with `GW_TCP="..." GW_UDP="..."`.

Keep the tailnet name, 100.x addresses, invite links and auth keys out of this repo.
