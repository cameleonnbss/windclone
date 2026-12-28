@echo off
set OUTER=avant
echo === SOUS-PROGRAMMES ===
call :sub 5 7
set RC=%errorlevel%
set GE=no
set LV13=no
set LT=no
if errorlevel 12 set GE=yes
if errorlevel 13 set LV13=yes
if not errorlevel 12 set LT=yes
echo RETOUR=%RC% GE=%GE% LV13=%LV13% LT=%LT%
if not "%RC%"=="12" echo EL-RC-WRONG
if not "%GE%"=="yes" echo EL-GE-12-FAIL
if not "%LV13%"=="no" echo EL-13-WRONG
if not "%LT%"=="no" echo EL-LT-12-WRONG
call :local
echo APRES-APPEL=%OUTER%
if "%OUTER%"=="avant" echo SETLOCAL-RESTORE-OK
findstr /c:"zzz-introuvable" /tmp/l15e_marker.txt
if errorlevel 2 echo EL-NOT-UPDATED-WRONG
if errorlevel 1 echo EL-UPDATED-OK
call :nested one two
goto apres
:sub
set /a S=%1+%2
echo SUB-S=%S% ARGS=%1,%2
echo local> /tmp/l15e_marker.txt
setlocal
set OUTER=sub
cd /tmp
echo DANS=%OUTER%
endlocal
exit /b 12
:local
setlocal
set OUTER=modifie
echo LOCAL=%OUTER%
endlocal
goto :eof
:nested
call :inner %1
echo NESTED-BACK
goto :eof
:inner
echo INNER=%1
goto :eof
:apres
echo APRES-GOTO
if exist /tmp/l15e_marker.txt echo CALL-MARKER-OK
del /q /tmp/l15e_marker.txt
echo LOT15E-TERMINE
