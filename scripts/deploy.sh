#!/bin/sh
# Copy build output to the target.  usage: deploy.sh <target-ip>
# Env: RAKSHAK_DIR (default /data/rakshak), RAKSHAK_USER (default root)
set -eu
if [ $# -ne 1 ] || [ "$1" = "-h" ]; then
    echo "usage: $0 <target-ip>   (env: RAKSHAK_DIR, RAKSHAK_USER)" >&2
    exit 2
fi
IP=$1
DIR=${RAKSHAK_DIR:-/data/rakshak}
USER_=${RAKSHAK_USER:-root}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OPTS="-o BatchMode=yes -o ConnectTimeout=5"

[ -d "$ROOT/build/qnx-x86_64" ] || { echo "no build output; run 'make qnx' first" >&2; exit 1; }

# shellcheck disable=SC2086
ssh $OPTS "$USER_@$IP" "mkdir -p $DIR/bin $DIR/config $DIR/tests /tmp/rakshak/logs /tmp/rakshak/run"
# shellcheck disable=SC2086
scp -q $OPTS "$ROOT"/build/qnx-x86_64/* "$USER_@$IP:$DIR/bin/"
echo "deployed to $USER_@$IP:$DIR/bin"
