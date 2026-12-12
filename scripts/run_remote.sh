#!/bin/sh
# Run a deployed binary on the target.  usage: run_remote.sh [target-ip] <binary> [args...]
# The IP may be omitted (then TARGET from .env is used) when the first argument is not an IPv4 address.
# Env: RAKSHAK_DIR (default /data/rakshak), RAKSHAK_USER (default root)
set -eu
. "$(dirname "$0")/rk_env.sh"
case "${1-}" in
    ""|-h) echo "usage: $0 [target-ip] <binary> [args...]   (default IP: TARGET in .env)" >&2; exit 2 ;;
    *.*.*.*) IP=$1; shift ;;
    *) IP=${TARGET-} ;;
esac
[ -n "$IP" ] && [ $# -ge 1 ] || { echo "usage: $0 [target-ip] <binary> [args...]" >&2; exit 2; }
BIN=$1; shift
DIR=${RAKSHAK_DIR:-/data/rakshak}
USER_=${RAKSHAK_USER:-root}
# shellcheck disable=SC2086
exec ssh -o BatchMode=yes -o ConnectTimeout=5 "$USER_@$IP" "$DIR/bin/$BIN" "$@"
