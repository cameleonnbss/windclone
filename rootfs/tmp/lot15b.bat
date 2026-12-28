@echo off
echo === CURL COOKIES ===
curl -s -c /tmp/l15jar.txt -o /tmp/l15cookie.txt http://10.0.2.2:8080/cookie
if errorlevel 1 echo CURL-COOKIE-SET-FAIL
findstr /c:"session" /tmp/l15jar.txt
if errorlevel 1 echo CURL-JAR-MISSING-FAIL
findstr /c:"abc123" /tmp/l15jar.txt
if errorlevel 1 echo CURL-JAR-VALUE-FAIL
curl -s -b /tmp/l15jar.txt -o /tmp/l15show1.txt http://10.0.2.2:8080/show
if errorlevel 1 echo CURL-COOKIE-SEND-FAIL
findstr /c:"Cookie: session=abc123" /tmp/l15show1.txt
if errorlevel 1 echo CURL-COOKIE-HEADER-FAIL
curl -s -b "inline=yes" -o /tmp/l15show2.txt http://10.0.2.2:8080/show
findstr /c:"Cookie: inline=yes" /tmp/l15show2.txt
if errorlevel 1 echo CURL-COOKIE-INLINE-FAIL
echo === CURL EN-TETES ===
curl -s -H "X-Test: windclone" -H "User-Agent: WC-Curl/15" -o /tmp/l15hdr.txt http://10.0.2.2:8080/show
if errorlevel 1 echo CURL-HEADER-FAIL
findstr /c:"X-Test: windclone" /tmp/l15hdr.txt
if errorlevel 1 echo CURL-HEADER-VALUE-FAIL
findstr /c:"User-Agent: WC-Curl/15" /tmp/l15hdr.txt
if errorlevel 1 echo CURL-USERAGENT-FAIL
echo === CURL FORMULAIRE ===
curl -s -d user=alice -d role=admin -o /tmp/l15form.txt http://10.0.2.2:8080/form
if errorlevel 1 echo CURL-FORM-FAIL
findstr /c:"FORM:user=alice&role=admin" /tmp/l15form.txt
if errorlevel 1 echo CURL-FORM-BODY-FAIL
findstr /c:"CT:application/x-www-form-urlencoded" /tmp/l15form.txt
if errorlevel 1 echo CURL-FORM-CT-FAIL
echo === CURL CODES DE SORTIE ===
curl -s -o /tmp/l15miss.txt http://10.0.2.2:8080/status404
set RC404=%errorlevel%
echo RC404=%RC404%
if not "%RC404%"=="0" echo CURL-404-NOFAIL-WRONG
findstr /c:"not-found-body" /tmp/l15miss.txt
if errorlevel 1 echo CURL-404-BODY-FAIL
curl -s -f -o /tmp/l15fail.txt http://10.0.2.2:8080/status404
set RC404F=%errorlevel%
echo RC404F=%RC404F%
if not "%RC404F%"=="22" echo CURL-22-WRONG
curl -s -o /tmp/l15dns.txt http://nom-introuvable-lot15.invalid/
set RCDNS=%errorlevel%
echo RCDNS=%RCDNS%
if not "%RCDNS%"=="6" echo CURL-6-WRONG
curl -s -o /tmp/l15x.txt ftp://10.0.2.2/fichier
set RCPROTO=%errorlevel%
echo RCPROTO=%RCPROTO%
if not "%RCPROTO%"=="1" echo CURL-1-WRONG
curl -s -o /tmp/l15x.txt http://
set RCURL=%errorlevel%
echo RCURL=%RCURL%
if not "%RCURL%"=="3" echo CURL-3-WRONG
curl -s
set RCUSAGE=%errorlevel%
echo RCUSAGE=%RCUSAGE%
if not "%RCUSAGE%"=="2" echo CURL-2-WRONG
curl -s -o /tmp/l15ok.txt http://10.0.2.2:8080/ok
if errorlevel 1 echo CURL-OK-FAIL
findstr /c:"lot15-ok" /tmp/l15ok.txt
if errorlevel 1 echo CURL-OK-BODY-FAIL
echo LOT15B-TERMINE
