@echo off
echo === HTTP/2 MULTIPLEXE DEUX FLUX ===
md /tmp/l19
curl -s -k --http2 -o /tmp/l19/m1.txt https://10.0.2.2:8443/m1 -o /tmp/l19/m2.txt https://10.0.2.2:8443/m2
set MRC=%errorlevel%
echo MRC=%MRC%
if not "%MRC%"=="0" echo MUX-RC-FAIL
findstr /c:"body-http2-lot19-A" /tmp/l19/m1.txt
if errorlevel 1 echo MUX-A-FAIL
findstr /c:"body-http2-lot19-B" /tmp/l19/m2.txt
if errorlevel 1 echo MUX-B-FAIL
echo LOT19MUX-TERMINE
