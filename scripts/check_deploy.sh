#!/bin/sh
# Are the binaries, launch scripts and SLM config on the target the ones in this checkout?  usage: check_deploy.sh      (TARGET, RAKSHAK_DIR from .env)
# Rebuilds (make qnx; needs qnxsdp-env.sh sourced), then compares md5sums of build/qnx-x86_64/*, the launch scripts and config/rakshak-slm.xml with the target's.
# Prints IDENTICAL or the differing files and exits 1. Fix with scripts/deploy.sh. slm and slmctl come from the SDP and are not compared.
set -eu
. "$(dirname "$0")/rk_env.sh"
[ -n "${TARGET-}" ] || { echo "set TARGET in .env" >&2; exit 2; }
ROOT=$(cd "$(dirname "$0")/.." && pwd); DIR=${RAKSHAK_DIR:-/data/rakshak}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
make -C "$ROOT" qnx >/dev/null || { echo "check_deploy.sh: make qnx failed (source ~/qnx800/qnxsdp-env.sh)" >&2; exit 2; }
{ (cd "$ROOT/build/qnx-x86_64" && md5sum -- *); (cd "$ROOT/scripts" && md5sum start_dev.sh start_slm.sh stop.sh restart.sh rk_launch.sh rk_run.sh rk_campaign.sh rk_launch_compare.sh rk_secpol_demo.sh); (cd "$ROOT/config" && md5sum rakshak-slm.xml); } | sed 's/ \*/ /' | sort -k2 >"$T/host"
ssh -o BatchMode=yes "root@$TARGET" "cd $DIR/bin && md5sum \$(ls | grep -v '^slm') ../config/rakshak-slm.xml" | sed 's# \.\./config/# #; s/ \*/ /' | sort -k2 >"$T/target"
if diff "$T/host" "$T/target" >"$T/diff"; then echo "check_deploy.sh: IDENTICAL ($(wc -l <"$T/host") files, $TARGET:$DIR)"; else echo "check_deploy.sh: DIFFERENT, run scripts/deploy.sh"; cat "$T/diff"; exit 1; fi
