@echo off
echo === Sous-programmes avec parametres ===
call :addition 12 30
echo RESULTAT=%RES%
call :salutation WindClone
call :addition 5 7
echo SOUS-PROGRAMMES-OK
goto :eof
:addition
set /a RES=%1+%2
echo ADDITION %1+%2=%RES%
goto :eof
:salutation
echo BONJOUR %1
goto :eof
