# Sourced by deploy.sh and run_remote.sh: loads .env without overriding variables already set.
_rk_root=$(cd "$(dirname "$0")/.." && pwd)
if [ -f "$_rk_root/.env" ]; then
    _t=${TARGET-}; _d=${RAKSHAK_DIR-}
    # shellcheck disable=SC1091
    . "$_rk_root/.env"
    if [ -n "$_t" ]; then TARGET=$_t; fi
    if [ -n "$_d" ]; then RAKSHAK_DIR=$_d; fi
fi
