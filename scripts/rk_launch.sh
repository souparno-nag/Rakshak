# Sourced on the target by start_dev.sh and restart.sh: how each Rakshak process is launched (brief 7.2, 13.4).
# Each runs as its own user and priority, pinned to its CPU. Output is appended to /tmp/rakshak/logs/<name>.out.
R=${RAKSHAK_DIR:-/data/rakshak}
L=/tmp/rakshak/logs

# rk_start <name> [scenario]   names: braked simd trackd atp-a atp-b inputd telemd advisord
rk_start() {
    case "$1" in
    braked)  on -p 55f -C 1 $R/bin/braked -u 1001 -g 1001 >>$L/braked.out 2>&1 </dev/null & ;;
    simd)    on -p 54f -C 0 -u 1004:1004 $R/bin/simd -s "${2:-spad}" >>$L/simd.out 2>&1 </dev/null & ;;
    trackd)  on -p 30f -C 0 -u 1004:1004 $R/bin/trackd -s "${2:-spad}" >>$L/trackd.out 2>&1 </dev/null & ;;
    atp-a)   on -p 50f -C 2 -u 1001:1001 $R/bin/atp -c A >>$L/atp-a.out 2>&1 </dev/null & ;;
    atp-b)   on -p 50f -C 3 -u 1001:1001 $R/bin/atp -c B >>$L/atp-b.out 2>&1 </dev/null & ;;
    # inputd sends pulses to the channels of another user: that needs the CONNECTION ability (section 12)
    inputd)  on -p 52f -C 1 -A connection,allow,nonroot -u 1003:1003 $R/bin/inputd >>$L/inputd.out 2>&1 </dev/null & ;;
    telemd)  on -p 10r -C 0 -u 1002:1002 $R/bin/telemd -p 7400 >>$L/telemd.out 2>&1 </dev/null & ;;
    advisord) on -p 8r -C 0 -u 1002:1002 $R/bin/advisord >>$L/advisord.out 2>&1 </dev/null & ;;
    *) echo "rk_start: unknown process '$1'" >&2; return 2 ;;
    esac
}
