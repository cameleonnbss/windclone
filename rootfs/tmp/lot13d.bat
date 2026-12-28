@echo off
echo === CURL HTTP REEL ===
curl -s -o /tmp/l13curl.txt http://10.0.2.2:8080/curl.txt
if exist /tmp/l13curl.txt echo CURL-FILE-OK
type /tmp/l13curl.txt
findstr /c:"bonjour-curl" /tmp/l13curl.txt
if not errorlevel 1 echo CURL-BODY-OK
curl -s -f http://10.0.2.2:8080/absent.txt
if errorlevel 1 echo CURL-404-OK
echo LOT13D-TERMINE
