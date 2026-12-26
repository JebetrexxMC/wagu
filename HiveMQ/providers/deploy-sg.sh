#!/usr/bin/env bash
# MP 5.02.99: the Singapore Asia server on Ubuntu 26.04 LTS in one command (also run by
# .github/workflows/mp-asia-sg.yml). Creates ONE VM in Singapore, installs HiveMQ + the 24/7 server with
# install.sh, points DuckDNS, then measures the real ping (UDP 1922 game query + MQTT login).
#
# Provider (PROVIDER=auto picks the first one whose login is set, free first):
#   oracle   Oracle Cloud Always Free, home region ap-singapore-1, Ampere A1 2 OCPU / 12 GB arm64 - $0
#            OCI_USER OCI_TENANCY OCI_FINGERPRINT OCI_REGION OCI_KEY (Profile > API keys)
#   vultr    Vultr Singapore (sgp), vc2-1c-2gb 1 vCPU / 2 GB - $10/month ($0.014/h)
#            VULTR_API_KEY (my.vultr.com > Account > API)
#   hetzner  Hetzner Singapore (sin), cpx12 1 vCPU / 2 GB - EUR 15.99/month excl. VAT, 0.5 TB traffic
#            HCLOUD_TOKEN (console.hetzner.com > project > Security > API tokens, Read & Write)
#   ssh      any Ubuntu VM you already have (any provider): SG_IP=1.2.3.4, SSH_USER=root, VPS_SSH_KEY (never auto)
# Ubuntu 26.04 LTS is used where the provider has it (Vultr os_id 2760, Hetzner image ubuntu-26.04);
# otherwise 24.04 with a clear log line (Oracle had no 26.04 platform image yet in Dec 2026).
#
# Optional: DUCKDNS_TOKEN (DUCK_NAME.duckdns.org -> the VM, default mpsamp-sg), SWITCH_ASIA=1 (also move
# mpsamp.duckdns.org = the Asia region of the mod to the VM), VPS_SSH_KEY (private key; else a one-time key),
# MP_BRIDGE_PASS / MP_ADMIN_PASS (the same as on the other region servers), MP_EMAIL, PLAN, SG_NAME, RUN_BRIDGE.
#   bash HiveMQ/providers/deploy-sg.sh            # create / reuse + install + measure
#   bash HiveMQ/providers/deploy-sg.sh --check    # only say which provider would be used
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"; KIT="$(cd "$DIR/.." && pwd)"; REPO="$(cd "$KIT/.." && pwd)"
PROVIDER="${PROVIDER:-auto}"; SG_NAME="${SG_NAME:-mp-asia-sg}"; UBUNTU="${UBUNTU:-26.04}"
DUCK_NAME="${DUCK_NAME-mpsamp-sg}"; SWITCH_ASIA="${SWITCH_ASIA:-0}"; RUN_BRIDGE="${RUN_BRIDGE:-0}"
ORACLE_MINUTES="${ORACLE_MINUTES:-50}"
WORK="${WORK:-$(mktemp -d)}"; SUMMARY="${GITHUB_STEP_SUMMARY:-/dev/null}"
say() { echo "== $*"; }
warn() { if [ -n "${GITHUB_ACTIONS:-}" ]; then echo "::warning::$*"; else echo "WARNING: $*"; fi; }
die() { if [ -n "${GITHUB_ACTIONS:-}" ]; then echo "::error::$1"; else echo "ERROR: $1"; fi; exit "${2:-1}"; }
out() { [ -n "${GITHUB_OUTPUT:-}" ] && echo "$1=$2" >> "$GITHUB_OUTPUT"; return 0; }
for c in curl jq ssh ssh-keygen tar python3; do command -v "$c" >/dev/null || die "install $c first"; done

has_oracle() { [ -n "${OCI_USER:-}" ] && [ -n "${OCI_TENANCY:-}" ] && [ -n "${OCI_FINGERPRINT:-}" ] && [ -n "${OCI_KEY:-}" ]; }
missing() {
    cat <<EOF
No cloud login for the Singapore server. Add ONE of these as repository secrets
(GitHub: the wagu repo > Settings > Secrets and variables > Actions > New repository secret):
  Free:  Oracle Cloud Always Free, account with HOME REGION ap-singapore-1 (Singapore), then
         Profile > My profile > API keys > Add API key and copy the values into
         OCI_USER  OCI_TENANCY  OCI_FINGERPRINT  OCI_REGION (= ap-singapore-1)  OCI_KEY (the private key text)
  Paid:  VULTR_API_KEY   my.vultr.com > Account > API > Enable API (Access Control: allow all IPv4,
                         GitHub runners change IP)              -> Singapore vc2-1c-2gb, \$10/month
  Paid:  HCLOUD_TOKEN    console.hetzner.com > your project > Security > API tokens > Read & Write
                                                                -> Singapore cpx12, EUR 15.99/month + VAT
Also recommended: MP_BRIDGE_PASS + MP_ADMIN_PASS (the same values as on the other region servers),
DUCKDNS_TOKEN (duckdns.org, the account that owns mpsamp), VPS_SSH_KEY (private SSH key, to manage the VM later).
EOF
}
if [ "$PROVIDER" = auto ]; then
    if has_oracle; then PROVIDER=oracle
    elif [ -n "${VULTR_API_KEY:-}" ]; then PROVIDER=vultr
    elif [ -n "${HCLOUD_TOKEN:-}" ]; then PROVIDER=hetzner
    else missing >&2; [ -n "${GITHUB_ACTIONS:-}" ] && { echo "### Singapore server: no cloud login"; echo '```'; missing; echo '```'; } >> "$SUMMARY"
         die "no provider secret: add OCI_* (free Oracle, home region ap-singapore-1), VULTR_API_KEY or HCLOUD_TOKEN" 2; fi
fi
case "$PROVIDER" in
    oracle)  has_oracle || die "PROVIDER=oracle needs OCI_USER OCI_TENANCY OCI_FINGERPRINT OCI_REGION OCI_KEY" 2;;
    vultr)   [ -n "${VULTR_API_KEY:-}" ] || die "PROVIDER=vultr needs the secret VULTR_API_KEY" 2;;
    hetzner) [ -n "${HCLOUD_TOKEN:-}" ] || die "PROVIDER=hetzner needs the secret HCLOUD_TOKEN" 2;;
    ssh)     [ -n "${SG_IP:-}" ] || die "PROVIDER=ssh needs SG_IP (the VM's public IPv4)" 2
             [ -n "${VPS_SSH_KEY:-}" ] || die "PROVIDER=ssh needs the secret VPS_SSH_KEY (its public key in the VM's authorized_keys)" 2;;
    *) die "PROVIDER must be auto, oracle, vultr, hetzner or ssh";;
esac
say "provider: $PROVIDER (Singapore), server name $SG_NAME, Ubuntu $UBUNTU wanted"
out provider "$PROVIDER"
[ "${1:-}" = --check ] && exit 0
[ -n "${MP_BRIDGE_PASS:-}" ] || warn "no MP_BRIDGE_PASS: the VM gets its own random bridge login (MpBridge on another server cannot list it)"

# ------------------------------------------------------------------ SSH key + cloud-init (no secrets inside)
KEY="$WORK/id_sg"
if [ -n "${VPS_SSH_KEY:-}" ]; then printf '%s\n' "$VPS_SSH_KEY" > "$KEY"; chmod 600 "$KEY"; ssh-keygen -y -f "$KEY" > "$KEY.pub"
else
    ssh-keygen -q -t ed25519 -N '' -C mp-asia-sg -f "$KEY"
    warn "no VPS_SSH_KEY secret: using a one-time SSH key - later runs cannot log in to a reused VM (add VPS_SSH_KEY, or use the web console on port 7681)"
fi
PUB="$(cat "$KEY.pub")"
UD="$WORK/user-data.yaml"
cat > "$UD" <<EOF
#cloud-config
# MP 5.02.99 Singapore Asia server: SSH key + open ports; install.sh comes over SSH from deploy-sg.sh
disable_root: false
ssh_authorized_keys:
  - $PUB
package_update: true
packages: [curl, ca-certificates, git, python3, tar]
runcmd:
  - [sh, -c, "mkdir -p /root/.ssh && grep -qF '$PUB' /root/.ssh/authorized_keys 2>/dev/null || echo '$PUB' >> /root/.ssh/authorized_keys; chmod 600 /root/.ssh/authorized_keys"]
  - [sh, -c, "for p in 22 80 1883 8000 8883 8884 7681; do iptables -I INPUT -p tcp --dport \$p -j ACCEPT; done; for p in 1922 1930 1931 1932 7777 7780; do iptables -I INPUT -p udp --dport \$p -j ACCEPT; done; iptables -I INPUT -p icmp -j ACCEPT; true"]
EOF

# ------------------------------------------------------------------ create (or reuse) the VM
SSH_USER_IN="${SSH_USER:-root}"; IP=""; SSH_USER=root; IMAGE=""
vultr() { local m=$1 p=$2; shift 2; curl -fsS -X "$m" -H "Authorization: Bearer $VULTR_API_KEY" -H "Content-Type: application/json" "https://api.vultr.com/v2$p" "$@"; }
hcloud() { local m=$1 p=$2; shift 2; curl -fsS -X "$m" -H "Authorization: Bearer $HCLOUD_TOKEN" -H "Content-Type: application/json" "https://api.hetzner.cloud/v1$p" "$@"; }
case "$PROVIDER" in
vultr)
    PLAN="${PLAN:-vc2-1c-2gb}"
    vultr GET "/account" >/dev/null || die "Vultr refused VULTR_API_KEY (wrong key, or Account > API > Access Control blocks the GitHub runner IP: allow 0.0.0.0/0)"
    OS_LIST="$(curl -fsS 'https://api.vultr.com/v2/os?per_page=500')"
    OS_ID="$(jq -r --arg n "Ubuntu $UBUNTU LTS x64" '.os[] | select(.name==$n) | .id' <<<"$OS_LIST" | head -1)"
    if [ -n "$OS_ID" ]; then IMAGE="Ubuntu $UBUNTU LTS x64 (os_id $OS_ID)"
    else OS_ID="$(jq -r '.os[] | select(.name=="Ubuntu 24.04 LTS x64") | .id' <<<"$OS_LIST" | head -1)"; OS_ID="${OS_ID:-2284}"
         IMAGE="Ubuntu 24.04 LTS x64 (os_id $OS_ID)"; warn "Vultr has no Ubuntu $UBUNTU LTS image - falling back to Ubuntu 24.04 LTS"; fi
    FW=$(vultr GET "/firewalls?per_page=100" | jq -r '.firewall_groups[] | select(.description=="mp-regions") | .id' | head -1)
    if [ -z "$FW" ]; then
        FW=$(vultr POST /firewalls -d '{"description":"mp-regions"}' | jq -r '.firewall_group.id')
        for r in tcp:22 tcp:80 tcp:1883 tcp:8000 tcp:8883 tcp:8884 tcp:7681 udp:1922 udp:1930 udp:1931 udp:1932 udp:7777 udp:7780 icmp:; do
            pr="${r%%:*}"; po="${r##*:}"; body="{\"ip_type\":\"v4\",\"protocol\":\"$pr\",\"subnet\":\"0.0.0.0\",\"subnet_size\":0,\"notes\":\"mp\""
            [ -n "$po" ] && body="$body,\"port\":\"$po\""; vultr POST "/firewalls/$FW/rules" -d "$body}" >/dev/null || warn "firewall rule $r"
        done
    fi
    ID=$(vultr GET "/instances?label=$SG_NAME&per_page=100" | jq -r --arg l "$SG_NAME" '.instances[] | select(.label==$l) | .id' | head -1)
    if [ -n "$ID" ]; then say "reusing Vultr instance $SG_NAME ($ID)"
    else
        say "creating Vultr $PLAN in sgp, $IMAGE"
        ID=$(vultr POST /instances -d "$(jq -n --arg p "$PLAN" --argjson o "$OS_ID" --arg l "$SG_NAME" --arg fw "$FW" --arg ud "$(base64 -w0 "$UD")" \
            '{region:"sgp",plan:$p,os_id:$o,label:$l,hostname:$l,firewall_group_id:$fw,user_data:$ud,backups:"disabled",enable_ipv6:true}')" | jq -r '.instance.id')
        [ -n "$ID" ] && [ "$ID" != null ] || die "Vultr did not create the instance"
    fi
    for i in $(seq 1 90); do
        IP=$(vultr GET "/instances/$ID" | jq -r '.instance.main_ip'); [ -n "$IP" ] && [ "$IP" != 0.0.0.0 ] && break; sleep 5
    done;;
hetzner)
    PLAN="${PLAN:-cpx12}"
    hcloud GET "/locations" >/dev/null || die "Hetzner refused HCLOUD_TOKEN (it must be a Read & Write project token)"
    ARCH=x86; case "$PLAN" in cax*) ARCH=arm;; esac
    IMG="ubuntu-$UBUNTU"
    if [ "$(hcloud GET "/images?type=system&name=$IMG&architecture=$ARCH" | jq '.images | length')" -gt 0 ]; then IMAGE="$IMG ($ARCH)"
    else IMG=ubuntu-24.04; IMAGE="$IMG ($ARCH)"; warn "Hetzner has no ubuntu-$UBUNTU image for $ARCH - falling back to Ubuntu 24.04"; fi
    FW=$(hcloud GET "/firewalls?name=mp-regions" | jq -r '.firewalls[0].id // empty')
    if [ -z "$FW" ]; then
        RULES=$(jq -n '[ (["22","80","1883","8000","8883","8884","7681"][] | {direction:"in",protocol:"tcp",port:.,source_ips:["0.0.0.0/0","::/0"]}),
                         (["1922","1930","1931","1932","7777","7780"][] | {direction:"in",protocol:"udp",port:.,source_ips:["0.0.0.0/0","::/0"]}),
                         {direction:"in",protocol:"icmp",source_ips:["0.0.0.0/0","::/0"]} ]')
        FW=$(hcloud POST /firewalls -d "$(jq -n --argjson r "$RULES" '{name:"mp-regions",rules:$r}')" | jq -r '.firewall.id')
    fi
    SID=$(hcloud GET "/servers?name=$SG_NAME" | jq -r '.servers[0].id // empty')
    if [ -n "$SID" ]; then say "reusing Hetzner server $SG_NAME ($SID)"
    else
        say "creating Hetzner $PLAN in sin, image $IMAGE"
        SID=$(hcloud POST /servers -d "$(jq -n --arg n "$SG_NAME" --arg t "$PLAN" --arg i "$IMG" --argjson fw "$FW" --rawfile ud "$UD" \
            '{name:$n,server_type:$t,image:$i,location:"sin",user_data:$ud,firewalls:[{firewall:$fw}],public_net:{enable_ipv4:true,enable_ipv6:true}}')" | jq -r '.server.id')
        [ -n "$SID" ] && [ "$SID" != null ] || die "Hetzner did not create the server (is $PLAN sold in sin? try PLAN=cpx22)"
    fi
    for i in $(seq 1 60); do
        IP=$(hcloud GET "/servers/$SID" | jq -r '.server.public_net.ipv4.ip // empty'); [ -n "$IP" ] && break; sleep 5
    done;;
oracle)
    python3 -c 'import oci' 2>/dev/null || python3 -m pip install -q oci 2>/dev/null || python3 -m pip install -q --break-system-packages oci
    export SSH_PUBLIC_KEY="$PUB"; GO="$WORK/oracle.out"; : > "$GO"
    GITHUB_OUTPUT="$GO" python3 "$KIT/oracle/mp_oracle.py" claim --region asia --want-home ap-singapore-1 --name "$SG_NAME" \
        --ubuntu "$UBUNTU" --user-data "$UD" --no-duck --minutes "$ORACLE_MINUTES" || die "the Oracle claim failed (see above)"
    IP=$(sed -n 's/^ip=//p' "$GO" | tail -1); IMAGE=$(sed -n 's/^image=//p' "$GO" | tail -1)
    SSH_USER=ubuntu
    if [ -z "$IP" ]; then
        echo "### Singapore server: Oracle had no free Ampere capacity in ap-singapore-1 within $ORACLE_MINUTES min - run again (or let oracle-claim.yml retry hourly)" >> "$SUMMARY"
        die "Oracle: no capacity yet in ap-singapore-1 - run the workflow again later (Always Free A1 is often full)" 3
    fi;;
ssh)
    IP="$SG_IP"; SSH_USER="$SSH_USER_IN"; IMAGE="(your VM)";;
esac
[ -n "$IP" ] || die "the VM has no public IPv4 yet"
say "VM $SG_NAME: $IP ($PROVIDER, ${IMAGE:-image already chosen})"
out ip "$IP"; out image "$IMAGE"

# ------------------------------------------------------------------ SSH in, wait for cloud-init
SSHO=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ServerAliveInterval=30 -o ConnectTimeout=15)
ok=""
SSHO+=(-o BatchMode=yes -o IdentitiesOnly=yes)
for i in $(seq 1 "${SSH_TRIES:-60}"); do
    # one user only: OpenSSH 9.8+ (Ubuntu 26.04) penalizes an address after failed logins (PerSourcePenalties)
    ssh "${SSHO[@]}" -p "${SSH_PORT:-22}" "$SSH_USER@$IP" true 2>/dev/null && { ok=1; break; }
    sleep 10
done
[ -n "$ok" ] || { ssh "${SSHO[@]}" -p "${SSH_PORT:-22}" -o LogLevel=INFO "$SSH_USER@$IP" true || true; die "cannot SSH to $IP (a reused VM made with another key? add the VPS_SSH_KEY secret it was made with)"; }
S() { ssh "${SSHO[@]}" -p "${SSH_PORT:-22}" "$SSH_USER@$IP" "$@"; }
SUDO=""; [ "$SSH_USER" = root ] || SUDO="sudo"
say "SSH ok as $SSH_USER; waiting for cloud-init"
S "$SUDO cloud-init status --wait >/dev/null 2>&1 || true; grep PRETTY /etc/os-release; uname -m"

# ------------------------------------------------------------------ mp.env + install.sh (source copied from here)
MP_PASS=$(awk '$0=="[Asia]"{f=1;next} /^\[/{f=0} f&&/^pass=/{sub(/^pass=/,"");print;exit}' "$REPO/docs/regions.txt" 2>/dev/null || true)
WEB_PASS=$(awk '$0=="[Asia]"{f=1;next} /^\[/{f=0} f&&/^web_pass=/{sub(/^web_pass=/,"");print;exit}' "$REPO/docs/regions.txt" 2>/dev/null || true)
[ -n "$MP_PASS" ] || die "no [Asia] pass= in docs/regions.txt (the mod's Asia login)"
DOMAIN=""; [ -n "${DUCKDNS_TOKEN:-}" ] && [ -n "$DUCK_NAME" ] && DOMAIN="$DUCK_NAME.duckdns.org"
[ -n "${DUCKDNS_TOKEN:-}" ] && [ "$SWITCH_ASIA" = 1 ] && DOMAIN="mpsamp.duckdns.org"
ENVF="$WORK/mp.env"
{
    echo "REGION=Asia"; echo "DOMAIN=$DOMAIN"; echo "EMAIL=${MP_EMAIL:-${DOMAIN:+admin@$DOMAIN}}"
    echo "HOST_ASIA=mpsamp.duckdns.org"; echo "HOST_EUROPE=eusamp.duckdns.org"; echo "HOST_NA=nasamp.duckdns.org"; echo "HOST_OCEANIA=ocsamp.duckdns.org"
    echo "MP_USER=mp"; echo "MP_PASS=$MP_PASS"; echo "WEB_USER=web"; echo "WEB_PASS=${WEB_PASS:-$MP_PASS}"
    [ -n "${MP_BRIDGE_PASS:-}" ] && echo "BRIDGE_PASS=$MP_BRIDGE_PASS"
    [ -n "${MP_ADMIN_PASS:-}" ] && echo "ADMIN_PASS=$MP_ADMIN_PASS"
    echo "RUN_SERVER=1"; echo "SERVER_PORT=1922"; echo 'SERVER_NAME="MP LAN Server"'; echo "MAX_PLAYERS=100"
    echo "RUN_BRIDGE=$RUN_BRIDGE"; echo "HIVEMQ_SOURCE=fork"; echo "MAX_CONNECTIONS=20000"; echo "BANDWIDTH_PER_CLIENT=4194304"
} > "$ENVF"
say "copying the kit + server source (install.sh builds mp_server on the VM)"
( cd "$REPO" && tar czf "$WORK/kit.tgz" --exclude='*.o' HiveMQ server src/net docs/regions.txt \
    $(for d in mbedtls pawn-amx sqlite puff unrar omp-raknet; do [ -d "third_party/$d" ] && echo "third_party/$d"; done) )
cat "$WORK/kit.tgz" | S "cat > /tmp/mp-kit.tgz"
cat "$ENVF" | S "cat > /tmp/mp.env.new"
ARGS="--region Asia"; [ -n "$DOMAIN" ] && ARGS="$ARGS --domain $DOMAIN --email ${MP_EMAIL:-admin@$DOMAIN}"
[ "$RUN_BRIDGE" = 1 ] && ARGS="$ARGS --bridge"
S "$SUDO bash -s" <<EOF
set -eo pipefail
rm -rf /opt/mp-kit && mkdir -p /opt/mp-kit && tar xzf /tmp/mp-kit.tgz -C /opt/mp-kit && rm -f /tmp/mp-kit.tgz
install -d -m 700 /etc/mp-hivemq
if [ ! -f /etc/mp-hivemq/mp.env ]; then mv /tmp/mp.env.new /etc/mp-hivemq/mp.env; else rm -f /tmp/mp.env.new; fi
chmod 600 /etc/mp-hivemq/mp.env
cd /opt/mp-kit/HiveMQ && MP_LOCAL_SRC=/opt/mp-kit OMP247=${OMP247:-1} bash install.sh $ARGS 2>&1 | tee /var/log/mp-sg-install.log | tail -40
EOF

# ------------------------------------------------------------------ DuckDNS (now + every 5 min on the VM)
duck() {   # $1 = name
    local r; r=$(curl -fsS "https://www.duckdns.org/update?domains=$1&token=$DUCKDNS_TOKEN&ip=$IP" || true)
    [ "$r" = OK ] && say "DuckDNS $1.duckdns.org -> $IP" || warn "DuckDNS $1 said '$r' (wrong token, or $1 is on another DuckDNS account)"
}
if [ -n "${DUCKDNS_TOKEN:-}" ]; then
    NAMES=""; [ -n "$DUCK_NAME" ] && NAMES="$DUCK_NAME"; [ "$SWITCH_ASIA" = 1 ] && NAMES="$NAMES mpsamp"
    for n in $NAMES; do duck "$n"; done
    if [ -n "$NAMES" ]; then
        printf 'DUCK_NAMES="%s"\nDUCKDNS_TOKEN=%s\n' "$(echo $NAMES | tr ' ' ',')" "$DUCKDNS_TOKEN" | S "$SUDO sh -c 'umask 077; cat > /etc/mp-hivemq/duckdns.env'"
        S "$SUDO bash -s" <<'EOF'
cat > /etc/systemd/system/mp-duckdns.service <<'U'
[Unit]
Description=MP DuckDNS update (Singapore VM)
After=network-online.target
[Service]
Type=oneshot
EnvironmentFile=/etc/mp-hivemq/duckdns.env
ExecStart=/bin/sh -c 'curl -4 -fsS "https://www.duckdns.org/update?domains=$DUCK_NAMES&token=$DUCKDNS_TOKEN&ip=" ; echo'
U
cat > /etc/systemd/system/mp-duckdns.timer <<'U'
[Unit]
Description=MP DuckDNS update every 5 min
[Timer]
OnBootSec=1min
OnUnitActiveSec=5min
[Install]
WantedBy=timers.target
U
systemctl daemon-reload && systemctl enable --now mp-duckdns.timer
EOF
    fi
else warn "no DUCKDNS_TOKEN: no DNS name points at $IP yet (the mod still uses mpsamp.duckdns.org for Asia)"; fi

# ------------------------------------------------------------------ real ping
say "probing $IP from this machine (a GitHub runner is in the US: this is US -> Singapore, not the Philippines)"
PROBE="$KIT/tools/mp-probe.py"; ok=0
for i in $(seq 1 30); do python3 "$PROBE" udp "$IP" 1922 -n 3 --min-ok 1 >/dev/null 2>&1 && { ok=1; break; }; sleep 10; done
python3 "$PROBE" udp "$IP" 1922 -n 30 | tee "$WORK/udp.txt" || true
python3 "$PROBE" mqtt "$IP" 1883 --user mp --pass "$MP_PASS" | tee "$WORK/mqtt.txt" || ok=0
# the Philippines -> VM ping, measured by real PH probes (globalping.io, free, ICMP)
PH=""
if MID=$(curl -fsS -X POST https://api.globalping.io/v1/measurements -H 'Content-Type: application/json' \
        -d "{\"type\":\"ping\",\"target\":\"$IP\",\"locations\":[{\"country\":\"PH\",\"limit\":5}],\"measurementOptions\":{\"packets\":8}}" | jq -r .id); then
    sleep 20
    PH=$(curl -fsS "https://api.globalping.io/v1/measurements/$MID" | jq -r '.results[] | "  \(.probe.city), \(.probe.network): min \(.result.stats.min // "-") ms avg \(.result.stats.avg // "-") ms loss \(.result.stats.loss // "-")%"' || true)
fi
{
    echo "### Singapore Asia server: $PROVIDER $SG_NAME $IP"
    echo "- image: ${IMAGE:-?}; DNS: ${DOMAIN:-none}"
    echo '```'; echo "GitHub runner (US) -> $IP:"; cat "$WORK/udp.txt" "$WORK/mqtt.txt" 2>/dev/null
    echo; echo "Philippines -> $IP (globalping.io probes, ICMP ping):"; echo "${PH:-  (no answer)}"; echo '```'
} | tee -a "$SUMMARY"
[ "$ok" = 1 ] || die "mp_server (UDP 1922) or HiveMQ (TCP 1883) on $IP did not answer - log on the VM: /var/log/mp-sg-install.log"
say "done: $IP answers on UDP 1922 + TCP 1883"
