@echo off
echo === LOT 22 CURL -D @FICHIER ===
md /tmp/l22
for /l %%i in (1,1,60) do echo DATA-%%i-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX>> /tmp/l22/body.txt
for /l %%i in (1,1,10) do echo FIN-%%i-YYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYY>> /tmp/l22/body.txt
curl -s -k --http2 -d @/tmp/l22/body.txt -o /tmp/l22/echo.txt https://10.0.2.2:8443/echo22
set DRC=%errorlevel%
echo DRC=%DRC%
if not "%DRC%"=="0" echo DATA-RC-FAIL
fc /b /tmp/l22/body.txt /tmp/l22/echo.txt
if errorlevel 1 echo DATA-FC-FAIL
findstr /c:"FIN-10-YYYY" /tmp/l22/echo.txt
if errorlevel 1 echo DATA-TAIL-FAIL
curl -s -k --http2 -d @/tmp/l22/nope.txt -o /tmp/l22/no.txt https://10.0.2.2:8443/echo22
set MRC=%errorlevel%
echo MRC=%MRC%
if not "%MRC%"=="26" echo DATA-MISSING-FAIL
echo LOT22MUX-TERMINE
