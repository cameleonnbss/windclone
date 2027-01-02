@echo off
echo === LOT 23 FC /B EN FLUX, FINDSTR ET FOR /F PLUS DE 4 MIO ===
md /tmp/l23
echo === FINDSTR FICHIER PLUS DE 4 MIO ===
findstr /c:"ENDLINE-LOT23" /tmp/lot23big.txt
if errorlevel 1 echo FSTR-16M-FAIL
findstr /n /c:"ENDLINE-LOT23" /tmp/lot23big.txt
if errorlevel 1 echo FSTR-16MN-FAIL
echo === FOR /F FICHIER PLUS DE 4 MIO ===
set LAST=none
for /f "skip=5999 tokens=*" %%i in (/tmp/lot23big.txt) do set LAST=%%i
echo LAST=%LAST%
if not "%LAST%"=="ENDLINE-LOT23" echo FORF-16M-FAIL
echo === FC /B FICHIERS PLUS DE 4095 OCTETS ===
fc /b /tmp/lot23big.txt /tmp/lot23big.txt
if errorlevel 1 echo FC-BIG-SAME-FAIL
fc /b /tmp/lot23bodybig.txt /tmp/lot23big.txt
if not errorlevel 1 echo FC-BIG-DIFF-FAIL
echo LOT23-TERMINE
