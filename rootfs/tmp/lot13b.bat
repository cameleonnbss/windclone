@echo off
md /tmp/l13b
md /tmp/l13b/extract
echo bonjour> /tmp/l13b/a.txt
echo bonjour> /tmp/l13b/b.txt
echo autre> /tmp/l13b/c.txt
echo === COMP ===
comp /tmp/l13b/a.txt /tmp/l13b/b.txt
if errorlevel 1 echo COMP-SAME-WRONG
comp /tmp/l13b/a.txt /tmp/l13b/c.txt
if errorlevel 1 echo COMP-DIFF-OK
echo === TAR ===
cd /tmp/l13b
tar -cf archive.tar -C /tmp/l13b a.txt b.txt
tar -tf archive.tar
tar -xf archive.tar -C /tmp/l13b/extract
if exist /tmp/l13b/extract/a.txt echo TAR-EXTRACT-OK
cd /
echo === WHERE ===
where tar
if errorlevel 1 echo WHERE-TAR-WRONG
cd /tmp
where lot13b.bat
cd /
where introuvable_xyz
if errorlevel 1 echo WHERE-MISS-OK
echo === TREE FC START ===
tree /f /tmp/l13b
fc /tmp/l13b/a.txt /tmp/l13b/b.txt
start echo
echo === TIMEOUT ===
timeout /t 1 /nobreak
echo TIMEOUT-OK
echo === ASSOC FTYPE ===
assoc .wind=WindDoc
assoc .wind
assoc
ftype WindDoc=txtpad.exe ^%1
ftype WindDoc
ftype
echo ASSOC-FTYPE-SET-OK
echo LOT13B-TERMINE
