#!/bin/sh
# Copy build output to the target.  usage: deploy.sh [target-ip]
# The IP defaults to TARGET from .env.  Env: RAKSHAK_DIR (default /data/rakshak), RAKSHAK_USER (default root)
set -eu
. "$(dirname "$0")/rk_env.sh"
if [ $# -gt 1 ] || [ "${1-}" = "-h" ]; then
    echo "usage: $0 [target-ip]   (default: TARGET in .env; env: RAKSHAK_DIR, RAKSHAK_USER)" >&2
    exit 2
fi
IP=${1:-${TARGET-}}
[ -n "$IP" ] || { echo "no target: pass an IP or set TARGET in .env" >&2; exit 2; }
DIR=${RAKSHAK_DIR:-/data/rakshak}
USER_=${RAKSHAK_USER:-root}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OPTS="-o BatchMode=yes -o ConnectTimeout=5"

[ -d "$ROOT/build/qnx-x86_64" ] || { echo "no build output; run 'make qnx' first" >&2; exit 1; }

# shellcheck disable=SC2086
ssh $OPTS "$USER_@$IP" "mkdir -p $DIR/bin/.incoming $DIR/config $DIR/tests /tmp/rakshak/logs /tmp/rakshak/run"
# Upload under a temporary name, then rename: replacing a binary that is running or still mapped fails with EBUSY.
# shellcheck disable=SC2086
scp -q $OPTS "$ROOT"/build/qnx-x86_64/* "$USER_@$IP:$DIR/bin/.incoming/"
# shellcheck disable=SC2086
ssh $OPTS "$USER_@$IP" "cd $DIR/bin/.incoming && for f in *; do mv -f \$f ../\$f; done"
# Launch scripts run on the target next to the binaries.
# shellcheck disable=SC2086
scp -q $OPTS "$ROOT"/scripts/start_dev.sh "$ROOT"/scripts/stop.sh "$ROOT"/scripts/restart.sh "$ROOT"/scripts/rk_launch.sh "$ROOT"/scripts/rk_run.sh "$ROOT"/scripts/rk_campaign.sh "$USER_@$IP:$DIR/bin/.incoming/"
# shellcheck disable=SC2086
ssh $OPTS "$USER_@$IP" "cd $DIR/bin/.incoming && for f in start_dev.sh stop.sh restart.sh rk_launch.sh rk_run.sh rk_campaign.sh; do mv -f \$f ../\$f; done"
# If `make qnx-test` built the test binaries, ship them and the golden vectors too (brief 13.2, 13.3).
TESTS="$ROOT/build/qnx-x86_64-tests"
if [ -d "$TESTS" ]; then
    # shellcheck disable=SC2086
    ssh $OPTS "$USER_@$IP" "mkdir -p $DIR/tests/.incoming $DIR/tests/golden"
    # shellcheck disable=SC2086
    scp -q $OPTS "$TESTS"/* "$USER_@$IP:$DIR/tests/.incoming/"
    # shellcheck disable=SC2086
    scp -q $OPTS "$ROOT"/host/tests/golden/*.csv "$USER_@$IP:$DIR/tests/golden/"
    # shellcheck disable=SC2086
    ssh $OPTS "$USER_@$IP" "cd $DIR/tests/.incoming && for f in *; do mv -f \$f ../\$f; done"
    echo "deployed tests to $USER_@$IP:$DIR/tests"
fi
echo "deployed to $USER_@$IP:$DIR/bin"
