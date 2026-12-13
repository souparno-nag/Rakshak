# Sourced by the step scripts on the target (the same commands the codelab shows).
VOTER_RUN="on -u 1003:1003 -A pathspace,allow,nonroot -A connection,allow,nonroot"
start_all() {   # start_all [slow_ms_for_B]: the voter as user 1003, the clients as user 1001
    slay -f voter client >/dev/null 2>&1; sleep 0.3
    $VOTER_RUN ./voter </dev/null >v.out 2>&1 &
    sleep 1
    on -u 1001:1001 ./client A </dev/null >a.out 2>&1 &
    on -u 1001:1001 ./client B $1 </dev/null >b.out 2>&1 &
    sleep 1
}
stop_all() { slay -f client voter >/dev/null 2>&1; sleep 0.5; }
pid_of() { sed -n 's/.*pid \([0-9]*\),.*/\1/p' "$1.out"; }
frame() { sed -n 's/^frame=\([0-9]*\).*/\1/p' /dev/voter; }
