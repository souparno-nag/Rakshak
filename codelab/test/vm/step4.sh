cd /tmp/codelab/step4; . ../common.sh
start_all
sleep 2
BPID=$(pid_of b)
echo "running:        $(cat /dev/voter)"
echo "kill -9 B (pid $BPID) when:  $(cat /dev/voter)"; kill -9 $BPID
sleep 0.3; echo "0.3 s later:    $(cat /dev/voter)"
echo "ack while B is missing:"; echo ack > /dev/voter || echo "  refused"
on -u 1001:1001 ./client B </dev/null >b.out 2>&1 &
sleep 1; echo "B restarted:    $(cat /dev/voter)"
echo ack > /dev/voter; sleep 1; echo "after ack:      $(cat /dev/voter)"
echo "-- voter output:"; cat v.out
stop_all
