@echo off
echo === TAR GZIP ===
md /tmp/l14t
md /tmp/l14t/out
echo alpha-ligne-un> /tmp/l14t/a.txt
echo beta-ligne-deux> /tmp/l14t/b.txt
cd /tmp/l14t
tar -czf archive.tar.gz -C /tmp/l14t a.txt b.txt
if errorlevel 1 echo TAR-GZ-CREATE-FAIL
tar -tzf archive.tar.gz > /tmp/l14t/list.txt
findstr /c:"a.txt" /tmp/l14t/list.txt
if errorlevel 1 echo TAR-GZ-LIST-FAIL
tar -xzf archive.tar.gz -C /tmp/l14t/out
if not exist /tmp/l14t/out/a.txt echo TAR-GZ-EXTRACT-FAIL
comp /tmp/l14t/a.txt /tmp/l14t/out/a.txt
if errorlevel 1 echo TAR-GZ-COMP-FAIL
gzip -t archive.tar.gz
if errorlevel 1 echo TAR-GZ-TEST-FAIL
cd /
echo LOT14C-TERMINE
