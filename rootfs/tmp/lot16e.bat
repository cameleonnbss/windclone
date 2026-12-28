@echo off
echo === SCRIPT BATCH COMPLET ===
md /tmp/l16
call :make
set COUNT=0
set TOTAL=0
for /f "tokens=1,2 delims=:" %%a in (/tmp/l16/data.txt) do if "%%a"=="item" set /a COUNT=COUNT+1
for /f "tokens=1,2 delims=:" %%a in (/tmp/l16/data.txt) do if "%%a"=="item" set /a TOTAL=TOTAL+%%b
echo COUNT=%COUNT% TOTAL=%TOTAL%
call :report
type /tmp/l16/result.txt
comp /tmp/l16/result.txt /tmp/l16/expected.txt
if errorlevel 1 echo SCRIPT-COMP-FAIL
if not errorlevel 1 echo SCRIPT-COMP-OK
echo LOT16E-TERMINE
goto :eof

:make
echo item:10> /tmp/l16/data.txt
echo skip:zz>> /tmp/l16/data.txt
echo item:20>> /tmp/l16/data.txt
echo item:30>> /tmp/l16/data.txt
goto :eof

:report
echo COUNT=%COUNT%> /tmp/l16/result.txt
echo TOTAL=%TOTAL%>> /tmp/l16/result.txt
findstr /r "^^item:[0-9][0-9]*$" /tmp/l16/data.txt >> /tmp/l16/result.txt
echo COUNT=3> /tmp/l16/expected.txt
echo TOTAL=60>> /tmp/l16/expected.txt
echo item:10>> /tmp/l16/expected.txt
echo item:20>> /tmp/l16/expected.txt
echo item:30>> /tmp/l16/expected.txt
goto :eof
