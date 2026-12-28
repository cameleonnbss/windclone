@echo off
echo === CURL REDIRECT ===
curl -s -L -o /tmp/l14redir.txt http://10.0.2.2:8080/redirect
if errorlevel 1 echo CURL-REDIR-FAIL
findstr /c:"final-redirect-ok" /tmp/l14redir.txt
if errorlevel 1 echo CURL-REDIR-BODY-FAIL
echo === CURL RESUME ===
curl -s -o /tmp/l14resume.txt http://10.0.2.2:8080/partial.txt
curl -s -C - -o /tmp/l14resume.txt http://10.0.2.2:8080/resume.txt
if errorlevel 1 echo CURL-RESUME-FAIL
findstr /c:"0123456789-resume-ok" /tmp/l14resume.txt
if errorlevel 1 echo CURL-RESUME-BODY-FAIL
echo === CURL VERBES ===
curl -s -X POST -d postdata=42 -o /tmp/l14post.txt http://10.0.2.2:8080/post
findstr /c:"POST:postdata=42" /tmp/l14post.txt
if errorlevel 1 echo CURL-POST-FAIL
curl -s -I http://10.0.2.2:8080/head
curl -s -X PUT -d putdata=7 -o /tmp/l14put.txt http://10.0.2.2:8080/put
findstr /c:"PUT:putdata=7" /tmp/l14put.txt
if errorlevel 1 echo CURL-PUT-FAIL
echo CURL-LOCAL-OK
echo === CURL HTTPS REEL ===
curl -s -o /tmp/l14https.txt https://example.com/
if errorlevel 1 echo CURL-HTTPS-FAIL
findstr /c:"Example Domain" /tmp/l14https.txt
if errorlevel 1 echo CURL-HTTPS-BODY-FAIL
echo LOT14B-TERMINE
