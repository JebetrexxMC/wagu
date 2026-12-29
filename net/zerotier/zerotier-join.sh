#!/usr/bin/env bash
# Old name, kept for the commands in older guides: same as `mp-zerotier.sh join [NETWORK_ID]`.
# Default network: 4c0878bbe8b51ed6 (the MP ZeroTier LAN).
D="$(dirname "$(readlink -f "$0")")"
[ -f "$D/mp-zerotier.sh" ] || curl -fsSLo "$D/mp-zerotier.sh" https://mpsamp-open.github.io/net/zerotier/mp-zerotier.sh
exec bash "$D/mp-zerotier.sh" join "$@"
