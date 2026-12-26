@echo off
echo === CHOICE ===
choice /c yn /n /m "Continuer (y/n) ? "
if errorlevel 2 echo CHOICE-Y-WRONG
if not errorlevel 2 echo CHOICE-Y-OK
choice /c ab /n /m "Lettre ? "
if errorlevel 2 echo CHOICE-B-OK
choice /c yn /n /m "Annuler ? "
if errorlevel 2 echo CHOICE-N-OK
echo === FOR ===
mkdir /tmp/l5
mkdir /tmp/l5/sub
echo un> /tmp/l5/a.txt
echo beta> /tmp/l5/rel.txt
echo alpha>> /tmp/l5/rel.txt
echo deux> /tmp/l5/sub/b.txt
echo tmp> /tmp/l5/sub/c.tmp
for /l %%i in (1,2,5) do echo L-%%i
for /r /tmp/l5 %%f in (*.txt) do echo REC=%%f
for /f "delims=" %%i in ('echo bonjour-forf') do echo CMD=%%i
if exist /tmp/l5/sub echo DIR-EXIST-OK
if exist /tmp/l5/sub/b.txt echo FILE-EXIST-OK
if cmdextversion 2 echo CMDEXT-OK
echo === RD DEL ATTRIB ===
mkdir /tmp/l5/gone
mkdir /tmp/l5/gone/deep
echo x> /tmp/l5/gone/deep/x.txt
rd /s /q /tmp/l5/gone
if not exist /tmp/l5/gone echo RD-SQ-OK
mkdir /tmp/l5/gone2
echo y> /tmp/l5/gone2/y.txt
rd /s /tmp/l5/gone2
if not exist /tmp/l5/gone2 echo RD-S-OK
mkdir /tmp/l5/deltree
mkdir /tmp/l5/deltree/sub
echo t> /tmp/l5/deltree/sub/x.tmp
echo k> /tmp/l5/deltree/sub/y.txt
del /s /q /tmp/l5/deltree/*.tmp
if not exist /tmp/l5/deltree/sub/x.tmp echo DEL-S-OK
if exist /tmp/l5/deltree/sub/y.txt echo DEL-S-KEEP-OK
attrib +r /tmp/l5/a.txt
attrib +s /tmp/l5/a.txt
attrib /tmp/l5/a.txt
echo refuse> /tmp/l5/a.txt
type /tmp/l5/a.txt
echo === MOVE COPY ===
echo old> /tmp/l5/m1.txt
echo new> /tmp/l5/m2.txt
move /y /tmp/l5/m1.txt /tmp/l5/m2.txt
if not exist /tmp/l5/m1.txt echo MOVE-Y-OK
echo bin> /tmp/l5/b1.txt
copy /b /tmp/l5/b1.txt /tmp/l5/b2.txt
if exist /tmp/l5/b2.txt echo COPY-B-OK
echo === RELATIFS ===
cd /tmp/l5
find beta rel.txt
sort rel.txt
fc rel.txt rel.txt
cd /
echo === SETX ===
setx WCTEST bonjour
echo SETX=%WCTEST%
echo === REG ===
reg add HKLM\Software\WindClone /v Version /d 0.1.581
reg add HKLM\Software\WindClone /v Owner /d Matt
reg query HKLM\Software\WindClone /v Version
reg export HKLM\Software\WindClone /tmp/reg.reg
reg delete HKLM\Software\WindClone /v Owner
reg query HKLM\Software\WindClone /v Owner
reg import /tmp/reg.reg
reg query HKLM\Software\WindClone /v Owner
echo === PING ===
ping -n 2 -w 100 127.0.0.1
ping -n 3 example.com
echo === TASKKILL ===
taskkill /im sleep
if not errorlevel 1 echo TASKKILL-IM-OK
echo LOT5-TERMINE
