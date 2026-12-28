@echo off
echo === CURL -O FICHIER ===
md /tmp/l16d
curl -s -o /tmp/l16d/file.txt http://10.0.2.2:8080/file
set RCGET=%errorlevel%
echo RCGET=%RCGET%
if not "%RCGET%"=="0" echo CURL-FILE-FAIL
findstr /c:"file-body-lot16" /tmp/l16d/file.txt
if errorlevel 1 echo CURL-FILE-BODY-FAIL
echo === CURL --MAX-TIME ===
curl -s -m 2 -o /tmp/l16d/slow.txt http://10.0.2.2:8080/slow
set RCTMO=%errorlevel%
echo RCTMO=%RCTMO%
if not "%RCTMO%"=="28" echo CURL-MAXTIME-WRONG
echo === CURL -K HTTPS AUTO-SIGNE ===
curl -s -o /tmp/l16d/tlsfail.txt https://10.0.2.2:8443/secure
set RCTLS=%errorlevel%
echo RCTLS=%RCTLS%
if not "%RCTLS%"=="60" echo CURL-TLS60-WRONG
curl -s -k -o /tmp/l16d/tlsok.txt https://10.0.2.2:8443/secure
set RCK=%errorlevel%
echo RCK=%RCK%
if not "%RCK%"=="0" echo CURL-K-FAIL
findstr /c:"secure-lot16" /tmp/l16d/tlsok.txt
if errorlevel 1 echo CURL-K-BODY-FAIL
echo === CURL -T ENVOI ET REPRISE ===
echo 0123456789> /tmp/l16d/up.txt
curl -s -T /tmp/l16d/up.txt -o /tmp/l16d/upresp.txt http://10.0.2.2:8080/upload
set RCUP=%errorlevel%
echo RCUP=%RCUP%
if not "%RCUP%"=="0" echo CURL-UPLOAD-FAIL
findstr /c:"UPLOAD:0123456789" /tmp/l16d/upresp.txt
if errorlevel 1 echo CURL-UPLOAD-BODY-FAIL
findstr /c:"CT:application/octet-stream" /tmp/l16d/upresp.txt
if errorlevel 1 echo CURL-UPLOAD-CT-FAIL
findstr /c:"RANGE:none" /tmp/l16d/upresp.txt
if errorlevel 1 echo CURL-UPLOAD-RANGE-FAIL
curl -s -T /tmp/l16d/up.txt -C 5 -o /tmp/l16d/upr.txt http://10.0.2.2:8080/upload
set RCUR=%errorlevel%
echo RCUR=%RCUR%
if not "%RCUR%"=="0" echo CURL-UPRESUME-FAIL
findstr /c:"UPLOAD:56789" /tmp/l16d/upr.txt
if errorlevel 1 echo CURL-UPRESUME-BODY-FAIL
findstr /c:"RANGE:bytes 5-" /tmp/l16d/upr.txt
if errorlevel 1 echo CURL-UPRESUME-RANGE-FAIL
curl -s -T /tmp/l16d/up.txt -C - http://10.0.2.2:8080/upload
set RCUBAD=%errorlevel%
echo RCUBAD=%RCUBAD%
if not "%RCUBAD%"=="2" echo CURL-UPRESUME-DASH-WRONG
echo === CURL -C - REPRISE TELECHARGEMENT ===
curl -s -o /tmp/l16d/resume.txt http://10.0.2.2:8080/partial.txt
curl -s -C - -o /tmp/l16d/resume.txt http://10.0.2.2:8080/resume.txt
set RCDL=%errorlevel%
echo RCDL=%RCDL%
if not "%RCDL%"=="0" echo CURL-DOWNLOAD-RESUME-FAIL
findstr /c:"0123456789-resume-ok" /tmp/l16d/resume.txt
if errorlevel 1 echo CURL-DOWNLOAD-RESUME-BODY-FAIL
echo === CURL 404 -F ===
curl -s -f -o /tmp/l16d/notfound.txt http://10.0.2.2:8080/status404
set RC404=%errorlevel%
echo RC404=%RC404%
if not "%RC404%"=="22" echo CURL-404F-WRONG
echo LOT16D-TERMINE
