@echo off
echo === PING IPV6 ===
ping -6 -n 2 ::1
if errorlevel 1 echo PING6-WRONG
ping -n 1 -w 1000 localhost
if errorlevel 1 echo PING4-WRONG
echo === TAR BZIP2 XZ ===
md /tmp/l15a
md /tmp/l15a/out
echo contenu-lot15a> /tmp/l15a/a.txt
cd /tmp/l15a
tar -cjf a.tar.bz2 -C /tmp/l15a a.txt
if errorlevel 1 echo TAR-BZIP2-WRONG
tar -cJf a.tar.xz -C /tmp/l15a a.txt
if errorlevel 1 echo TAR-XZ-WRONG
md /tmp/l15a/outbz
md /tmp/l15a/outxz
tar -xjf a.tar.bz2 -C /tmp/l15a/outbz
if errorlevel 1 echo TAR-BZ2-EXTRACT-FAIL
comp /tmp/l15a/a.txt /tmp/l15a/outbz/a.txt
if errorlevel 1 echo TAR-BZ2-COMP-FAIL
tar -xJf a.tar.xz -C /tmp/l15a/outxz
if errorlevel 1 echo TAR-XZ-EXTRACT-FAIL
comp /tmp/l15a/a.txt /tmp/l15a/outxz/a.txt
if errorlevel 1 echo TAR-XZ-COMP-FAIL
tar -czf a.tar.gz -C /tmp/l15a a.txt
if errorlevel 1 echo TAR-GZIP-WRONG
tar -tzf a.tar.gz > /tmp/l15a/list.txt
findstr /c:"a.txt" /tmp/l15a/list.txt
if errorlevel 1 echo TAR-LIST-WRONG
tar -xzf a.tar.gz -C /tmp/l15a/out
if not exist /tmp/l15a/out/a.txt echo TAR-EXTRACT-WRONG
comp /tmp/l15a/a.txt /tmp/l15a/out/a.txt
if errorlevel 1 echo TAR-COMP-WRONG
cd /
echo LOT15A-TERMINE
