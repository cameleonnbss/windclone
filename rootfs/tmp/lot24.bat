@echo off
echo === LOT 24 CURL CORPS 2 MIO HTTP/2 ===
md /tmp/l24
echo === CURL -D @FICHIER 2 MIO ===
curl -s -k --http2 -d @/tmp/lot24big.txt -o /tmp/l24/in1.txt https://10.0.2.2:8443/echo23
set B1=%errorlevel%
echo B1=%B1%
if not "%B1%"=="0" echo B1-RC-FAIL
fc /b /tmp/lot24big.txt /tmp/l24/in1.txt
if errorlevel 1 echo B1-FC-FAIL
echo === CURL -D @- ENTREE 2 MIO ===
curl -s -k --http2 -d @- -o /tmp/l24/in2.txt https://10.0.2.2:8443/echo23 < /tmp/lot24big.txt
set B2=%errorlevel%
echo B2=%B2%
if not "%B2%"=="0" echo B2-RC-FAIL
fc /b /tmp/lot24big.txt /tmp/l24/in2.txt
if errorlevel 1 echo B2-FC-FAIL
echo === CURL -T FICHIER 2 MIO ===
curl -s -k --http2 -T /tmp/lot24big.txt -o /tmp/l24/in3.txt https://10.0.2.2:8443/echo23
set B3=%errorlevel%
echo B3=%B3%
if not "%B3%"=="0" echo B3-RC-FAIL
fc /b /tmp/lot24big.txt /tmp/l24/in3.txt
if errorlevel 1 echo B3-FC-FAIL
echo === FC /B FICHIER 2 MIO ===
fc /b /tmp/lot24big.txt /tmp/lot24big.txt
if errorlevel 1 echo FC24-FAIL
echo LOT24-TERMINE
