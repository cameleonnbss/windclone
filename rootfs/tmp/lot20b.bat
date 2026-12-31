@echo off
echo === LOT 20 STRUCTURES BATCH ===
md /tmp/l20b
echo alpha=un deux trois> /tmp/l20b/kv.txt
set V=1
echo === GOTO DANS UN BLOC ===
if "%V%"=="1" (
  echo BLOCK-BEFORE
  goto :afterblock
  echo BLOCK-AFTER-BAD
)
echo AFTER-OUTSIDE-BAD
:afterblock
echo GOTO-BLOCK-OK
echo === BLOCS IMBRIQUES ===
if "%V%"=="1" (
  echo OUTER-1
  if "%V%"=="1" (
    echo INNER-1
  ) else (
    echo INNER-ELSE-BAD
  )
) else (
  echo OUTER-ELSE-BAD
)
echo === SETLOCAL EXTENSIONS ET DELAI ===
setlocal EnableExtensions
setlocal EnableDelayedExpansion
set V=start
set COUNT=0
for /l %%i in (1,1,3) do (
  set /a COUNT=COUNT+1
  set V=iter-%%i
  echo DELAY=!V!-!COUNT!
)
echo AFTER-FOR-V=%V%
endlocal
echo AFTER-ENDLOCAL-V=%V%
endlocal
echo === CALL LABEL DANS BLOC ===
if "%V%"=="1" (
  call :double 21
)
echo === FOR /F TOKENS ETOILE ===
for /f "tokens=1,* delims==" %%a in (/tmp/l20b/kv.txt) do echo REST=%%a/%%b
for /f "tokens=*" %%a in (/tmp/l20b/kv.txt) do echo FULL=%%a
echo LOT20B-TERMINE
goto :eof

:double
set /a RES=%1*2
echo DOUBLE=%RES%
goto :eof
