@echo off
echo === CALL DANS FOR /F ===
md /tmp/l17e
call :make
for /f %%a in (/tmp/l17e/list.txt) do call :sub %%a
echo === CALL DANS BLOC IF ===
if 1==1 (
  call :inblock
) else (
  echo IF-NO-FAIL
)
if 1==2 (
  echo IF-ELSE-NO-FAIL
) else (
  call :inblock2
)
set COUNT=0
for /f %%a in (/tmp/l17e/list.txt) do if "%%a"=="un" call :sub2 %%a
echo === REDIRECTIONS 2^>^&1 ===
cat /tmp/l17e/absent.txt > /tmp/l17e/mix1.txt 2>&1
findstr /c:"cannot open" /tmp/l17e/mix1.txt
if errorlevel 1 echo R2AND1-GT-FAIL
cat /tmp/l17e/absent.txt >> /tmp/l17e/mix1.txt 2>&1
findstr /r "cannot open" /tmp/l17e/mix1.txt
if errorlevel 1 echo R2AND1-APPEND-FAIL
cat /tmp/l17e/absent.txt 2>&1 | findstr /c:"cannot open"
if errorlevel 1 echo R2AND1-PIPE-FAIL
findstr /c:"absent" /tmp/l17e/absent.txt > /tmp/l17e/order.txt 2>&1
findstr /c:"INTROUVABLE" /tmp/l17e/order.txt
if errorlevel 1 echo R2AND1-INTERNAL-FAIL
cat /tmp/l17e/absent.txt > /tmp/l17e/order2.txt 2>&1
if not exist /tmp/l17e/order2.txt echo ORDER2-NOFILE-FAIL
findstr /c:"INTROUVABLE" /tmp/l17e/order2.txt
if not errorlevel 1 echo ORDER2-STDERR-IN-FILE-FAIL
echo === SHIFT /N ===
call :shiftest a b c d e
echo LOT17E-TERMINE
goto :eof

:make
echo un> /tmp/l17e/list.txt
echo deux>> /tmp/l17e/list.txt
echo trois>> /tmp/l17e/list.txt
goto :eof

:sub
echo FOR-SUB=%1
if "%1"=="trois" echo FOR-SUB-TROIS-OK
goto :eof

:sub2
set /a COUNT=COUNT+1
echo SUB2=%1 COUNT=%COUNT%
goto :eof

:inblock
echo CALL-IN-IF-OK
if "%1"=="" echo CALL-IF-ARGS-EMPTY-OK
goto :eof

:inblock2
echo CALL-IN-ELSE-OK
goto :eof

:shiftest
echo AVANT=%1,%2,%3,%4,%5
echo STAR=%*
shift /2
echo APRES=%1,%2,%3
echo STAR2=%*
shift 1
echo APRES2=%1,%2
goto :eof
