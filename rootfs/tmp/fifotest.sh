#!/bin/sh
# WindClone named FIFO test (0.1.764): mkfifo, test -p, buffered write,
# reader-first blocking, streaming reads, EOF, unlink and recreate.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "fifotest: $name ok"
        ok=$((ok + 1))
    else
        echo "fifotest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
f=/tmp/fifotest.fifo
rm -f $f
mkfifo $f
check mkfifo_rc "$?" 0
test -p $f
check test_p "$?" 0
test -f $f
check test_not_regular "$?" 1
check ls_type "$(ls -l $f | cut -c1)" p
mkfifo $f 2>/dev/null
check mkfifo_eexist "$?" 1

# A writer that runs before any reader buffers its bytes in the FIFO.
(echo buffered > $f) &
wait
check writer_first "$(cat $f)" buffered

# A reader that starts first blocks until the writer sends data and closes.
(cat $f > /tmp/fifotest.reader) &
rp=$!
sleep 1
echo live > $f
wait $rp
check reader_first "$(cat /tmp/fifotest.reader)" live

# Streaming: the reader wakes on each write, not only when the writer closes.
(printf 'one\n'; sleep 1; printf 'two\n') > $f &
(cat $f > /tmp/fifotest.stream) &
wp=$!
wait $wp
check stream "$(tr '\n' ',' < /tmp/fifotest.stream)" "one,two,"

# Writer opens and closes with no data: reader sees clean EOF.
(: > $f) &
e=$(cat $f)
wait
check empty_eof "[$e]" "[]"

# Removing the FIFO releases it; a new one gets a fresh empty state.
rm -f $f
check rm_rc "$?" 0
if [ -p $f ]; then r=still; else r=gone; fi
check removed "$r" gone
mkfifo $f
check recreate_rc "$?" 0
(echo again > $f) &
check recreated_read "$(cat $f)" again
wait
rm -f $f /tmp/fifotest.reader /tmp/fifotest.stream
if [ $bad = 0 ]; then
    echo "fifotest: ALL OK ($ok checks)"
else
    echo "fifotest: $bad FAILURES"
fi
