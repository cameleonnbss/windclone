@echo off
echo alpha> /tmp/l9.txt
echo beta>> /tmp/l9.txt
sort /tmp/l9.txt > /tmp/l9s.txt && echo REDIR-OK
findstr alpha /tmp/l9.txt && echo CHAIN-AND-OK
findstr zzz /tmp/l9.txt || echo CHAIN-OR-OK
findstr zzz /tmp/l9.txt && echo CHAIN-AND-WRONG
findstr alpha /tmp/l9.txt || echo CHAIN-OR-WRONG
echo alpha | findstr alpha && echo PIPE-AND-OK
echo alpha | findstr zzz || echo PIPE-OR-OK
findstr zzz /tmp/absent9.txt 2> /tmp/l9err.txt
if exist /tmp/l9err.txt echo REDIR2-OK
findstr alpha /tmp/l9.txt 2>&1 && echo MERGE21-OK
echo UPPER>> /tmp/l9.txt
echo LOT9-TERMINE
