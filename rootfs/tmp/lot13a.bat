@echo off
echo === SET /A 64 BITS ===
set /a BIG=4294967296+1
echo BIG=%BIG%
set /a POW=1<<40
echo POW=%POW%
set /a NEG=-4294967297
echo NEG=%NEG%
echo === REG TYPES ===
reg add HKLM\Software\WCLot13 /v Bin /t REG_BINARY /d DEADBEEF
reg query HKLM\Software\WCLot13 /v Bin
reg add HKLM\Software\WCLot13 /v Multi /t REG_MULTI_SZ /d "un;deux"
reg query HKLM\Software\WCLot13 /v Multi
reg export HKLM\Software\WCLot13 /tmp/lot13.reg
reg delete HKLM\Software\WCLot13 /v Bin
reg import /tmp/lot13.reg
reg query HKLM\Software\WCLot13 /v Bin
echo === FINDSTR BORNES ===
md /tmp/l13
echo aaa> /tmp/l13/f.txt
echo aaaa>> /tmp/l13/f.txt
echo aa>> /tmp/l13/f.txt
echo aaaaa>> /tmp/l13/f.txt
findstr /r "^^a{3,4}$" /tmp/l13/f.txt
if not errorlevel 1 echo FINDSTR-BOUNDS-OK
echo === XCOPY ATTRIBUTS ===
md /tmp/l13/src
echo data> /tmp/l13/src/f.txt
attrib +r +h +s +a /tmp/l13/src/f.txt
xcopy /s /e /y /tmp/l13/src /tmp/l13/dst
attrib /tmp/l13/dst/f.txt
if exist /tmp/l13/dst/f.txt echo XCOPY-ATTR-FILE-OK
echo move> /tmp/l13/m.txt
attrib +a /tmp/l13/m.txt
xcopy /m /tmp/l13/m.txt /tmp/l13/mcopy.txt
attrib /tmp/l13/m.txt
attrib /tmp/l13/mcopy.txt
if exist /tmp/l13/mcopy.txt echo XCOPY-M-OK
echo skip> /tmp/l13/s.txt
attrib -a /tmp/l13/s.txt
xcopy /a /tmp/l13/s.txt /tmp/l13/scopy.txt
if not exist /tmp/l13/scopy.txt echo XCOPY-A-SKIP-OK
echo === PING REEL ===
ping -n 1 -w 1500 10.0.2.2
if errorlevel 1 echo PING-GW-WRONG
ping -n 1 -l 40 127.0.0.1
if errorlevel 1 echo PING-LOOP-WRONG
ping example.com
if errorlevel 1 echo PING-DNS-REFUSED-OK
echo LOT13A-TERMINE
