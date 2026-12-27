@echo off
echo === SET /A ===
set X=5
set Y=3
set /a SUM=X+Y*2
echo SUM=%SUM%
set /a PAREN=(X+Y)*2
echo PAREN=%PAREN%
set H=0x10
set /a HEXVAR=H+1
echo HEXVAR=%HEXVAR%
set /a LITHEX=0x1A
echo LITHEX=%LITHEX%
set /a COMBO=(1,2,3)
echo COMBO=%COMBO%
set /a BIT=(1<<4)|3
echo BIT=%BIT%
echo === IF ===
set FLAG=oui
if defined FLAG echo DEFINED-OK
if not defined NOPE echo NOTDEFINED-OK
if "%FLAG%"=="oui" (
  echo IF-ELSE-TRUE
) else (
  echo IF-ELSE-FALSE
)
if not "%FLAG%"=="non" echo IF-NOT-OK
if exist /tmp/lot8.bat echo IF-EXIST-OK
if exist /tmp/absent8.txt echo IF-EXIST-WRONG
set MODE=skip
if "%MODE%"=="skip" goto cible
echo GOTO-IF-WRONG
:cible
echo GOTO-IF-OK
echo === CALL ===
set RES=0
call :addition 20 22
echo ADD=%RES%
call :salut WindClone
call lot8sub param1
echo ERREUR=%ERRORLEVEL%
if "%SUBVAR%"=="depuis-sous" echo CALL-RETOUR-OK
echo === EXIT /B ===
call :retour
echo RETOUR=%ERRORLEVEL%
goto apres
:addition
set /a RES=%1+%2
goto :eof
:salut
echo SALUT-%1
goto :eof
:retour
echo DANS-SOUS
exit /b 3
:apres
echo LOT8-TERMINE
