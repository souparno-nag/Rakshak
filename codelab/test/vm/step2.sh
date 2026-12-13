cd /tmp/codelab/step2
./voter </dev/null >out.txt 2>&1 &
P=$!
sleep 1
ls -l /dev/voter
cat /dev/voter
sleep 1
cat /dev/voter
./devctl_check; echo "devctl_check exit: $?"
kill $P
sleep 0.3
ls /dev/voter 2>&1
