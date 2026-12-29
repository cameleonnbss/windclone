@echo off
echo === CURL CORPS LONG ===
md /tmp/l17d
set LINE=0123456789-0123456789-0123456789-0123456789-0123456789
for /l %%i in (1,1,55) do echo %LINE%>> /tmp/l17d/big.txt
curl -s -T /tmp/l17d/big.txt -o /tmp/l17d/up.txt http://10.0.2.2:8080/uploadbig
set RCUP=%errorlevel%
echo RCUP=%RCUP%
if not "%RCUP%"=="0" echo CURL-BIGUP-FAIL
findstr /c:"RECV:3025" /tmp/l17d/up.txt
if errorlevel 1 echo CURL-BIGUP-LEN-FAIL
findstr /c:"TAIL:6789-0123456789" /tmp/l17d/up.txt
if errorlevel 1 echo CURL-BIGUP-TAIL-FAIL
findstr /c:"RANGE:none" /tmp/l17d/up.txt
if errorlevel 1 echo CURL-BIGUP-RANGE-FAIL
curl -s -T /tmp/l17d/big.txt -C 5 -o /tmp/l17d/upr.txt http://10.0.2.2:8080/uploadbig
set RCUR=%errorlevel%
echo RCUR=%RCUR%
if not "%RCUR%"=="0" echo CURL-BIGRESUME-FAIL
findstr /c:"RECV:3020" /tmp/l17d/upr.txt
if errorlevel 1 echo CURL-BIGRESUME-LEN-FAIL
findstr /c:"RANGE:bytes 5-" /tmp/l17d/upr.txt
if errorlevel 1 echo CURL-BIGRESUME-RANGE-FAIL
echo === CURL PROXY HTTP ===
set HTTP_PROXY=http://10.0.2.2:8888
curl -s -o /tmp/l17d/proxy1.txt http://10.0.2.2:8080/file
set RCP1=%errorlevel%
echo RCP1=%RCP1%
if not "%RCP1%"=="0" echo CURL-PROXY-ENV-FAIL
findstr /c:"PROXY-TARGET:http://10.0.2.2:8080/file" /tmp/l17d/proxy1.txt
if errorlevel 1 echo CURL-PROXY-ENV-TARGET-FAIL
findstr /c:"PROXY-HOST:10.0.2.2:8080" /tmp/l17d/proxy1.txt
if errorlevel 1 echo CURL-PROXY-ENV-HOST-FAIL
set HTTP_PROXY=
curl -s --proxy http://10.0.2.2:8888 -o /tmp/l17d/proxy2.txt http://10.0.2.2:8080/status404
set RCP2=%errorlevel%
echo RCP2=%RCP2%
if not "%RCP2%"=="0" echo CURL-PROXY-OPT-FAIL
findstr /c:"PROXY-TARGET:http://10.0.2.2:8080/status404" /tmp/l17d/proxy2.txt
if errorlevel 1 echo CURL-PROXY-OPT-TARGET-FAIL
curl -s -k --proxy http://10.0.2.2:8888 -o /tmp/l17d/proxy3.txt https://10.0.2.2:8443/secure
set RCP3=%errorlevel%
echo RCP3=%RCP3%
if not "%RCP3%"=="0" echo CURL-PROXY-HTTPS-WRONG
findstr /c:"secure-lot16" /tmp/l17d/proxy3.txt
if errorlevel 1 echo CURL-PROXY-HTTPS-BODY-FAIL
echo === CURL HTTP/2 ===
curl -s --http2 -o /tmp/l17d/h2.txt http://10.0.2.2:8080/file
findstr /c:"file-body-lot16" /tmp/l17d/h2.txt
if errorlevel 1 echo CURL-HTTP2-FALLBACK-FAIL
echo LOT17D-TERMINE
