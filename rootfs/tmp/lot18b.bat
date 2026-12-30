@echo off
echo === DELAYED BLOC ET BOUCLE ===
setlocal enabledelayedexpansion
set V=avant
if 1==1 (
  set V=bloc-apres
  echo BLOC=!V!
)
set V=avant-boucle
for /l %%i in (1,1,3) do (
  set V=iter-%%i
  echo LOOP=!V!
)
echo === SETLOCAL IMBRIQUE ===
setlocal disabledelayedexpansion
set V=interne
echo INNER=!V!
endlocal
echo OUTER=!V!
setlocal enabledelayedexpansion
set V=niveau2
echo NESTED=!V!
endlocal
echo BACK=!V!
endlocal
echo === CMDCMD LINE ===
echo CMDLINE=%cmdcmdline%
echo %cmdcmdline%> /tmp/l18bcmd.txt
findstr /c:"C:\Windows\system32\cmd.exe /c C:\tmp\lot18b.bat" /tmp/l18bcmd.txt
if errorlevel 1 echo CMDCMD-WRONG
echo === CALL ENTRE DEUX BAT ===
call l18sub un deux
set SURC=%errorlevel%
echo SURC=%SURC%
if not "%SURC%"=="7" echo CALL-RET-FAIL
if not "%SUBRES%"=="un-deux" echo CALL-VAL-FAIL
call l18sub seul
set SURC2=%errorlevel%
echo SURC2=%SURC2%
if not "%SURC2%"=="3" echo CALL-RET2-FAIL
echo === CMD C ET K ===
cmd /c echo CMDC-OK
cmd /c exit /b 5
set RCCC=%errorlevel%
echo RCCC=%RCCC%
if not "%RCCC%"=="5" echo CMDC-EXIT-FAIL
cmd /k echo CMDK-OK
cmd /c l18exit
set RCEX=%errorlevel%
echo RCEX=%RCEX%
if not "%RCEX%"=="9" echo CMDC-SCRIPT-RC-FAIL
echo LOT18B-TERMINE
