@echo off
echo === FINDSTR /R COMPLET ===
md /tmp/l16a
echo cat> /tmp/l16a/animals.txt
echo dog>> /tmp/l16a/animals.txt
echo bird>> /tmp/l16a/animals.txt
echo catfish>> /tmp/l16a/animals.txt
echo "cat|dog"> /tmp/l16a/lit.txt
echo === ALTERNATION ===
findstr /r "cat|dog" /tmp/l16a/animals.txt
if errorlevel 1 echo ALT-FAIL
echo === GROUPES ===
findstr /r "^^(cat|dog)$" /tmp/l16a/animals.txt
if errorlevel 1 echo GROUP-FAIL
echo === CLASSES ===
findstr /r "^^[a-c]at" /tmp/l16a/animals.txt
if errorlevel 1 echo CLASS-FAIL
findstr /r "^^[^^a-c]" /tmp/l16a/animals.txt
if errorlevel 1 echo NEGCLASS-FAIL
echo === /C: LITTERAL ===
findstr /r /c:"cat|dog" /tmp/l16a/lit.txt
if errorlevel 1 echo LIT-FAIL
echo === PLUSIEURS MOTIFS ===
findstr /r "bird" "fish" /tmp/l16a/animals.txt
if errorlevel 1 echo MULTI-FAIL
echo === /V ===
findstr /v /c:"cat" /tmp/l16a/animals.txt
if errorlevel 1 echo INVERT-FAIL
echo === /S RECURSIF ===
md /tmp/l16a/sub
echo needle> /tmp/l16a/sub/deep.txt
findstr /s /c:"needle" /tmp/l16a
if errorlevel 1 echo RECURSE-FAIL
echo === PIPE AVEC ALTERNATION ===
type /tmp/l16a/animals.txt | findstr /r "bird|dog"
if errorlevel 1 echo PIPE-REGEX-FAIL
echo LOT16A-TERMINE
