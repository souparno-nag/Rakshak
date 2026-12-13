#!/bin/sh
# Build every step of the codelab with qcc and run it on the target (TARGET in ../.env). Writes what the steps print to out/.
# usage: codelab/test/run_tests.sh [step ...]       needs: source ~/qnx800/qnxsdp-env.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
. "$ROOT/.env"
STEPS=${*:-"1 2 3 4 5 6"}
B=$HERE/../build
rm -rf "$B"; mkdir -p "$B" "$HERE/out"
OPTS="-o BatchMode=yes -o ConnectTimeout=5"
for n in $STEPS; do
    src=$HERE/../src/step$n
    mkdir -p "$B/step$n"
    [ "$n" = 6 ] && src=$HERE/../src/step5                    # step 6 adds only scripts; it runs the step 5 programs
    qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o "$B/step$n/voter" "$src/voter.c"
    [ -f "$src/client.c" ] && qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o "$B/step$n/client" "$src/client.c"
    echo "step $n: built with qcc -Vgcc_ntox86_64 (-Wall -Wextra -Werror)"
done
case " $STEPS " in *" 2 "*) qcc -Vgcc_ntox86_64 -Wall -I"$HERE/../src/step2" -o "$B/step2/devctl_check" "$HERE/devctl_check.c" ;; esac
ssh $OPTS "root@$TARGET" "slay -f voter client >/dev/null 2>&1; rm -rf /tmp/codelab; mkdir -p /tmp/codelab"
scp -q $OPTS "$HERE/vm/common.sh" "root@$TARGET:/tmp/codelab/"
for n in $STEPS; do
    scp -q -r $OPTS "$B/step$n" "root@$TARGET:/tmp/codelab/"
    [ "$n" = 6 ] && scp -q $OPTS "$HERE/../src/step6/run.sh" "$HERE/../src/step6/inject.sh" "root@$TARGET:/tmp/codelab/step6/"
    scp -q $OPTS "$HERE/vm/step$n.sh" "root@$TARGET:/tmp/codelab/step$n.sh"
    ssh $OPTS "root@$TARGET" "chmod -R 755 /tmp/codelab/step$n"
    echo "=== running step $n on the target"
    timeout 240 ssh $OPTS "root@$TARGET" "sh /tmp/codelab/step$n.sh </dev/null 2>&1" | tee "$HERE/out/step$n.txt"
done
