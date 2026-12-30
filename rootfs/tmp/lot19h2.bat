@echo off
echo === HTTP/2 ALPN HPACK TRAMES ===
md /tmp/l19
curl -s -k --http2 -o /tmp/l19/h2.txt https://10.0.2.2:8443/h2
set H2RC=%errorlevel%
echo H2RC=%H2RC%
if not "%H2RC%"=="0" echo H2-RC-FAIL
findstr /c:"body-http2-lot19" /tmp/l19/h2.txt
if errorlevel 1 echo H2-BODY-FAIL
echo LOT19H2-TERMINE
