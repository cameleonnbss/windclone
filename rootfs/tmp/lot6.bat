@echo off
reg add HKLM\Software\WindClone /v Persist /d oui
schtasks /create /tn Tache6 /tr echo
sc query AudioSrv
sc query WindCloneFS
sc query WindMgr
sc query Dhcp
tasklist
echo LOT6-TERMINE
