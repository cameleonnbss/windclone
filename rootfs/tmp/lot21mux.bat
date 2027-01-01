@echo off
echo === LOT 21 HTTP/2 MULTI-FLUX, GROS CORPS ET -L ===
md /tmp/l21
echo === QUATRE FLUX ===
curl -s -k --http2 -o /tmp/l21/s1.txt https://10.0.2.2:8443/m1 -o /tmp/l21/s2.txt https://10.0.2.2:8443/m2 -o /tmp/l21/s3.txt https://10.0.2.2:8443/m3 -o /tmp/l21/s4.txt https://10.0.2.2:8443/m4
set MRC=%errorlevel%
echo MRC=%MRC%
if not "%MRC%"=="0" echo MUX4-RC-FAIL
findstr /c:"lot21-stream-1" /tmp/l21/s1.txt
if errorlevel 1 echo MUX4-1-FAIL
findstr /c:"lot21-stream-2" /tmp/l21/s2.txt
if errorlevel 1 echo MUX4-2-FAIL
findstr /c:"lot21-stream-3" /tmp/l21/s3.txt
if errorlevel 1 echo MUX4-3-FAIL
findstr /c:"lot21-stream-4" /tmp/l21/s4.txt
if errorlevel 1 echo MUX4-4-FAIL
echo === DEUXIEME REPONSE PLUS DE 64 KO ===
curl -s -k --http2 -o /tmp/l21/b1.txt https://10.0.2.2:8443/big1 -o /tmp/l21/b2.txt https://10.0.2.2:8443/big2
set BRC=%errorlevel%
echo BRC=%BRC%
if not "%BRC%"=="0" echo BIG2-RC-FAIL
findstr /c:"first-lot21-ok" /tmp/l21/b1.txt
if errorlevel 1 echo BIG2-1-FAIL
type /tmp/l21/b2.txt | findstr /c:"END-LOT21-96K"
if errorlevel 1 echo BIG2-2-FAIL
echo === CORPS ENVOYE PLUS DE 4095 OCTETS ECHO DEUX FLUX ===
for /l %%i in (1,1,100) do echo LIGNE-%%i-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX>> /tmp/l21/up.txt
for /l %%i in (1,1,20) do echo FIN-%%i-YYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYY>> /tmp/l21/up.txt
curl -s -k --http2 -T /tmp/l21/up.txt -o /tmp/l21/e1.txt https://10.0.2.2:8443/put1 -o /tmp/l21/e2.txt https://10.0.2.2:8443/put2
set ERC=%errorlevel%
echo ERC=%ERC%
if not "%ERC%"=="0" echo BIGBODY-RC-FAIL
fc /b /tmp/l21/up.txt /tmp/l21/e1.txt
if errorlevel 1 echo BIGBODY-1-FAIL
fc /b /tmp/l21/up.txt /tmp/l21/e2.txt
if errorlevel 1 echo BIGBODY-2-FAIL
type /tmp/l21/e1.txt | findstr /c:"FIN-20-YYYY"
if errorlevel 1 echo BIGBODY-TAIL1-FAIL
type /tmp/l21/e2.txt | findstr /c:"FIN-20-YYYY"
if errorlevel 1 echo BIGBODY-TAIL2-FAIL
echo === SUIVI -L DEUX FLUX ===
curl -s -k -L --http2 -o /tmp/l21/r1.txt https://10.0.2.2:8443/redir1 -o /tmp/l21/r2.txt https://10.0.2.2:8443/redir2
set LRC=%errorlevel%
echo LRC=%LRC%
if not "%LRC%"=="0" echo FOLLOW-RC-FAIL
findstr /c:"final-lot21-1" /tmp/l21/r1.txt
if errorlevel 1 echo FOLLOW-1-FAIL
findstr /c:"final-lot21-2" /tmp/l21/r2.txt
if errorlevel 1 echo FOLLOW-2-FAIL
echo LOT21MUX-TERMINE
