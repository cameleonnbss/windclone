@echo off
echo === LOT 22 FINDSTR, FOR /F, STDIN, SET /A CIBLE ===
md /tmp/l22
for /l %%i in (1,1,500) do echo LIGNE-%%i-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX>> /tmp/l22/big.txt
echo ENDLINE-LOT22>> /tmp/l22/big.txt
echo === FINDSTR FICHIER PLUS DE 4096 OCTETS ===
findstr /c:"ENDLINE-LOT22" /tmp/l22/big.txt
if errorlevel 1 echo FSTR-BIG-FAIL
findstr /n /c:"ENDLINE-LOT22" /tmp/l22/big.txt
if errorlevel 1 echo FSTR-N-FAIL
echo === FOR /F FICHIER PLUS DE 4096 OCTETS ===
set LAST=none
for /f "tokens=*" %%i in (/tmp/l22/big.txt) do set LAST=%%i
echo LAST=%LAST%
if not "%LAST%"=="ENDLINE-LOT22" echo FORF-BIG-FAIL
echo === FOR /F SKIP AU-DELA DE 4096 ===
set DEEP=none
for /f "skip=499 tokens=*" %%i in (/tmp/l22/big.txt) do set DEEP=%%i
echo DEEP=%DEEP%
if not "%DEEP%"=="ENDLINE-LOT22" echo FORF-SKIP-FAIL
echo === ENTREE REDIRIGEE PLUS DE 4096 OCTETS ===
sort < /tmp/l22/big.txt > /tmp/l22/sorted.txt
findstr /c:"ENDLINE-LOT22" /tmp/l22/sorted.txt
if errorlevel 1 echo STDIN-BIG-FAIL
echo === SET /A CIBLE DISTINCTE ===
set Y=10
set /a X = Y += 5
echo X1=%X% Y1=%Y%
if not "%X%"=="15" echo SETA-X1-FAIL
if not "%Y%"=="15" echo SETA-Y1-FAIL
set /a X = Y *= 2
echo X2=%X% Y2=%Y%
if not "%X%"=="30" echo SETA-X2-FAIL
if not "%Y%"=="30" echo SETA-Y2-FAIL
set /a X = Y <<= 1
echo X3=%X% Y3=%Y%
if not "%X%"=="60" echo SETA-X3-FAIL
if not "%Y%"=="60" echo SETA-Y3-FAIL
set /a X = Y + 1
echo X4=%X% Y4=%Y%
if not "%X%"=="61" echo SETA-X4-FAIL
if not "%Y%"=="60" echo SETA-Y4-FAIL
echo LOT22-TERMINE
