#!/bin/sh
# Run a deployed binary on the target.  usage: run_remote.sh <target-ip> <binary> [args...]
# Env: RAKSHAK_DIR (default /data/rakshak), RAKSHAK_USER (default root)
set -eu
if [ $# -lt 2 ] || [ "$1" = "-h" ]; then
    echo "usage: $0 <target-ip> <binary> [args...]   (env: RAKSHAK_DIR, RAKSHAK_USER)" >&2
    exit 2
fi
IP=$1; BIN=$2; shift 2
DIR=${RAKSHAK_DIR:-/data/rakshak}
USER_=${RAKSHAK_USER:-root}
# shellcheck disable=SC2086
exec ssh -o BatchMode=yes -o ConnectTimeout=5 "$USER_@$IP" "$DIR/bin/$BIN" "$@"
