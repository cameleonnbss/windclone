@echo off
tasklist
reg add HKLM\Software\WindClone /v Version /d 0.1.579
reg query HKLM\Software\WindClone /v Version
reg delete HKLM\Software\WindClone /v Version
sc query AudioSrv
schtasks /create /tn Backup /tr echo
schtasks /query
schtasks /delete /tn Backup
net user
ping 127.0.0.1
ping example.com
ipconfig
chkdsk
taskkill /pid 999999
echo LOT3-TERMINE
