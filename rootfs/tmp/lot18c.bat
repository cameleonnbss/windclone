@echo off
echo === DIR TRI FILTRE ===
md /tmp/l18c
md /tmp/l18c/sub
echo x> /tmp/l18c/z_small.txt
timeout /t 2 /nobreak
echo xx> /tmp/l18c/a_big.txt
timeout /t 2 /nobreak
echo xxx> /tmp/l18c/m_mid.txt
echo cache> /tmp/l18c/hid.txt
attrib +h /tmp/l18c/hid.txt
dir /b /a:-d /o:n /tmp/l18c
dir /b /a:-d /o:s /tmp/l18c
dir /b /a:-d /o:d /tmp/l18c
dir /b /a:d /tmp/l18c
dir /b /a:-d /tmp/l18c
dir /b /a:h /tmp/l18c
echo === DEL S Q ===
md /tmp/l18c/del
echo x> /tmp/l18c/del/a.tmp
echo y> /tmp/l18c/del/b.tmp
echo keep> /tmp/l18c/del/c.txt
del /s /q /tmp/l18c/del/*.tmp
if exist /tmp/l18c/del/a.tmp echo DEL-A-FAIL
if exist /tmp/l18c/del/b.tmp echo DEL-B-FAIL
if not exist /tmp/l18c/del/c.txt echo DEL-KEEP-FAIL
echo === START WAIT ===
start /wait echo START-WAIT-OK
if errorlevel 1 echo START-WAIT-FAIL
start /wait exit 7
set SWRC=%errorlevel%
echo SWRC=%SWRC%
if not "%SWRC%"=="7" echo START-WAIT-RC-FAIL
echo === TASKLIST TASKKILL ===
tasklist
taskkill /im sleep /f
echo TKR=%errorlevel%
if not "%errorlevel%"=="0" echo TASKKILL-RC-FAIL
tasklist
echo === REG EXPORT IMPORT ===
reg add HKCU\Software\WCL18 /v Cle /d Valeur18 /t REG_SZ
reg query HKCU\Software\WCL18 /v Cle
reg export HKCU\Software\WCL18 /tmp/l18c/reg.txt
reg delete HKCU\Software\WCL18 /v Cle
reg import /tmp/l18c/reg.txt
reg query HKCU\Software\WCL18 /v Cle
echo === NET ===
net user
net user alice /add
net user alice
net localgroup Users alice /add
net localgroup Users
net user alice /delete
echo === SYSTEMINFO SC TASKS ===
systeminfo
sc query WindCloneFS
schtasks /create /tn Lot18Task /tr echo
schtasks /query /tn Lot18Task
schtasks /run /tn Lot18Task
schtasks /delete /tn Lot18Task
echo === CHOICE TIMEOUT ===
choice /c AB /t 1 /d B
set CHRC=%errorlevel%
echo CHRC=%CHRC%
if not "%CHRC%"=="2" echo CHOICE-TIMEOUT-FAIL
timeout /t 1 /nobreak
echo TIMEOUT-RC=%errorlevel%
echo === WHERE R ===
where /r /tmp/l18c a_big.txt
echo WHRC=%errorlevel%
if errorlevel 1 echo WHERE-R-FAIL
echo === COPIES ===
md /tmp/l18c/xsrc
md /tmp/l18c/xsrc/sub
echo un> /tmp/l18c/xsrc/a.txt
echo deux> /tmp/l18c/xsrc/sub/b.txt
echo cache> /tmp/l18c/xsrc/h.txt
attrib +h /tmp/l18c/xsrc/h.txt
xcopy /e /h /y /tmp/l18c/xsrc /tmp/l18c/xdst
if not exist /tmp/l18c/xdst/sub/b.txt echo XCOPY-E-FAIL
if not exist /tmp/l18c/xdst/h.txt echo XCOPY-H-FAIL
robocopy /mir /tmp/l18c/xsrc /tmp/l18c/xdst2
if not exist /tmp/l18c/xdst2/a.txt echo ROBOMIR-FAIL
echo === COMP FC B TREE ===
echo abc> /tmp/l18c/f1.txt
echo abd> /tmp/l18c/f2.txt
comp /tmp/l18c/f1.txt /tmp/l18c/f1.txt
if errorlevel 1 echo COMP-SAME-FAIL
comp /tmp/l18c/f1.txt /tmp/l18c/f2.txt
if not errorlevel 1 echo COMP-DIFF-FAIL
fc /b /tmp/l18c/f1.txt /tmp/l18c/f1.txt
if errorlevel 1 echo FCB-SAME-FAIL
fc /b /tmp/l18c/f1.txt /tmp/l18c/f2.txt
if not errorlevel 1 echo FCB-DIFF-FAIL
tree /f /tmp/l18c/xsrc
echo LOT18C-TERMINE
