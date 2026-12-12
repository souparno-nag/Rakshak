#!/bin/sh
# Run a deployed binary on the target.  usage: run_remote.sh [target-ip] <binary> [args...]
# <binary> is looked up in $RAKSHAK_DIR/bin; a name with a slash (tests/test_curves) is relative to $RAKSHAK_DIR.
# The command runs with $RAKSHAK_DIR as its working directory, so relative args like tests/golden work.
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
case "$BIN" in
    */*) REL=$BIN ;;
    *)   REL=bin/$BIN ;;
esac
# shellcheck disable=SC2086
exec ssh -o BatchMode=yes -o ConnectTimeout=5 "$USER_@$IP" "cd $DIR && ./$REL $*"
