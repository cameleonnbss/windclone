@echo off
echo === ASSOC FTYPE APRES REBOOT ===
assoc .wind
ftype WindDoc
assoc .wind=
if errorlevel 1 echo ASSOC-DEL-ERROR
assoc .wind
if errorlevel 1 echo ASSOC-DEL-OK
ftype WindDoc=
assoc
ftype
echo LOT13B2-TERMINE
