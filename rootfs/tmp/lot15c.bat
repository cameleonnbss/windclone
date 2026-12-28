@echo off
echo === FOR /F /L /IN ===
md /tmp/l15c
echo un:alpha:10> /tmp/l15c/data.txt
echo deux:beta:20>> /tmp/l15c/data.txt
echo trois:gamma:30>> /tmp/l15c/data.txt
for /f "tokens=2 delims=:" %%a in (/tmp/l15c/data.txt) do echo F=%%a
for /f "skip=1 tokens=3 delims=:" %%b in ('type /tmp/l15c/data.txt') do echo CMD=%%b
for /l %%i in (1,1,3) do echo L=%%i
for %%i in (rouge vert bleu) do echo ITEM=%%i
echo === SET /A COMPLET ===
set /a A=5
set /a B=10
set /a CMP=A<B
if %CMP%==1 echo CMP-LT-OK
set /a EQ=(A+B)==15
if %EQ%==1 echo CMP-EQ-OK
set /a LOG=A<B && B>5
if %LOG%==1 echo LOG-AND-OK
set /a OR=A>B || B==10
if %OR%==1 echo LOG-OR-OK
set /a NE=A!=B
echo NE=%NE%
echo === FINDSTR /R ===
echo alpha123> /tmp/l15c/words.txt
echo beta45>> /tmp/l15c/words.txt
echo 42>> /tmp/l15c/words.txt
findstr /r "^^alpha[0-9][0-9][0-9]$" /tmp/l15c/words.txt
if errorlevel 1 echo FINDSTR-REGEX-FAIL
findstr /r "[0-9][0-9]" /tmp/l15c/words.txt
if errorlevel 1 echo FINDSTR-DIGITS-FAIL
echo === XCOPY ROBOCOPY ===
echo source-xcopy> /tmp/l15c/src.txt
xcopy /y /tmp/l15c/src.txt /tmp/l15c/dst.txt
if exist /tmp/l15c/dst.txt echo XCOPY-OK
md /tmp/l15c/rsrc
echo robo> /tmp/l15c/rsrc/r.txt
robocopy /e /tmp/l15c/rsrc /tmp/l15c/rdst
if exist /tmp/l15c/rdst/r.txt echo ROBOCOPY-OK
echo === CHOICE TIMEOUT START ===
choice /c yn /n /m "Choix lot15 ? "
if errorlevel 2 echo CHOICE-N-WRONG
if not errorlevel 2 echo CHOICE-Y-OK
timeout /t 1 /nobreak
echo TIMEOUT-OK
start echo
echo LOT15C-TERMINE
