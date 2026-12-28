@echo off
echo === SET /A 32 BITS SIGNES ===
set /a MAX=2147483647
echo MAX=%MAX%
set /a MIN=-2147483648
echo MIN=%MIN%
set /a SUM=MAX-7
echo SUM=%SUM%
set /a POW=1<<10
echo POW=%POW%
set /a Q=7/2
echo Q=%Q%
set /a SHIFT=MAX+1
if errorlevel 1 echo OVERFLOW-ADD-OK
set /a MUL=100000*100000
if errorlevel 1 echo OVERFLOW-MUL-OK
set /a DIV=10/0
if errorlevel 1 echo DIVZERO-OK
set /a NEGMIN=-MIN
if errorlevel 1 echo NEG-OVERFLOW-OK
set /a LIT=2147483648
if errorlevel 1 echo LITERAL-OVERFLOW-OK
echo SHIFT=%SHIFT% MUL=%MUL% DIV=%DIV% NEGMIN=%NEGMIN% LIT=%LIT%
echo === BORNES 32 BITS ===
set /a EDGE=-2147483648
echo EDGE=%EDGE%
echo LOT16C-TERMINE
