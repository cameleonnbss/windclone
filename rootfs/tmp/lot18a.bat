@echo off
echo === FOR COMBINE ===
md /tmp/l18
md /tmp/l18/sub
md /tmp/l18/other
echo ;entete> /tmp/l18/data.txt
echo alpha,10,rouge>> /tmp/l18/data.txt
echo beta,2,vert>> /tmp/l18/data.txt
echo gamma,30,bleu>> /tmp/l18/data.txt
echo un> /tmp/l18/sub/one.txt
echo deux> /tmp/l18/sub/two.txt
echo trois> /tmp/l18/other/three.txt
echo racine> /tmp/l18/top.txt
cd /tmp/l18
for /d %%d in (*) do echo DIR=%%d
cd /
for /r /tmp/l18 %%f in (*.txt) do echo REC=%%~nxf
for /f "usebackq delims=, tokens=1,3 skip=1 eol=;" %%a in ("/tmp/l18/data.txt") do echo ROW=%%a-%%b
for /f "usebackq tokens=1 delims==" %%x in (`echo CLE=VALEUR`) do echo BQ=%%x
for /f "skip=1 eol=; tokens=2 delims=," %%k in (/tmp/l18/data.txt) do echo NUM=%%k
for /l %%i in (1,1,3) do echo N=%%i
echo LOT18A-TERMINE
