@echo off
echo === SHIFT N ===
call :sub A B C D
goto cwd
:sub
echo S0=%0 ARGS=%1 %2 %3 %4
shift /2
echo AFTER2=%1 %2 %3 %4
if "%1"=="C" echo SHIFT2-OK
shift /1
echo AFTER3=%1 %2
if "%1"=="D" echo SHIFT1-OK
goto :eof
:cwd
echo === SETLOCAL CWD ===
cd /tmp
setlocal
cd /
if exist lot14e.bat echo LOCAL-CWD-WRONG
endlocal
if exist lot14e.bat echo SETLOCAL-CWD-OK
echo LOT14E-TERMINE
