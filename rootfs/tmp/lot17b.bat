@echo off
echo === SET /A 64 BITS ===
set /a BIG=4294967296+1
echo BIG=%BIG%
set /a SH=1<<40
echo SH=%SH%
set /a MAX64=9223372036854775807
echo MAX64=%MAX64%
set /a MIN64=-9223372036854775808
echo MIN64=%MIN64%
set /a MUL64=1000000000*1000000000
echo MUL64=%MUL64%
set /a DIV=1000000000000/3
echo DIV=%DIV%
echo === SET /A OCTAL ET HEXA ===
set /a OCT=010
echo OCT=%OCT%
set /a OCT2=0777
echo OCT2=%OCT2%
set /a NEGOCT=-010
echo NEGOCT=%NEGOCT%
set /a HEX=0xFFFFFFFF
echo HEX=%HEX%
set /a HEX64=0x7FFFFFFFFFFFFFFF
echo HEX64=%HEX64%
echo === SET /A ERREURS ===
set /a BAD=09
if errorlevel 1 echo BADOCT-OK
set /a OVF=MAX64+1
if errorlevel 1 echo OVF64-OK
set /a NEGOVF=-MIN64
if errorlevel 1 echo NEGOVF-OK
set /a LIT=9223372036854775808
if errorlevel 1 echo LIT64-OK
set /a DIVZ=5/0
if errorlevel 1 echo DIVZ-OK
echo OVF=%OVF% NEGOVF=%NEGOVF% BAD=%BAD%
echo LOT17B-TERMINE
