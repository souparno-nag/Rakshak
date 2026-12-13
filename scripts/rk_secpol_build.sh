#!/bin/sh
# Compile the security policy on the host and check it (N5).  usage: rk_secpol_build.sh [out.bin]   (default build/secpol/secpol.bin)
# Needs: source ~/qnx800/qnxsdp-env.sh. The system part first (it declares the types), then the Rakshak part.
# Also writes <out>.pol, the two files in one: the file that "mkqnximage --policy=" takes (it accepts one path).
case "${1-}" in -h|--help) sed -n 2,3p "$0" | sed 's/^# \?//'; exit 0;; esac
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/secpol/secpol.bin}
mkdir -p "$(dirname "$OUT")" || exit 1
cat "$ROOT/config/secpol/system.pol" "$ROOT/config/secpol/rakshak.pol" >"${OUT%.bin}.pol" || exit 1
secpolcompile -o "$OUT" "${OUT%.bin}.pol" || { echo "rk_secpol_build.sh: the policy does not compile" >&2; exit 1; }
echo "rk_secpol_build.sh: $OUT ($(wc -c <"$OUT") bytes) from config/secpol/system.pol + rakshak.pol"
