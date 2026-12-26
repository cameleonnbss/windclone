@echo off
reg query HKLM\Software\WindClone /v Owner
if errorlevel 1 echo REG-PERSIST-FAIL
if not errorlevel 1 echo REG-PERSIST-OK
attrib /tmp/l5/a.txt
if exist /tmp/reg.reg echo REG-EXPORT-PERSIST-OK
setx
if not errorlevel 1 echo SETX-PERSIST-OK
echo LOT5B-TERMINE
