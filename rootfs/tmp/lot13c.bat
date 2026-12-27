@echo off
set VAR=global
call :show A1
echo AVANT=%VAR% ARG=%1
setlocal
set VAR=local
echo DANS=%VAR%
call :sub un deux trois
echo APRES-APPEL=%VAR% ARG=%1
endlocal
echo HORS=%VAR%
setlocal enabledelayedexpansion
set N=0
for /l %%i in (1,1,3) do set /a N=!N!+%%i
echo DELAYED=!N!
endlocal
echo DELAYED-OFF=%N%
call :outer
goto done
:show
echo SHOW0=%0 SHOW1=%1
goto :eof
:sub
echo SUB1=%1 SUB2=%2
shift
echo AFTER-SHIFT=%1 %2
if "%1"=="deux" echo SHIFT-OK
goto :eof
:outer
call :inner
echo OUTER-RETURN
goto :eof
:inner
echo INNER-OK
goto :eof
:done
echo LOT13C-TERMINE
