@echo off
echo === FOR COMPLET ===
setlocal enabledelayedexpansion
set TOTAL=0
for /l %%i in (1,1,4) do set /a TOTAL=!TOTAL!+%%i
echo TOTAL=!TOTAL!
for %%x in (rouge vert bleu) do echo ITEM=%%x
mkdir /tmp/l7
mkdir /tmp/l7/d1
mkdir /tmp/l7/d1/sub
echo un> /tmp/l7/a.txt
echo deux> /tmp/l7/d1/x.txt
echo trois> /tmp/l7/d1/sub/y.txt
cd /tmp/l7
for %%f in (a.txt) do echo NX=%%~nxf DP=%%~dpf FS=%%~fsf
for /r /tmp/l7/d1 %%f in (*.txt) do echo REC=%%f
cd /
echo ;commentaire> /tmp/l7/f.txt
echo alpha:un,deux>> /tmp/l7/f.txt
echo beta:trois,quatre>> /tmp/l7/f.txt
for /f "eol=; tokens=2 delims=:" %%a in (/tmp/l7/f.txt) do echo EOL=%%a
for /f "skip=2 tokens=2 delims=:" %%a in (/tmp/l7/f.txt) do echo SKIP=%%a
for /f "usebackq delims=" %%a in (`echo USEBQ-OK`) do echo BQ=%%a
endlocal
echo LOT7-TERMINE
