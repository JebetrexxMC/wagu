# MP + Cloudflare (optional) - phone tutorial

Everything here is optional. If you add none of the secrets below, the "MP region VPS" workflow and
`HiveMQ/install.sh` work exactly as before (DuckDNS names, direct ports).

## Read this first: what Cloudflare does and does not do

- Cloudflare does not lower your game ping. The game talks to the region VPS over UDP
  (1922 / 1930 / 1931 / 1932, open.mp 7777 / 7778 / 7780), and those ports always stay direct.
- Cloudflare does not carry UDP on the free plan. Tunnel public hostnames only carry HTTP / WebSocket / TCP,
  and Spectrum (UDP proxy) is Enterprise only. Never turn on the orange cloud for a game name.
- Low ping comes from the VPS city: Asia players need the Singapore VPS (`mpsamp`), see
  [REGIONS_VPS.md](REGIONS_VPS.md).
- What Cloudflare adds:
  1. Tunnel: the website lobby (MQTT over WebSocket) on `wss://<your name>/mqtt` on port 443, which
     works on Wi-Fi / school / office networks that block 8000 / 8884. The VPS does not need a new open port
     (cloudflared only dials out).
  2. DNS: a name on your own domain (for example `mpsamp.example.com`) that points at the VPS, next to the
     DuckDNS name. It is DNS only (grey cloud), so UDP still goes straight to the VPS.

You need a free Cloudflare account and a domain added to it (a DuckDNS name can't be added to Cloudflare).

## Secret names

| Name | Type | What for |
|---|---|---|
| `CF_TUNNEL_TOKEN_ASIA` (`_EUROPE`, `_NA`, `_OCEANIA`) | secret | Tunnel token for one region's VPS (recommended: one tunnel per region) |
| `CF_TUNNEL_TOKEN` | secret | Tunnel token used for every region that has no own `CF_TUNNEL_TOKEN_<REGION>` |
| `CF_API_TOKEN` | secret | API token with Zone -> DNS -> Edit |
| `CF_ZONE_ID` | secret | Zone ID of your domain |
| `CF_DOMAIN` | variable | your domain, for example `example.com` |

The DNS part only runs when all three of `CF_API_TOKEN`, `CF_ZONE_ID` and `CF_DOMAIN` are set.

## Part 1: create the tunnel (Cloudflare app / browser on your phone)

Use Chrome or Safari on [dash.cloudflare.com](https://dash.cloudflare.com). Tip: in the browser menu tap
"Desktop site" if a menu is hidden.

1. Log in, tap the menu (three lines, top left).
2. Tap Zero Trust, then Networks, then Tunnels. (On the newer dashboard it is
   Networking -> Tunnels.)
3. Tap Create a tunnel.
4. Pick Cloudflared, tap Next.
5. Name it, for example `mp-asia` (one tunnel per region VPS), tap Save tunnel.
6. You now see install commands for an operating system. Do not run them. Long-press the command box,
   tap Copy, paste it into a notes app, and keep only the long text after `--token ` or `install `
   (it starts with `eyJ`). That is the tunnel token.
7. Tap Next (the page may say "no connector" for now; that is fine until the workflow runs).

### Add the public hostname (where WSS goes)

8. On the same tunnel, open Public Hostname (newer dashboard: Routes tab -> Add route ->
   Published application) and tap Add a public hostname.
9. Subdomain: `ws-mpsamp` (use a different name from the DNS-only game name in Part 2, a name can't be both).
   Domain: your domain. Path: leave empty.
10. Service: Type `HTTP`, URL `localhost:8000`, so the full service is `http://localhost:8000`.
    That is the plain HiveMQ MQTT-over-WebSocket listener (path `/mqtt`). Cloudflare adds the TLS on 443.
11. Tap Save hostname.

The website / clients then use `wss://ws-mpsamp.example.com/mqtt` (port 443) with the normal `web` / `mp`
logins from `docs/regions.txt`.

Optional extra hostnames on the same tunnel (same steps, Add a public hostname):

- web console (ttyd): service `https://localhost:7681`, then under Additional application settings ->
  TLS turn on No TLS Verify (ttyd uses the DuckDNS certificate). It keeps its own password; adding a
  Cloudflare Access policy in front is a good idea.

## Part 2: API token for DNS (optional)

1. On dash.cloudflare.com tap your profile icon (top right) -> My Profile -> API Tokens.
2. Tap Create Token, then Use template next to Edit zone DNS.
3. Permissions: Zone -> DNS -> Edit (already filled in).
4. Zone Resources: Include -> Specific zone -> your domain.
5. Tap Continue to summary, then Create Token. Copy the token now (it is shown only once).
6. Zone ID: go back to the home page, tap your domain, scroll down on the Overview page: API section ->
   Zone ID -> tap Click to copy.

The workflow makes or updates an A record `<name>.<CF_DOMAIN>` -> VPS IP with proxy off
(grey cloud, DNS only). The name is the region's DuckDNS name: `mpsamp`, `eusamp`, `nasamp`, `ocsamp`.
Do not switch it to orange (Proxied): that would cut the game UDP ports.

## Part 3: add the GitHub secrets on your phone

The GitHub app can't edit secrets, use the browser:

1. Open github.com, go to the repo, tap the three dots (or "Desktop site" in the browser menu) -> Settings.
2. Secrets and variables -> Actions.
3. Secrets tab -> New repository secret:
   - Name `CF_TUNNEL_TOKEN_ASIA` (or the region you set up), Secret = the `eyJ...` token -> Add secret.
   - Name `CF_API_TOKEN`, Secret = the API token -> Add secret.
   - Name `CF_ZONE_ID`, Secret = the Zone ID -> Add secret.
4. Variables tab -> New repository variable: Name `CF_DOMAIN`, Value `example.com` -> Add variable.

One tunnel token = one tunnel. Make one tunnel per region (`mp-asia`, `mp-eu`, ...) with its own hostname
(`ws-mpsamp`, `ws-eusamp`, ...) and save each token as `CF_TUNNEL_TOKEN_ASIA`, `CF_TUNNEL_TOKEN_EUROPE`,
`CF_TUNNEL_TOKEN_NA`, `CF_TUNNEL_TOKEN_OCEANIA`. If you only set `CF_TUNNEL_TOKEN`, every region VPS joins
the same tunnel and Cloudflare spreads one hostname across all of them (an Asia phone could land on the
Europe broker) - fine for one VPS, not for four.

## Part 4: run it

1. GitHub -> Actions -> MP region VPS -> Run workflow, pick the region, enter the VPS IP, Run.
2. The log shows "Cloudflare Tunnel is running" and, with DNS set, "`mpsamp.example.com` -> IP (DNS only)".
3. In the Cloudflare tunnel list the tunnel turns Healthy.
4. Optional: in `net/wires.txt` remove the `#` in front of the `asia-cf-wss` line and put in your hostname,
   so NetWire probes the WSS endpoint.

## On the VPS

- Service: `systemctl status mp-cloudflared`, logs `journalctl -u mp-cloudflared -f`.
- Token: `/etc/mp-hivemq/cloudflared.token` (root only). Delete or change the tunnel in the dashboard and
  the old token stops working.
- Switch off: put `CF_TUNNEL=0` in `/etc/mp-hivemq/mp.env` and run install.sh again.
- cloudflared needs outbound port 7844 (UDP/TCP) to Cloudflare; most VPS providers allow it.

## Troubleshooting

- Tunnel stays Inactive / Down: wrong token (copied with extra text) or port 7844 blocked outbound.
- 502 on the hostname: the service must be `http://localhost:8000` (not https, not 8884).
- WebSocket connects but login fails: use path `/mqtt` and the logins from `docs/regions.txt`.
- DNS step warns "Authentication error": the API token needs Zone -> DNS -> Edit on that same zone, and
  `CF_ZONE_ID` must belong to `CF_DOMAIN`.
- Ping still high: expected, Cloudflare doesn't change the game path. Pick the region VPS closest to the
  players (Singapore for Asia).

Cloudflare docs: [Create a tunnel (dashboard)](https://developers.cloudflare.com/cloudflare-one/networks/connectors/cloudflare-tunnel/get-started/create-remote-tunnel/).
