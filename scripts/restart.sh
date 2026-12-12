#!/bin/sh
# Start one killed Rakshak process again, as start_dev.sh would have (run as root on the target).
# usage: restart.sh braked|inputd|atp-a|atp-b|telemd|simd|trackd [scenario]
. "$(dirname "$0")/rk_launch.sh"
[ -n "$1" ] && [ "$1" != "-h" ] || { echo "usage: restart.sh braked|inputd|atp-a|atp-b|telemd|trackd [scenario]"; exit 2; }
rk_start "$@"
echo "restart.sh: $1 started"
