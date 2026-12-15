#!/bin/sh
# daw_check against daw_sim, the bridge's reference client (stage 6): the client
# that ORC's own tests drive must pass the checker a foreign client runs against.
# Port 49931, away from ORC's 49910 and daw_check's default 49911. daw_sim ends
# by itself when daw_check closes the connection.
check="$1"; sim="$2"; port=49931
"$check" --port "$port" --secs 8 > daw_check.out 2>&1 &
cpid=$!
sleep 1
"$sim" --port "$port" --tracks 12 > daw_sim.out 2>&1 &
spid=$!
wait "$cpid"; rc=$?
wait "$spid"
cat daw_check.out
grep -q "^WARN" daw_check.out && { echo "daw_check: daw_sim should pass without a WARN"; rc=1; }
exit "$rc"
