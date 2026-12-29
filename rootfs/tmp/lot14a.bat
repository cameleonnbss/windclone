@echo off
echo === PING DNS ET OPTIONS ===
ping -n 1 -w 1500 10.0.2.2
if errorlevel 1 echo PING-GW-WRONG
ping -n 2 -l 48 -w 500 localhost
if errorlevel 1 echo PING-LOCAL-WRONG
ping -n 1 -w 4000 example.com
ping -n 1 -w 1000 nom-introuvable-wc.invalid
if not errorlevel 1 echo PING-BAD-DNS-WRONG
ping -6 -n 2 ::1
if errorlevel 1 echo PING-IPV6-WRONG
echo LOT14A-TERMINE
