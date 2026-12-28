@echo off
echo === ASSOC FTYPE APRES REDEMARRAGE ===
assoc
assoc .a1
if errorlevel 1 echo ASSOC-PERSIST-1-FAIL
assoc .a40
if errorlevel 1 echo ASSOC-PERSIST-40-FAIL
ftype Type40
if errorlevel 1 echo FTYPE-PERSIST-40-FAIL
echo LOT14D2-TERMINE
