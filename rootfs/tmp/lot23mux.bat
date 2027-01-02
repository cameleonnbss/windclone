@echo off
echo === LOT 23 CURL -D @- ET CORPS 1 MIO ===
md /tmp/l23
echo === CURL -D @- AVEC ENTREE REDIRIGEE ===
curl -s -k --http2 -d @- -o /tmp/l23/in1.txt https://10.0.2.2:8443/echo23 < /tmp/lot23body.txt
set I1=%errorlevel%
echo I1=%I1%
if not "%I1%"=="0" echo IN1-RC-FAIL
fc /b /tmp/lot23body.txt /tmp/l23/in1.txt
if errorlevel 1 echo IN1-FC-FAIL
echo === CURL -D @- DANS UN TUBE ===
type /tmp/lot23body.txt | curl -s -k --http2 -d @- -o /tmp/l23/in2.txt https://10.0.2.2:8443/echo23
set I2=%errorlevel%
echo I2=%I2%
if not "%I2%"=="0" echo IN2-RC-FAIL
fc /b /tmp/lot23body.txt /tmp/l23/in2.txt
if errorlevel 1 echo IN2-FC-FAIL
echo === CURL -D @FICHIER PLUS DE 65535 OCTETS ===
curl -s -k --http2 -d @/tmp/lot23bodybig.txt -o /tmp/l23/in3.txt https://10.0.2.2:8443/echo23
set I3=%errorlevel%
echo I3=%I3%
if not "%I3%"=="0" echo IN3-RC-FAIL
fc /b /tmp/lot23bodybig.txt /tmp/l23/in3.txt
if errorlevel 1 echo IN3-FC-FAIL
echo === CURL -T FICHIER PLUS DE 65535 OCTETS ===
curl -s -k --http2 -T /tmp/lot23bodybig.txt -o /tmp/l23/in4.txt https://10.0.2.2:8443/echo23
set I4=%errorlevel%
echo I4=%I4%
if not "%I4%"=="0" echo IN4-RC-FAIL
fc /b /tmp/lot23bodybig.txt /tmp/l23/in4.txt
if errorlevel 1 echo IN4-FC-FAIL
echo === CURL -D @- SANS ENTREE ===
curl -s -k --http2 -d @- -o /tmp/l23/in5.txt https://10.0.2.2:8443/echo23
set I5=%errorlevel%
echo I5=%I5%
if not "%I5%"=="26" echo IN5-RC-FAIL
echo LOT23MUX-TERMINE
