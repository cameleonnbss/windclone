@echo off
echo === LOT 20 PIPES ET REDIRECTIONS MULTIPLEXES ===
md /tmp/l20
echo premier> /tmp/l20/a.txt
echo second>> /tmp/l20/a.txt
echo zzz> /tmp/l20/in.txt
echo aaa>> /tmp/l20/in.txt
echo ignore> /tmp/l20/ignored.txt
echo LEADER> /tmp/l20/lead_ref.txt
> /tmp/l20/lead.txt echo LEADER
type /tmp/l20/lead.txt
findstr /c:"LEADER" /tmp/l20/lead.txt
if errorlevel 1 echo LEAD-REDIR-FAIL
echo hi > /tmp/l20/one.txt > /tmp/l20/two.txt
type /tmp/l20/two.txt
findstr /c:"hi" /tmp/l20/two.txt
if errorlevel 1 echo MULTI-REDIR-FAIL
echo === STDERR AJOUT ===
cat /tmp/l20/absent1.txt 2>> /tmp/l20/err.txt
cat /tmp/l20/absent2.txt 2>> /tmp/l20/err.txt
findstr /c:"cannot open" /tmp/l20/err.txt
if errorlevel 1 echo ERR-APPEND-FAIL
echo === REDIRECTION PAR ETAGE ===
type /tmp/l20/a.txt > /tmp/l20/stage.txt | findstr /c:"premier"
if not errorlevel 1 echo STAGE-REDIR-FAIL
type /tmp/l20/stage.txt
findstr /c:"premier" /tmp/l20/stage.txt
if errorlevel 1 echo STAGE-FILE-FAIL
echo === ENTREE SUR ETAGE CONSOMMATEUR ===
type /tmp/l20/ignored.txt | sort < /tmp/l20/in.txt > /tmp/l20/sorted.txt
type /tmp/l20/sorted.txt
findstr /c:"aaa" /tmp/l20/sorted.txt
if errorlevel 1 echo PIPE-INPUT-FAIL
findstr /c:"ignore" /tmp/l20/sorted.txt
if not errorlevel 1 echo PIPE-INPUT-OVERRIDE-FAIL
echo === QUATRE ETAGES ===
dir /b /a:-d /tmp/l20 | findstr /c:"a.txt" | findstr /c:"a" | sort
if errorlevel 1 echo FOUR-STAGE-FAIL
echo === CALL REDIRIGE ET TUBE ===
call :sub > /tmp/l20/call.txt
findstr /c:"CALL-REDIR-OK" /tmp/l20/call.txt
if errorlevel 1 echo CALL-REDIR-FAIL
call :sub | findstr /c:"CALL-REDIR-OK"
if errorlevel 1 echo CALL-PIPE-FAIL
echo LOT20-TERMINE
goto :eof

:sub
echo CALL-REDIR-OK
goto :eof
