# Cloudflare as an extra wire for the MP 24/7 servers (phone tutorial)

Cloudflare becomes one more way in, next to playit / frp / the MP lobby. It works over Wi-Fi, mobile data and LAN.
The runner gets a fixed private address, **10.77.0.1**. Players who use the free Cloudflare One app can join:

- PC (open.mp launcher / SA-MP 0.3.7 / 0.3.DL): `10.77.0.1:7778`
- Phones (MP mod): `10.77.0.1:7780`

Code: `server/cloudflare_tunnel.sh`, started by `.github/workflows/mp-247-servers.yml` when the secret `CF_TUNNEL_TOKEN` exists.

## Works for every MP server, not only open.mp (5.02.91)

The mod finds the Cloudflare route by itself (`src/net/online.cpp`):

- **Featured 24/7 servers** (MP LAN Server 1922, Brief Case War 1930, MW3 1931, Mega Vil 1932, Day Z 1933, Rocket League 1934, GTA III 7779, VICE City 7777) and **open.mp crossplay** (7778 / 7780): the runner announces `^10.77.0.1` in the lobby listing.
- **Your own public server from the mod** (a phone hosting from the Internet list): if the host phone has the Cloudflare One app on, it announces its Cloudflare address (`100.96.x.x`).
- A player who also has the app on tests that address every 15 s (same check as the 24/7 direct UDP) and uses it when it answers and is faster than the relay. The list then shows the measured ping.
- Without the app nothing changes: relay / playit / frp as before. Older phones ignore the new `^` part of the listing. To turn it off on a device: env `MP_NO_CF=1`.

You still pick servers from the normal Internet list. You only type `10.77.0.1:port` by hand on PC (open.mp launcher).

## Will the ping drop from 300 ms to 50 ms?

No. Cloudflare does not move the server. Ping mostly comes from distance:

| Path | Typical ping from the Philippines |
| --- | --- |
| Phone -> playit relay -> GitHub runner (US) | 200-350 ms |
| Phone -> Cloudflare Manila -> Cloudflare backbone -> GitHub runner (US) | about 180-250 ms, often more stable |
| Phone -> server on a Singapore / Manila VPS | 30-60 ms |

What Cloudflare helps with: fewer bad routes, less jitter and packet loss, and no open port or CGNAT problem.
If you want about 50 ms, put the server in Asia (`mp-region-vps.yml` / `oracle-claim.yml`, Oracle Singapore) and keep Cloudflare as the extra wire.

Limits:
- Public Cloudflare UDP for any game port (Spectrum) needs the Enterprise plan. On Free, players need the Cloudflare One app.
- Cloudflare says Tunnel handles UDP one flow at a time. That is fine for one open.mp server with normal player counts, but it is not made for heavy UDP.

## Part A - Create the tunnel (about 10 taps, done once)

1. Open `https://one.dash.cloudflare.com` in Chrome on your phone and sign in. If it asks, choose a team name (for example `wagu-mp`) and the **Free** plan. That team name is your login domain: `wagu-mp.cloudflareaccess.com`.
2. Tap the menu (three lines, top left), then **Networks** > **Tunnels** (it can also be called **Connectors**).
3. Tap **Create a tunnel** > **Cloudflared**. Name: `mp-247`. Tap **Save tunnel**.
4. On the install page, pick any OS. Long-press the command and copy it. It has a long token after `--token` (starts with `eyJ`). Copy only that token.
5. Tap **Next**. Skip "Public hostname" (that is for HTTP). Open the **Private networks** / **CIDR** tab and add `10.77.0.1/32`. Save.

## Part B - Put the token in GitHub (5 taps)

1. Open `https://github.com/ThirtyFoxMCx00E1/wagu/settings/secrets/actions` (use "Desktop site" in Chrome if the page looks cut off).
2. Tap **New repository secret**.
3. Name: `CF_TUNNEL_TOKEN`. Secret: paste the `eyJ...` token. Tap **Add secret**.
4. Go to **Actions** > **MP 24/7 featured servers** > **Run workflow** (or wait for the next shift).
5. In the run log you should see `cloudflare: tunnel started`, then `cloudflare: running, 4 edge connections`. In the Cloudflare dashboard the tunnel shows **Healthy**.

## Part C - Let UDP and 10.77.0.1 pass (one time)

1. Zero Trust dashboard > **Settings** (or **Traffic policies**) > **Traffic settings**: turn on **Allow Secure Web Gateway to proxy traffic** and tick **TCP** and **UDP**.
2. **Settings** > **WARP Client** (Devices) > **Device enrollment permissions** > **Manage** > add a rule: **Emails ending in** `@gmail.com` (or list your players' emails). Login method: **One-time PIN**.
3. **WARP Client** > **Default profile** > **Split Tunnels** > **Manage**. By default Cloudflare skips all `10.x.x.x` addresses, so the game would not go through. Switch the mode to **Include IPs and domains** and add `10.77.0.0/24` (24/7 servers) and `100.96.0.0/12` (phones hosting their own server). Now only game traffic goes through Cloudflare, and normal browsing stays on your own internet.

4. For servers hosted on a phone: **Settings** > **Network** (Firewall) > turn on **Allow all Cloudflare One traffic to reach enrolled devices** (device-to-device, also called WARP-to-WARP). Without it, only the 24/7 servers work through Cloudflare.

## Part D - Every player (phone or PC)

1. Install **Cloudflare One** (the Cloudflare One Agent app) from Play Store / App Store, or WARP on PC. Do not use the normal 1.1.1.1 app.
2. Open it > **Login with Cloudflare Zero Trust** > team name `wagu-mp` > enter your email > enter the PIN from the email.
3. Turn the switch **on** (Connected).
4. MP mod: open the Internet list as usual. Servers reachable through Cloudflare are used by themselves. PC: join `10.77.0.1:7778`.
5. Hosting your own server: keep the app on while you host, so players on the app can reach you directly.

This works the same on Wi-Fi, mobile data or LAN, because the app connects out to Cloudflare.

## Part E - Asia: the home box on Cloudflare (NetWire 1.5)

The runner is in the US, so `10.77.0.1` can't get under ~180 ms from the Philippines. The home line in the
Philippines can: make a second tunnel `mp-home` with the private network `10.77.0.2/32` and run
`sudo CF_HOME_TOKEN=eyJ... bash mp-cloudflare.sh home` on the home box. Players on the app then reach the
home broker / servers through Cloudflare Manila (about 20-60 ms in PH). Full steps: `net/cloudflare/README.md`.

## Turn it off

Repository variable `CLOUDFLARE` = `off`, or delete the `CF_TUNNEL_TOKEN` secret.
