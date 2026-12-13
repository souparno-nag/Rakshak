# Sourced on the target by start_dev.sh and restart.sh: how each Rakshak process is launched (brief 7.2, 13.4).
# Each runs as its own user and priority, pinned to its CPU. Output is appended to /tmp/rakshak/logs/<name>.out.
R=${RAKSHAK_DIR:-/data/rakshak}
L=/tmp/rakshak/logs

# Security type (N5, config/secpol/rakshak.pol). With a security policy on the target (/proc/boot/secpol.bin exists) every process is
# started with its type: on -T <type>. Without one (an image built without --secpol) the processes start untyped, as before.
# RK_NO_TYPES=1 forces untyped starts (to compare, or to run a process without its type).
rk_t() {   # rk_t <type>  ->  "-T <type>" or nothing
    if [ -e /proc/boot/secpol.bin ] && [ "${RK_NO_TYPES:-0}" != 1 ]; then echo "-T $1"; fi
}

# rk_wait_brake [tries of 0.2 s]: wait until braked has attached /dev/rakshak/brake. It reads the directory and never opens the device:
# with the security policy only atp_t (and telem_t) may connect to braked, and waitfor, ls and test -e all connect to it.
rk_wait_brake() {
    n=0
    while :; do
        for f in /dev/rakshak/br*; do [ "$f" = /dev/rakshak/brake ] && return 0; done     # a glob only reads the directory; ls and test -e stat the entry
        n=$((n+1)); [ $n -gt "${1:-25}" ] && return 1
        sleep 0.2
    done
}

# rk_start <name> [scenario]   names: braked simd trackd atp-a atp-b inputd telemd advisord
rk_start() {
    case "$1" in
    braked)  on $(rk_t braked_t) -p 55f -C 1 $R/bin/braked -u 1001 -g 1001 >>$L/braked.out 2>&1 </dev/null & ;;
    simd)    on $(rk_t sim_t) -p 54f -C 0 -u 1004:1004 $R/bin/simd -s "${2:-spad}" >>$L/simd.out 2>&1 </dev/null & ;;
    trackd)  on $(rk_t sim_t) -p 30f -C 0 -u 1004:1004 $R/bin/trackd -s "${2:-spad}" >>$L/trackd.out 2>&1 </dev/null & ;;
    atp-a)   on $(rk_t atp_t) -p 50f -C 2 -u 1001:1001 $R/bin/atp -c A >>$L/atp-a.out 2>&1 </dev/null & ;;
    atp-b)   on $(rk_t atp_t) -p 50f -C 3 -u 1001:1001 $R/bin/atp -c B >>$L/atp-b.out 2>&1 </dev/null & ;;
    # inputd sends pulses to the channels of another user: that needs the CONNECTION ability (section 12)
    inputd)  on $(rk_t input_t) -p 52f -C 1 -A connection,allow,nonroot -u 1003:1003 $R/bin/inputd >>$L/inputd.out 2>&1 </dev/null & ;;
    telemd)  on $(rk_t telem_t) -p 10r -C 0 -u 1002:1002 $R/bin/telemd -p 7400 >>$L/telemd.out 2>&1 </dev/null & ;;
    advisord) on $(rk_t advisor_t) -p 8r -C 0 -u 1002:1002 $R/bin/advisord >>$L/advisord.out 2>&1 </dev/null & ;;
    *) echo "rk_start: unknown process '$1'" >&2; return 2 ;;
    esac
}
