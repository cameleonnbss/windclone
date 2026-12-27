@echo off
net user
net localgroup Administrators
schtasks /run /tn Tache12
schtasks /query /tn Tache12
schtasks /delete /tn Tache12
net localgroup Administrators alice /delete
net user alice /delete
echo LOT12B-TERMINE
