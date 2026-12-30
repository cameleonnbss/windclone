@echo off
echo === CURL HTTPS PAR CONNECT ===
md /tmp/l18d
curl -s -k --proxy http://10.0.2.2:8888 -o /tmp/l18d/tls.txt https://10.0.2.2:8443/secure
set RCC=%errorlevel%
echo RCC=%RCC%
if not "%RCC%"=="0" echo CURL-CONNECT-FAIL
findstr /c:"secure-lot16" /tmp/l18d/tls.txt
if errorlevel 1 echo CURL-CONNECT-BODY-FAIL
curl -s --proxy http://10.0.2.2:8888 -o /tmp/l18d/cert.txt https://10.0.2.2:8443/secure
set RCV=%errorlevel%
echo RCV=%RCV%
if not "%RCV%"=="60" echo CURL-CONNECT-CERT-FAIL
echo === CURL HTTP2 DOCUMENTE ===
curl -s --http2 -o /tmp/l18d/h2.txt http://10.0.2.2:8080/file
set RCH=%errorlevel%
echo RCH=%RCH%
if not "%RCH%"=="0" echo CURL-HTTP2-RC-FAIL
findstr /c:"file-body-lot16" /tmp/l18d/h2.txt
if errorlevel 1 echo CURL-HTTP2-BODY-FAIL
echo LOT18D-TERMINE
