@echo off
echo caller
call :sub one two
echo after
call sub first
echo done
goto :eof
:sub
echo got %1
echo sub %2
goto :eof
