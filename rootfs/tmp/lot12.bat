@echo off
ipconfig
ping 127.0.0.1
ping example.com
net user alice mdp123 /add
net user bobby mdp456 /add
net user
net user alice
net localgroup Administrators alice /add
net localgroup Administrators
net localgroup Users
schtasks /create /tn Tache12 /tr ipconfig
schtasks /run /tn Tache12
schtasks /query /tn Tache12
net user bobby /delete
net user
echo LOT12-TERMINE
