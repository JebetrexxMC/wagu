// 5.02.90: the same broker.txt / regions.txt as MP San Andreas (assets/MP), written to
// Android/data/com.rockstargames.gta3/files/TYFMC/MP/ when missing, so GTA III uses the same online lobby as SA and VC.
static const char kG3BrokerTxt[] = R"G3B(
# MP Multiplayer 4.05.1 - broker.txt
# Put this file in:  Android/data/com.rockstargames.gta3/files/TYFMC/MP/broker.txt (GTA III)
# (same folder as servers.txt).
#
# 4.05.1: the 4 region brokers are set here, one block per region. Picking a region with the region
# icon in the MP launcher (Asia / Europe / NA / Oceania) moves the lobby to THAT region's broker, so
# each region has its own server list (internet + custom servers); Auto = the lowest ping region.
# With blocks here the mod doesn't download regions.txt - copy the new blocks in when it changes:
#   https://mpsamp-open.github.io/regions.txt
#
#   Asia     mpsamp.duckdns.org      Europe   eusamp.duckdns.org
#   NA       nasamp.duckdns.org      Oceania  ocsamp.duckdns.org

# 1 = if every region broker is down, use the free public lobby (broker.hivemq.com, ...). Keep on.
public=1

[Asia]
host=mpsamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://mpsamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://mpsamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://mpsamp.duckdns.org:7681/

[Europe]
host=eusamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://eusamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://eusamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://eusamp.duckdns.org:7681/

[NA]
host=nasamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://nasamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://nasamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://nasamp.duckdns.org:7681/

[Oceania]
host=ocsamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://ocsamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://ocsamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://ocsamp.duckdns.org:7681/
)G3B";
static const char kG3RegionsTxt[] = R"G3R(
# MP Multiplayer - regional brokers (2.22). Downloaded by the mod (2.20+) at every start; it
# measures the ping of every region and uses the fastest one. Termius + Termux read it too.
# Server lists are shared between the regions by MpBridge (runs on the Asia server).
#
#   Asia     mpsamp.duckdns.org      Europe   eusamp.duckdns.org
#   NA       nasamp.duckdns.org      Oceania  ocsamp.duckdns.org
#
# host / port / tls / user / pass -> the mod (MQTT 1883; second host = TLS 8883 fallback)
# web / web_user / web_pass       -> the website (secure WebSocket 8884)
# console                         -> web terminal of the region's HiveMQ server (login admin)
# The "mp" and "web" logins are public on purpose: the broker's topic rules limit what they can do.
# The bridge / admin / console passwords are NOT here (they stay in mp.env on the servers).
# A region that is down is skipped; if all are down the mod uses the free public lobby.
#
# 4.12: one VPS per region, each in its own city (fast UDP 1922 game servers + MQTT 1883):
#   Asia     Singapore     Vultr sgp  | Hetzner sin  | Misaka SIN03 | OVHcloud SGP1
#   Europe   Frankfurt     Vultr fra  | Misaka FRA13 | OVHcloud DE1 | Hetzner nbg1 / fsn1 (closest)
#   NA       Los Angeles   Vultr lax  | Misaka LAX02 (OVHcloud / Hetzner: Hillsboro, Oregon)
#   Oceania  Sydney        Vultr syd  | OVHcloud SYD1
# Deploy all 4 with one command: HiveMQ/providers/deploy-vultr.sh (docs/REGIONS_VPS.md).
# "label" = the name the mod shows. Two regions on the same IP are shown as "same server as ...".

[Asia]
label=Asia - Singapore
host=mpsamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://mpsamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://mpsamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://mpsamp.duckdns.org:7681/

[Europe]
label=Europe - Frankfurt
host=eusamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://eusamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://eusamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://eusamp.duckdns.org:7681/

[NA]
label=North America - Los Angeles
host=nasamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://nasamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://nasamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://nasamp.duckdns.org:7681/

[Oceania]
label=Oceania - Sydney
host=ocsamp.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://ocsamp.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://ocsamp.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://ocsamp.duckdns.org:7681/
)G3R";
