@echo off
echo === REDIRECTIONS ===
md /tmp/l15d
echo premiere> /tmp/l15d/in.txt
echo seconde>> /tmp/l15d/in.txt
echo alpha > /tmp/l15d/out.txt
echo beta >> /tmp/l15d/out.txt
type /tmp/l15d/out.txt
findstr /c:"beta" /tmp/l15d/out.txt
if errorlevel 1 echo REDIR-APPEND-FAIL
sort < /tmp/l15d/in.txt > /tmp/l15d/sorted.txt
findstr /c:"seconde" /tmp/l15d/sorted.txt
if errorlevel 1 echo REDIR-IN-FAIL
cat /tmp/l15d/absent.txt > /tmp/l15d/mix.txt 2>&1
findstr /c:"cannot open" /tmp/l15d/mix.txt
if errorlevel 1 echo REDIR-2AND1-FAIL
echo === TUBES ENTRE COMMANDES INTERNES ===
type /tmp/l15d/in.txt | findstr /r "^sec"
if errorlevel 1 echo PIPE-INTERNAL-FAIL
dir /tmp | findstr /c:"lot15d.bat"
if errorlevel 1 echo PIPE-DIR-FAIL
echo === MORE ===
for /l %%i in (1,1,12) do echo ligne-%%i>> /tmp/l15d/lines.txt
type /tmp/l15d/lines.txt | more
echo LOT15D-TERMINE
