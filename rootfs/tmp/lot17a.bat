@echo off
echo === FINDSTR CLASSES POSIX ===
md /tmp/l17a
echo abc123> /tmp/l17a/t.txt
echo Hello>> /tmp/l17a/t.txt
echo 42>> /tmp/l17a/t.txt
echo x_y>> /tmp/l17a/t.txt
echo aaaa>> /tmp/l17a/t.txt
echo tab9>> /tmp/l17a/t.txt
echo a{4}>> /tmp/l17a/t.txt
findstr /r "^^[[:alpha:]]*$" /tmp/l17a/t.txt
if errorlevel 1 echo POSIX-ALPHA-FAIL
findstr /r "^^[[:digit:]][[:digit:]]*$" /tmp/l17a/t.txt
if errorlevel 1 echo POSIX-DIGIT-FAIL
findstr /r "^^[[:alnum:]]*$" /tmp/l17a/t.txt
if errorlevel 1 echo POSIX-ALNUM-FAIL
findstr /r "^^[[:punct:]]{4}$" /tmp/l17a/t.txt
if not errorlevel 1 echo POSIX-PUNCT-FAIL
echo === FINDSTR QUANTIFICATEURS ===
findstr /r "^^a{4}$" /tmp/l17a/t.txt
if errorlevel 1 echo QEXACT-FAIL
findstr /r "^^a{3,5}$" /tmp/l17a/t.txt
if errorlevel 1 echo QRANGE-FAIL
findstr /r "^^z{1,2}$" /tmp/l17a/t.txt
if not errorlevel 1 echo QNOMATCH-FAIL
echo === FINDSTR /C: ET /V ===
findstr /r /c:"a{4}" /tmp/l17a/t.txt
if errorlevel 1 echo C-LITERAL-FAIL
findstr /v /c:"Hello" /tmp/l17a/t.txt
if errorlevel 1 echo V-INVERT-FAIL
echo === FINDSTR 65 MOTIFS ===
findstr /r a b c d e f g h i j k l m n o p q r s t u v w x y z 0 1 2 3 4 5 6 7 8 9 a1 a2 a3 a4 a5 a6 a7 a8 a9 a10 a11 a12 a13 a14 a15 a16 a17 a18 a19 a20 a21 a22 a23 a24 a25 a26 a27 a28 Hello /tmp/l17a/t.txt
if errorlevel 1 echo P65-FAIL
echo LOT17A-TERMINE
