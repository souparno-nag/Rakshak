cd /tmp/codelab/step3
SU="on -u 1003:1003"
echo "== 3a. the voter as a plain user cannot register /dev/voter"
$SU ./voter </dev/null 2>&1 & sleep 1.5; slay -f voter >/dev/null 2>&1; sleep 0.3
echo "== 3b. PATHSPACE only, client as another user: ConnectAttach works, the pulse does not"
$SU -A pathspace,allow,nonroot ./voter </dev/null >v.out 2>&1 &
sleep 1
on -u 1001:1001 ./client A </dev/null >a.out 2>&1 &
sleep 2.5; cat a.out; cat v.out; cat /dev/voter
slay -f client voter >/dev/null 2>&1; sleep 0.5
echo "== 3c. PATHSPACE and CONNECTION"
$SU -A pathspace,allow,nonroot -A connection,allow,nonroot ./voter </dev/null >v.out 2>&1 &
sleep 1
on -u 1001:1001 ./client A </dev/null >a.out 2>&1 &
on -u 1001:1001 ./client B </dev/null >b.out 2>&1 &
sleep 3; cat v.out; cat /dev/voter
echo "== 3d. B freezes (SIGSTOP) while the output is GO: the single slot keeps B's last vote"
SKIP=$(grep -a -c voter v.out)
while ! grep -q "applied=GO" /dev/voter; do sleep 0.05; done
BPID=$(sed -n 's/.*pid \([0-9]*\),.*/\1/p' b.out)
echo "B stopped at:  $(cat /dev/voter)"; kill -STOP $BPID
for i in 1 2 3 4 5 6 7 8; do sleep 1; cat /dev/voter; done
kill -CONT $BPID; echo "-- voter output since the freeze:"; grep -a voter v.out | tail -n +$((SKIP + 1))
slay -f client voter >/dev/null 2>&1
