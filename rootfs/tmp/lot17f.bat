@echo off
echo === CMDCMDLINE ===
echo CMDLINE=%cmdcmdline%
echo %cmdcmdline%> /tmp/l17f/cmdline.txt
findstr /c:"C:\Windows\system32\cmd.exe /c C:\tmp\lot17f.bat" /tmp/l17f/cmdline.txt
if errorlevel 1 echo CMDCMD-WRONG
echo === SETX ET PATH ===
setx WCL17 bonjour
if errorlevel 1 echo SETX-USER-FAIL
echo WCL17=%WCL17%
setx PATH=C:\outils
if errorlevel 1 echo SETX-PATH-FAIL
echo PATH=%PATH%
set PATH=C:\Windows\system32;C:\Windows;C:\outils
echo === TAR BZIP2 ET XZ ===
md /tmp/l17f
md /tmp/l17f/outb
md /tmp/l17f/outx
md /tmp/l17f/src
echo bonjour-l17f> /tmp/l17f/src/a.txt
echo monde-l17f>> /tmp/l17f/src/b.txt
cd /tmp/l17f
tar -cjf a.tar.bz2 -C /tmp/l17f src
if errorlevel 1 echo TAR-BZ2-CREATE-FAIL
tar -cJf a.tar.xz -C /tmp/l17f src
if errorlevel 1 echo TAR-XZ-CREATE-FAIL
tar -tjf a.tar.bz2 > /tmp/l17f/listb.txt
if errorlevel 1 echo TAR-BZ2-LIST-FAIL
findstr /c:"src/a.txt" /tmp/l17f/listb.txt
if errorlevel 1 echo TAR-BZ2-LIST-MISS-FAIL
tar -tJf a.tar.xz > /tmp/l17f/listx.txt
if errorlevel 1 echo TAR-XZ-LIST-FAIL
findstr /c:"src/b.txt" /tmp/l17f/listx.txt
if errorlevel 1 echo TAR-XZ-LIST-MISS-FAIL
tar -xjf a.tar.bz2 -C /tmp/l17f/outb
if errorlevel 1 echo TAR-BZ2-EXTRACT-FAIL
comp /tmp/l17f/src/a.txt /tmp/l17f/outb/src/a.txt
if errorlevel 1 echo TAR-BZ2-COMP-FAIL
tar -xJf a.tar.xz -C /tmp/l17f/outx
if errorlevel 1 echo TAR-XZ-EXTRACT-FAIL
comp /tmp/l17f/src/b.txt /tmp/l17f/outx/src/b.txt
if errorlevel 1 echo TAR-XZ-COMP-FAIL
cd /
echo === PING IPV6 REEL ===
ping -6 -n 2 ::1
if errorlevel 1 echo PING6-LOOP-FAIL
ping -6 -n 1 -w 1500 fec0::2
if errorlevel 1 echo PING6-FEC0-FAIL
echo LOT17F-TERMINE
