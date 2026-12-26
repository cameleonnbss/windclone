@echo off
:: commentaire deux-points
rem commentaire rem
set GREET=bonjour
echo VAR=%GREET%
set /a N=2+3*4
echo CALC=%N%
set /a B=(1+2)*3
echo CALC2=%B%
set /a B=B+B
echo CALC3=%B%
set /p NOM=< /tmp/input.txt
echo NOM=%NOM%
if defined GREET echo DEFINED-OK
if exist /tmp/lot1.bat echo EXIST-OK
if "%GREET%"=="bonjour" (
  echo IF-TRUE
) else (
  echo IF-FALSE
)
if not "%GREET%"=="x" echo IFNEQ-OK
findstr zzz /tmp/input.txt
if errorlevel 1 echo ERR-OK
cd /tmp
mkdir rep1
for %%f in (lot1.bat) do echo FOR-FILE=%%f
for /d %%d in (rep*) do echo FOR-DIR=%%d
goto section
echo GOTO-SKIPPED
:section
echo GOTO-OK
call :sub A B
goto after
:sub
echo SUB %1 %2 %*
goto :eof
:after
echo DP0=%~dp0
echo NX0=%~nx0
echo redirection > /tmp/out1.txt
type /tmp/out1.txt
echo pipeword | findstr pipeword
echo setp-interactif
set /p REP=Entrez votre nom :
echo REP=%REP%
echo LOT1-TERMINE
