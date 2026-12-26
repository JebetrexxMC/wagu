# MP regions: one VPS per city (4.12)

Up to 4.11 all four region names (`mpsamp`, `eusamp`, `nasamp`, `ocsamp.duckdns.org`) pointed at the
same single connection in the Philippines (Converge, PH). Players in the Philippines got a good ping,
everybody else connected across an ocean to that one line, whatever region they picked.

4.12 moves each region to its own VPS in its own city:

| Region in the mod | City | DuckDNS name | Vultr | Misaka | OVHcloud | Hetzner |
|---|---|---|---|---|---|---|
| Asia - Singapore | Singapore | mpsamp.duckdns.org | `sgp` | SIN03 | SGP1 | `sin` |
| Europe - Frankfurt | Frankfurt | eusamp.duckdns.org | `fra` | FRA13 / FRA02 | DE1 (Frankfurt) | `nbg1` / `fsn1` (closest, no Frankfurt) |
| North America - Los Angeles | Los Angeles | nasamp.duckdns.org | `lax` | LAX02 / LAX07 | - (Hillsboro) | - (`hil` Hillsboro) |
| Oceania - Sydney | Sydney | ocsamp.duckdns.org | `syd` | - | SYD1 | - |

Providers: [Vultr](https://vultr.com) (the only one with all 4 cities), [Misaka Network](https://misaka.io),
[OVHcloud](https://ovhcloud.com), [Hetzner](https://hetzner.com). Locations from
[Vultr data centers](https://www.vultr.com/features/datacenter-regions/),
[Misaka locations](https://www.misaka.io/locations),
[OVHcloud Public Cloud regions](https://www.ovhcloud.com/en/public-cloud/regions-availability/),
[Hetzner Cloud locations](https://docs.hetzner.com/cloud/general/locations/).

Each VPS runs the same kit as before (`HiveMQ/vps-setup.sh`): HiveMQ (MQTT TCP 1883, TLS 8883,
WebSocket 8884), the 24/7 game servers on **UDP** 1922 / 1930 / 1931 / 1932 (direct UDP, the fastest path),
MpBridge (server lists of all regions), the XDP flood filter and the network tuning.

## Option A: all 4 on Vultr, one command

```bash
git clone --depth 1 --filter=blob:none --sparse https://github.com/JebetrexxMC/wagu && cd wagu && git sparse-checkout set HiveMQ
export VULTR_API_KEY=...      # my.vultr.com > Account > API
export DUCKDNS_TOKEN=...      # duckdns.org (the account that owns mpsamp / eusamp / nasamp / ocsamp)
bash HiveMQ/providers/deploy-vultr.sh            # asia europe na oceania
bash HiveMQ/providers/deploy-vultr.sh --list     # names, cities, IPs
```

It makes one firewall group (`mp-regions`, the ports above + UDP 7777 / 7780 for open.mp cross-play),
4 servers (`PLAN=vc2-1c-2gb` by default, Ubuntu 24.04) and points each DuckDNS name at its server.
Setup runs by itself on first boot (about 5 minutes): `ssh root@IP tail -f /var/log/mp-firstboot.log`.

### Option A on Windows / phone-free PC: one program, no bash

`mp-deploy-vultr` does the same as `deploy-vultr.sh`, built on Vultr's official Go library
[govultr](https://github.com/vultr/govultr) (v3.34.0). Download
[mp-deploy-vultr-4.12.zip](https://github.com/JebetrexxMC/wagu/raw/main/release/mp-deploy-vultr-4.12.zip)
(`mp-deploy-vultr-windows-amd64.exe`, `-linux-amd64`, `-darwin-arm64` inside), double-click it, paste the
Vultr API key and the DuckDNS token when asked. `mp-deploy-vultr --list` shows the IPs; `asia oceania`
creates only those. Source: `HiveMQ/providers/vultr-go/` (`bash build.sh`, Go 1.23+).

## Option A2: Hetzner (3 regions) or OVHcloud (3 regions)

Mix providers if you like: each script only creates the regions you name, with the same firewall
ports, `user-data.sh` and DuckDNS step as the Vultr one.

```bash
# Hetzner Cloud (API token: Console > project > Security > API tokens, Read & Write)
export HCLOUD_TOKEN=...
bash HiveMQ/providers/deploy-hetzner.sh asia europe na   # sin cpx12, fsn1 cpx12, hil cpx11 (Hillsboro)
bash HiveMQ/providers/deploy-hetzner.sh --list

# OVHcloud Public Cloud (OpenStack, Anti-DDoS included): download the OpenStack RC file of a
# Public Cloud user first (Control Panel > Public Cloud > Users & Roles)
pip install python-openstackclient && source openrc.sh
bash HiveMQ/providers/deploy-ovh.sh asia europe oceania  # SGP1, DE1 Frankfurt, SYD1 Sydney
```

Hetzner has no Australia location and OVHcloud's North America regions are on the separate US
account (`NA_REGION=US-WEST-OR-1` with that account's RC file). A full set from two providers, for
example: OVHcloud for Asia / Europe / Oceania plus Hetzner `hil` or Vultr `lax` for North America
(`bash HiveMQ/providers/deploy-vultr.sh na`). API references:
[Hetzner Cloud API](https://docs.hetzner.cloud/) (same API as `hcloud-go` / `hcloud-python`),
[OVHcloud Public Cloud with OpenStack](https://help.ovhcloud.com/csm/en-public-cloud-compute-prepare-openstack-api-environment?id=kb_article_view&sysparm_article=KB0050995).

Misaka Network (LAX02, SIN03, FRA13) has no script: order the KVM VPS in the portal and use Option B
(paste `user-data.sh` as cloud-init, or run it as root over SSH: `REGION` and `DUCKDNS_TOKEN` filled in).

## Option B: any provider, by hand

1. Create an Ubuntu 24.04 / Debian 12 server in the city (table above), 2 GB RAM or more.
2. Paste `HiveMQ/providers/user-data.sh` as **User data / Startup script / Cloud-init**, with
   `REGION="asia"` (or `europe`, `na`, `oceania`) and your `DUCKDNS_TOKEN`.
3. Open the ports in the provider's firewall: TCP 22 80 1883 8883 8884 7681, UDP 1922 1930 1931 1932 7777 7780.

Without the token, change the 4 names on duckdns.org yourself (one IP each).

## 5.02.99: Singapore Asia server on Ubuntu 26.04, one click

Today the Asia region (`mpsamp.duckdns.org`) runs on the current Asia host, a Converge line in the
Philippines. It stays the Asia server until a Singapore VM is up and checked. Real ICMP ping from Philippine
probes ([globalping.io](https://globalping.io), measured 2026-12-26):

| Target | Manila (Huawei Cloud) | Quezon City (Converge) | Cebu (Globe) | Other PH probe |
|---|---|---|---|---|
| current Asia host `mpsamp.duckdns.org` | 18 ms | 28 ms | - | Butuan 30 ms, Angeles 25 ms |
| Vultr Singapore `sgp-ping.vultr.com` | 33 ms | - | 46 ms | Butuan 58 ms |
| Hetzner Singapore `sin-speed.hetzner.com` | - | - | 42 ms | Taguig (PLDT) 77 ms |
| Oracle `ap-singapore-1` (object storage) | 57 ms | 30 ms | - | Calamba (Converge) 35 ms, Cebu (Smart) 82 ms |

So Singapore gives Philippine players about 30-60 ms (carrier dependent) - a bit more than a server inside
the Philippines, but a datacenter line that is always on and much closer for the rest of Asia.

### Run it

1. Add ONE cloud login as a repository secret (Settings > Secrets and variables > Actions > New repository secret):

   | Cloud | Price (Singapore) | Secrets |
   |---|---|---|
   | Oracle Cloud Always Free | $0: Ampere A1 2 OCPU / 12 GB arm64 ([Always Free](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier_topic-Always_Free_Resources.htm)), only in the account's **home region** - pick **Singapore (ap-singapore-1)** at sign-up, it cannot be changed later | `OCI_USER` `OCI_TENANCY` `OCI_FINGERPRINT` `OCI_REGION` (= `ap-singapore-1`) `OCI_KEY` (Profile > My profile > API keys > Add API key) |
   | Vultr `sgp` | `vc2-1c-2gb` 1 vCPU / 2 GB, $10/month ($0.014/h) ([pricing](https://www.vultr.com/pricing/)) | `VULTR_API_KEY` (my.vultr.com > Account > API; Access Control: allow all, GitHub runners change IP) |
   | Hetzner `sin` | `cpx12` 1 vCPU / 2 GB, EUR 15.99/month excl. VAT, 0.5 TB traffic ([Singapore](https://www.hetzner.com/cloud-singapore/)) | `HCLOUD_TOKEN` (Console > project > Security > API tokens, Read & Write) |

   Recommended too: `MP_BRIDGE_PASS` + `MP_ADMIN_PASS` (the same values as the other region servers),
   `DUCKDNS_TOKEN` (the duckdns.org account that owns `mpsamp`), `VPS_SSH_KEY` (private SSH key; without it
   the run makes a one-time key and later runs cannot log in to the VM). Optional variable `MP_EMAIL`.
2. Actions > **MP Asia Singapore server** > Run workflow (provider `auto` = Oracle if its secrets exist, else Vultr,
   else Hetzner). Without any cloud secret the run stops in the first step and lists exactly these secrets.
3. The run creates (or reuses) the VM `mp-asia-sg` in Singapore with **Ubuntu 26.04 LTS** (Vultr `os_id` 2760,
   Hetzner image `ubuntu-26.04`; Oracle had no 26.04 platform image yet, so it logs
   "falling back to Ubuntu 24.04" and uses 24.04), opens the ports, copies the kit + server source over SSH and runs
   `HiveMQ/install.sh --region Asia` with the Asia logins of `regions.txt`. It points `mpsamp-sg.duckdns.org`
   at the VM (plus a 5-minute updater on the VM) and prints the ping in the run summary: UDP 1922 game query
   and MQTT login from the runner (a US machine, so ~170-200 ms there is normal) and an ICMP ping from real
   Philippine probes.

Same thing from a PC: `export VULTR_API_KEY=...; bash HiveMQ/providers/deploy-sg.sh` (or `HCLOUD_TOKEN`, or the `OCI_*` values).
Oracle often answers "Out of host capacity" for free A1 servers: the run keeps asking for `oracle_minutes`
(default 50), then ends with a note to run it again.

### Switching Asia to Singapore

How the mod uses the `[Asia]` block of `regions.txt` (`src/net/online.cpp`):

- every `host=` line in a region block is one more broker of that region (Asia already has two: `mqtt` 1883
  and the `mqtts` 8883 fallback, the same machine);
- the region ping in the menu is the **lowest** TCP connect time over all hosts of the region;
- but the phone connects to the hosts of its region **in file order** (on purpose: a host and the players who
  want the same region must land on the same broker). A second host only takes over when the first does not answer.

So adding the Singapore VM as a second `host=` at the end of `[Asia]` makes it a failover only (and the region
ping would show the faster host while the phone still uses the first). Two ways that work:

- **A (recommended, nothing in the mod or regions.txt changes):** when the Singapore VM is checked (the run
  summary shows UDP 1922 + MQTT answering), run the workflow again with `switch_asia` = true and `bridge` =
  true. It moves `mpsamp.duckdns.org` to the VM. Stop the DuckDNS updater and MpBridge on the current Asia host
  (otherwise it moves `mpsamp` back, and two bridges copy every listing twice). Back: point `mpsamp` at the old IP again.
- **B (both stay):** put the Singapore `host=` lines (e.g. `host=mpsamp-sg.duckdns.org` and
  `host=mqtts://mpsamp-sg.duckdns.org:8883`) **first** in `[Asia]` and keep `mpsamp` after them as failover.
  The two Asia brokers must be bridged so both lists show every server: add
  `EXTRA_BROKERS="Asia-SG=mpsamp-sg.duckdns.org"` to `/etc/mp-hivemq/mp.env` on the server that runs MpBridge
  (`RUN_BRIDGE=1`, same `BRIDGE_PASS` on both) and run `install.sh` there again. The region labels in
  `regions.txt` are kept by the region / ping work (branch `real-ping`); change them there.

## DuckDNS note

DuckDNS ([server code](https://github.com/BenjaminHCCarr/duckdns-mirror), `UpdateServlet`) takes the
address the update comes **from** when `ip=` is empty. If that request goes out over IPv6, only the
AAAA record changes and the A record (IPv4) stays on the old address. `user-data.sh` therefore
sends it with `curl -4`, retries until the answer is `OK`, and repeats it every 5 minutes (cron).
If Docker is already installed on the VPS it uses the
[linuxserver/docker-duckdns](https://github.com/linuxserver/docker-duckdns) container instead
(`SUBDOMAINS`, `TOKEN`, `UPDATE_IP=ipv4`, every 5 minutes with jitter):

```bash
docker run -d --name=mp-duckdns --net=host -e SUBDOMAINS=mpsamp -e TOKEN=your-token -e UPDATE_IP=ipv4 \
  --restart unless-stopped lscr.io/linuxserver/duckdns:latest
```

One subdomain per VPS (`mpsamp` on the Singapore one, `eusamp` on Frankfurt, `nasamp` on Los Angeles,
`ocsamp` on Sydney). Never put all four names in one updater, that is what tied them to one IP.

## Check

- `getent hosts mpsamp.duckdns.org eusamp.duckdns.org nasamp.duckdns.org ocsamp.duckdns.org` = 4 different IPs.
- MP Launcher > region pin: each region shows its own ping. A region still on the same machine as
  another one is shown as "same server as Asia" and Auto never picks it (4.12).
- An older machine can stay as a 5th, private server; it is no longer the lobby of all 4 regions.
