cd /tmp/codelab/step1
./voter </dev/null >out.txt 2>&1 &
P=$!
sleep 3.5
kill $P
cat out.txt
