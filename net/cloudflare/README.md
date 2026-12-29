# NetWire 1.5 - Cloudflare home lane (Asia region without a VPS)

The MP Cloudflare Zero Trust team (`wagu-mp`) already gives the 24/7 GitHub runner the address
`10.77.0.1` (`server/cloudflare_tunnel.sh`, secret `CF_TUNNEL_TOKEN`). Every shift's log shows
`cloudflare: running, 4 edge connections`. That runner is in a US data centre (Azure centralus), so
Cloudflare can't make it close to Asia: about 180-250 ms from the Philippines, steadier than playit.

**The Asia gain comes from the home box.** The home line in the Philippines (Converge, behind CGNAT)
runs a second tunnel and gets `10.77.0.2`:

```
player in PH / SEA (Cloudflare One app) -> Cloudflare Manila / Singapore -> tunnel mp-home -> home box (broker + servers)
```

No VPS, no port forward, no public IP. A player in the Philippines stays inside the Philippines (Cloudflare
has Manila and Cebu data centres), so the ping is close to a direct local connection. The game needs no update:
the mod already joins any `10.77.0.x` server it finds in the lobby listing when the player has the app on.

| What | Path | Typical ping from PH |
|---|---|---|
| 24/7 runner (US) via playit | relay | 200-350 ms |
| 24/7 runner (US) via Cloudflare `10.77.0.1` | Cloudflare Manila -> US | 180-250 ms |
| Home box via Cloudflare `10.77.0.2` | Cloudflare Manila -> home | about 20-60 ms |
| Home box via a Singapore VPS gateway (ZeroTier / Tailscale / WireGuard) | VPS -> home | 80-110 ms |

Limits: only players with the **Cloudflare One** app logged in to `wagu-mp` use this lane (everyone
else keeps the public lobby / relay). Public Cloudflare UDP without the app (Spectrum) needs the Enterprise
plan. Cloudflare Tunnel is fine for one server's normal UDP traffic, not for very heavy UDP.

## Set up (once)

1. [one.dash.cloudflare.com](https://one.dash.cloudflare.com) -> **Networks** -> **Tunnels** -> **Create a tunnel** ->
   **Cloudflared**, name `mp-home`. Copy the token after `--token` (starts with `eyJ`).
   Use a NEW tunnel, not the runner's `mp-247` token.
2. In the tunnel -> **Private networks** / **CIDR** -> add `10.77.0.2/32`.
3. The WARP split tunnel already includes `10.77.0.0/24` (CLOUDFLARE_TUTORIAL.md Part C), so nothing else changes.
4. Home box (Linux PC / Pi on the home network, root):

   ```sh
   curl -fsSLO https://mpsamp-open.github.io/net/cloudflare/mp-cloudflare.sh
   sudo CF_HOME_TOKEN=eyJ... bash mp-cloudflare.sh home
   ```

   It installs cloudflared (amd64 / arm64 / arm), adds `10.77.0.2` on a dummy card, keeps the token in
   `/etc/mp-cloudflare.env` (0600) and runs the `mp-cloudflared` service (starts on boot, restarts itself).
5. `mp-cloudflare.sh check` lists the Cloudflare cities the tunnel uses. You want **MNL** / **SIN** /
   **HKG** etc. If it shows US / EU cities, the ISP route is bad (try again later or run the service with
   `--protocol http2`).

Players with the app on reach the home box at broker `10.77.0.2:1883`, MP `10.77.0.2:1922`, open.mp
`10.77.0.2:7777` (PC: type it in the open.mp launcher).

A phone hosting from Termux needs no tunnel: the Cloudflare One app on the phone gives it a `100.96.x.x`
address and the mod announces it (WARP-to-WARP must be on, Part C step 4).

## Commands

| Command | What |
|---|---|
| `home` | install, address, service (needs `CF_HOME_TOKEN`) |
| `check` | Cloudflare cities in use (Asia or not) |
| `status` | service, edge connections, address |
| `off` | stop the service and remove `10.77.0.2` |

The runner's `cloudflare_tunnel.sh status` now also prints its Cloudflare cities.
