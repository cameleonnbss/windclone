#!/bin/sh
# WindClone AF_UNIX sockets self-test (0.1.907).
# Run from the desktop terminal: sh /tmp/unixsock.sh
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixsock: $name ok"
        ok=$((ok + 1))
    else
        echo "unixsock: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
wait_sock() {
    n=0
    while [ $n -lt "$2" ]; do
        if [ -S "$1" ]; then return 0; fi
        sleep 1
        n=$((n + 1))
    done
    return 1
}
count_in() {
    pat=$1 file=$2
    if [ -f "$file" ]; then
        c=$(grep -c "$pat" "$file" 2>/dev/null)
        if [ -n "$c" ]; then echo "$c"; else echo 0; fi
    else
        echo 0
    fi
}

rm -f /tmp/us_err.sock /tmp/us1.sock /tmp/us2.sock /tmp/us3.sock

# --- socketpair + erreurs (EADDRINUSE, ECONNREFUSED, chemin retire) --------
unixsocktest pair > /tmp/us_pair.out 2>&1
check pair_rc "$?" 0
check pair_out "$(count_in 'unixsock: pair ok' /tmp/us_pair.out)" 1
unixsocktest errors /tmp/us_err.sock > /tmp/us_err.out 2>&1
check errors_rc "$?" 0
check errors_out "$(count_in 'unixsock: errors ok' /tmp/us_err.out)" 1
if [ -e /tmp/us_err.sock ]; then gone=no; else gone=yes; fi
check errors_path_gone "$gone" yes

# --- 10 datagrammes d'affilee entre deux processus, sans perte ------------
unixsocktest dgram-server /tmp/us1.sock 10 > /tmp/us_dsrv.out 2>&1 &
spid=$!
wait_sock /tmp/us1.sock 10
check dgram_socket_type "$([ -S /tmp/us1.sock ] && echo yes || echo no)" yes
unixsocktest dgram-client /tmp/us1.sock 10 > /tmp/us_dcli.out 2>&1
check dgram_client_rc "$?" 0
wait $spid
check dgram_server_rc "$?" 0
check dgram_server_got "$(count_in 'unixsock: dgram server got 10' /tmp/us_dsrv.out)" 1
check dgram_client_sent "$(count_in 'unixsock: dgram client sent 10' /tmp/us_dcli.out)" 1
if [ -e /tmp/us1.sock ]; then gone=no; else gone=yes; fi
check dgram_path_gone "$gone" yes

# --- lecteur demarre apres l'ecrivain : l'ecrivain reessaie puis envoie --
unixsocktest dgram-client-wait /tmp/us2.sock 1 > /tmp/us_latec.out 2>&1 &
cpid=$!
sleep 1
unixsocktest dgram-server /tmp/us2.sock 1 > /tmp/us_lates.out 2>&1
check late_reader_rc "$?" 0
wait $cpid
check late_writer_rc "$?" 0
check late_reader_got "$(count_in 'unixsock: dgram server got 1' /tmp/us_lates.out)" 1
check late_writer_sent "$(count_in 'unixsock: late writer sent 1' /tmp/us_latec.out)" 1

# --- SOCK_STREAM : accept reel et plusieurs messages dans les deux sens ---
unixsocktest stream-server /tmp/us3.sock 3 > /tmp/us_ssrv.out 2>&1 &
spid=$!
wait_sock /tmp/us3.sock 10
unixsocktest stream-client /tmp/us3.sock 3 > /tmp/us_scli.out 2>&1
check stream_client_rc "$?" 0
wait $spid
check stream_server_rc "$?" 0
check stream_echoed "$(count_in 'unixsock: stream server echoed 3' /tmp/us_ssrv.out)" 1
check stream_replied "$(count_in 'unixsock: stream client got 3' /tmp/us_scli.out)" 1
if [ -e /tmp/us3.sock ]; then gone=no; else gone=yes; fi
check stream_path_gone "$gone" yes

if [ $bad = 0 ]; then
    echo "unixsock: ALL OK ($ok checks)"
else
    echo "unixsock: $bad FAILURES ($ok ok)"
fi
