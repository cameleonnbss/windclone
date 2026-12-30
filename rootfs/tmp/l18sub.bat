@echo off
set SUBRES=%1-%2
echo SUB-ARGS=%1,%2
echo SUB-CMDLINE=%cmdcmdline%
if "%1"=="un" exit /b 7
exit /b 3
