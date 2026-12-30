@echo off
setlocal enabledelayedexpansion
echo === SCRIPT COMPLET BOUT EN BOUT ===
md /tmp/l18f
echo ;sauter> /tmp/l18f/data.txt
echo pomme,3>> /tmp/l18f/data.txt
echo poire,4>> /tmp/l18f/data.txt
set TOTAL=0
for /f "usebackq eol=; skip=1 delims=, tokens=1,2" %%a in ("/tmp/l18f/data.txt") do (
  echo LIGNE=%%a-%%b
  call :add %%a %%b
)
echo TOTAL=!TOTAL!
if not "!TOTAL!"=="7" echo E2E-TOTAL-FAIL
call :double !TOTAL!
echo DOUBLE=!TOTAL!
if not "!TOTAL!"=="14" echo E2E-DOUBLE-FAIL
cmd /c echo E2E-CMDC-OK> /tmp/l18f/c.txt
cmd /c exit /b 4
set E2ERC=%errorlevel%
echo E2ERC=%E2ERC%
if not "%E2ERC%"=="4" echo E2E-CMDC-RC-FAIL
findstr /c:"E2E-CMDC-OK" /tmp/l18f/c.txt
if errorlevel 1 echo E2E-CMDC-OUT-FAIL
start /wait echo E2E-START-OK
if errorlevel 1 echo E2E-START-FAIL
echo 1> /tmp/l18f/a.txt
echo 1> /tmp/l18f/b.txt
comp /tmp/l18f/a.txt /tmp/l18f/b.txt
if errorlevel 1 echo E2E-COMP-FAIL
fc /b /tmp/l18f/a.txt /tmp/l18f/b.txt
if errorlevel 1 echo E2E-FCB-FAIL
call l18sub un ok
set SUBRC=%errorlevel%
echo SUBRC=%SUBRC%
if not "%SUBRC%"=="7" echo E2E-CALL-RC-FAIL
endlocal
echo LOT18F-TERMINE
goto :eof

:add
set /a TOTAL=!TOTAL!+%2
goto :eof

:double
set /a TOTAL=!TOTAL!*2
goto :eof
