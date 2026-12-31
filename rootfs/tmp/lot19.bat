@echo off
echo === LOT 19 BATCH BOUT EN BOUT ===
md /tmp/l19
md /tmp/l19/sub
md /tmp/l19/dsort
md /tmp/l19/tr
md /tmp/l19/tr/sub
echo === FOR BLOC LONG ET PARENTHESES IMBRIQUEES ===
set COUNT=0
for %%i in (a b c) do (
  echo PAD-001-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
  echo PAD-002-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
  echo PAD-003-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
  echo PAD-004-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
  echo ITEM-%%i
  if exist /tmp/l19 (
    echo NESTED-%%i
  )
  set /a COUNT=COUNT+1
)
echo COUNT=%COUNT%
if not "%COUNT%"=="3" echo FOR-COUNT-FAIL
echo === DIR TRI DATE SECONDE ===
echo z> /tmp/l19/dsort/z.txt
echo m> /tmp/l19/dsort/m.txt
echo a> /tmp/l19/dsort/a.txt
dir /b /a:-d /o:d /tmp/l19/dsort
echo === TREE F CACHES ET SYSTEME ===
echo visible> /tmp/l19/tr/normal.txt
echo cache> /tmp/l19/tr/secret.txt
attrib +h /tmp/l19/tr/secret.txt
echo systeme> /tmp/l19/tr/driver.sys
attrib +s /tmp/l19/tr/driver.sys
echo dedans> /tmp/l19/tr/sub/nested.txt
tree /f /tmp/l19/tr
echo === SCHTASKS TR COMMANDE COMPLETE ===
schtasks /create /tn Lot19Cmd /tr echo hello world args
schtasks /query /tn Lot19Cmd
schtasks /run /tn Lot19Cmd
schtasks /query /tn Lot19Cmd
schtasks /delete /tn Lot19Cmd
echo === PUSHD POPD LECTEUR ET MODIFICATEURS ===
cd /tmp/l19
call :mods hello.txt
pushd C:\tmp\l19\sub
cd
popd
echo POPDONE
echo === DYNAMIQUES VOL VERIFY PAUSE ===
echo RANDOM1=%RANDOM%
echo RANDOM2=%RANDOM%
echo DATE=%date%
echo TIME=%time%
vol
verify
verify on
verify
verify off
pause
echo AFTER-PAUSE
echo LOT19-TERMINE
goto :eof

:mods
echo MODF=%~f1
echo MODDP0=%~dp0
echo MODNX0=%~nx0
goto :eof
