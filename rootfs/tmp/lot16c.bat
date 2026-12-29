@echo off
echo === SET /A 64 BITS SIGNES ===
set /a MAX=9223372036854775807
echo MAX=%MAX%
set /a MIN=-9223372036854775808
echo MIN=%MIN%
set /a SUM=MAX-7
echo SUM=%SUM%
set /a POW=1<<40
echo POW=%POW%
set /a Q=7/2
echo Q=%Q%
set /a OCT=010
echo OCT=%OCT%
set /a HEX=0xFFFFFFFF
echo HEX=%HEX%
set /a BAD=09
if errorlevel 1 echo BADOCT-OK
set /a OVER=MAX+1
if errorlevel 1 echo OVERFLOW-ADD-OK
set /a MUL=1000000000*1000000000
echo MUL=%MUL%
set /a DIV=10/0
if errorlevel 1 echo DIVZERO-OK
set /a NEG=-MIN
if errorlevel 1 echo NEG-OVERFLOW-OK
set /a LIT=9223372036854775808
if errorlevel 1 echo LITERAL-OVERFLOW-OK
echo OVER=%OVER% DIV=%DIV% NEG=%NEG% LIT=%LIT%
echo LOT16C-TERMINE
