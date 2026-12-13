cd /tmp/codelab/step5; . ../common.sh
echo "== 5a. B takes 70 ms on every third frame (inside the 100 ms deadline): the history copes"
start_all 70; sleep 10
echo "$(cat /dev/voter)"; echo "output lines: $(grep -c applied v.out), MISMATCH: $(grep -c MISMATCH v.out), TIMEOUT: $(grep -c TIMEOUT v.out)"; cat v.out
stop_all
echo "== 5b. B takes 120 ms on every third frame (past the deadline)"
start_all 120; sleep 4
echo "$(cat /dev/voter)"; cat v.out; echo "-- B's own log:"; sort b.out | uniq -c
stop_all
echo "== 5c. B freezes (SIGSTOP) while the output is GO: the deadline notices"
start_all; SKIP=$(grep -a -c voter v.out)
while ! grep -q "applied=GO" /dev/voter; do sleep 0.05; done
BPID=$(pid_of b)
echo "B stopped at:  $(cat /dev/voter)"; kill -STOP $BPID
sleep 0.4; echo "0.4 s later:   $(cat /dev/voter)"
sleep 2; echo "2 s later:     $(cat /dev/voter)"
echo "-- voter output since the freeze:"; grep -a voter v.out | tail -n +$((SKIP + 1))
kill -CONT $BPID; stop_all
