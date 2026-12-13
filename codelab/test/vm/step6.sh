# Fault injection with the scripts of step 6, N times each, and the number of frames from injection to the latched fault.
cd /tmp/codelab/step6
N=${1:-5}
./run.sh >/dev/null 2>&1
latched() {   # "<frame> <reason>" of the last fault the voter printed
    grep -E 'applied=STOP reason=(CHANNEL_LOST|TIMEOUT|MISMATCH)$' /tmp/voter.log | tail -1 | sed 's/^voter: frame \([0-9]*\): .*reason=\(.*\)$/\1 \2/'
}
faults() { grep -c -E 'reason=(CHANNEL_LOST|TIMEOUT|MISMATCH)$' /tmp/voter.log; }
echo "== results"
for fault in "kill A" "kill B" "stop A" "stop B"; do
    kind=${fault% *}; who=${fault#* }; worst=0; i=1; res=""
    while [ $i -le $N ]; do
        sleep 1.$((i * 3 % 10))                              # a different phase of the 50 ms frame each time
        f0=$(sed -n 's/^frame=\([0-9]*\).*/\1/p' /dev/voter)
        n0=$(faults)
        ./inject.sh $kind $who >/dev/null
        tries=0; while [ "$(faults)" = "$n0" ] && [ $tries -lt 100 ]; do sleep 0.02; tries=$((tries + 1)); done
        out=$(latched); lf=${out% *}; reason=${out#* }
        d=$((lf - f0))
        [ $d -gt $worst ] && worst=$d
        res="$res $d"
        if [ $kind = stop ]; then ./inject.sh cont $who >/dev/null; else ./inject.sh restart $who >/dev/null; fi
        sleep 0.5; ./inject.sh ack >/dev/null; sleep 0.8   # bring the client back, then acknowledge
        i=$((i + 1))
    done
    echo "$fault: reaction $reason, frames from injection to latch:$res (worst $worst)"
done
echo "== log"; tail -6 /tmp/voter.log
slay -f client voter >/dev/null 2>&1
