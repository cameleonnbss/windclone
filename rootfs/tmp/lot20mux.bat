@echo off
echo === LOT 20 HTTP/2 MULTIPLEXE OPTIONS ===
md /tmp/l20
echo payload-upload-0123456789> /tmp/l20/up.txt
echo === POST MULTIPLEXE -d ===
curl -s -k --http2 -d "a=1&b=2" -o /tmp/l20/p1.txt https://10.0.2.2:8443/post1 -o /tmp/l20/p2.txt https://10.0.2.2:8443/post2
set PRC=%errorlevel%
echo PRC=%PRC%
if not "%PRC%"=="0" echo MUX-POST-RC-FAIL
findstr /c:"body-http2-lot19-A" /tmp/l20/p1.txt
if errorlevel 1 echo MUX-POST-A-FAIL
findstr /c:"body-http2-lot19-B" /tmp/l20/p2.txt
if errorlevel 1 echo MUX-POST-B-FAIL
echo === PUT MULTIPLEXE -T ===
curl -s -k --http2 -T /tmp/l20/up.txt -o /tmp/l20/u1.txt https://10.0.2.2:8443/put1 -o /tmp/l20/u2.txt https://10.0.2.2:8443/put2
set URC=%errorlevel%
echo URC=%URC%
if not "%URC%"=="0" echo MUX-PUT-RC-FAIL
findstr /c:"body-http2-lot19-A" /tmp/l20/u1.txt
if errorlevel 1 echo MUX-PUT-A-FAIL
echo === HEAD MULTIPLEXE -I ===
curl -s -k --http2 -I -o /tmp/l20/h1.txt https://10.0.2.2:8443/head1 -o /tmp/l20/h2.txt https://10.0.2.2:8443/head2
set HRC=%errorlevel%
echo HRC=%HRC%
if not "%HRC%"=="0" echo MUX-HEAD-RC-FAIL
echo === REPRISE MULTIPLEXEE -C 4 ===
curl -s -k --http2 -C 4 -o /tmp/l20/r1.txt https://10.0.2.2:8443/res1 -o /tmp/l20/r2.txt https://10.0.2.2:8443/res2
set RRC=%errorlevel%
echo RRC=%RRC%
if not "%RRC%"=="0" echo MUX-RESUME-RC-FAIL
findstr /c:"body-http2-lot19-A" /tmp/l20/r1.txt
if errorlevel 1 echo MUX-RESUME-A-FAIL
echo === PROXY CONNECT MULTIPLEXE ===
curl -s -k --http2 --proxy http://10.0.2.2:8888 -o /tmp/l20/x1.txt https://10.0.2.2:8443/prox1 -o /tmp/l20/x2.txt https://10.0.2.2:8443/prox2
set XRC=%errorlevel%
echo XRC=%XRC%
if not "%XRC%"=="0" echo MUX-PROXY-RC-FAIL
findstr /c:"body-http2-lot19-B" /tmp/l20/x2.txt
if errorlevel 1 echo MUX-PROXY-B-FAIL
echo LOT20MUX-TERMINE
