// 5.02.90: GTA III's own broker3.txt (assets/MP/broker3.txt, 3asia.duckdns.org) + SA's regions.txt (assets/MP), written to
// Android/data/com.rockstar.gta3/files/TYFMC/MP/broker3.txt when missing, so GTA III uses the same online lobby as SA and VC.
static const char kG3BrokerTxt[] = R"G3B(
# MP Multiplayer 5.02.91 - broker3.txt (GTA III)
# Keep it in the MP folder:  Android/data/com.rockstar.gta3/files/TYFMC/MP/broker3.txt
# The MP folder has all three: broker.txt = San Andreas, broker2.txt = Vice City, broker3.txt = GTA III.
#
# One region broker for GTA III:  Asia  3asia.duckdns.org  (143.44.193.255)
# MQTT 1883 first, TLS 8883 as the fallback for networks that block 1883.
# The 24/7 GTA III server of the GitHub workflow uses this file too.

# 1 = if the region broker is down, use the free public lobby (test.mosquitto.org, ...). Keep on.
public=1
# public = servers hosted with this file (the 24/7 ones too) are listed on the public lobby, where every
# phone meets even when it can't reach the home broker above (closed port / CGNAT). Phones still use it.
host_lobby=public

[Asia]
label=Asia - GTA III
host=3asia.duckdns.org
port=1883
tls=0
user=mp
pass=M6oehkIzqcJKSTalT8nL
# fallback for networks that block 1883
host=mqtts://3asia.duckdns.org:8883
user=mp
pass=M6oehkIzqcJKSTalT8nL
web=wss://3asia.duckdns.org:8884/mqtt
web_user=web
web_pass=GtNTBqTW6sE3y0qacB18
console=https://3asia.duckdns.org:7681/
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
# 4.12 plan: one VPS per region, each in its own city (Vultr sgp / fra / lax / syd, docs/REGIONS_VPS.md,
# HiveMQ/providers/deploy-vultr.sh). 5.02.99: that is the plan, not what runs today - the four names answer from
# the same address, and the game servers run on GitHub Actions 24/7 runners (US), playit.gg tunnels and other free
# hosts. So a label names the broker, never a city nobody checked: the mod shows the MEASURED round trip next to it
# (and "same server as ..." for names on one address). Put a city back in a label only once that region really
# has its own machine there.
# "label" = the name the mod shows.

[Asia]
label=Asia - mpsamp broker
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
label=Europe - eusamp broker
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
label=North America - nasamp broker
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
label=Oceania - ocsamp broker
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
