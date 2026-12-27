@echo off
reg query HKLM\Software\WindClone /v Persist
schtasks /query /tn Tache6
schtasks /delete /tn Tache6
reg delete HKLM\Software\WindClone /v Persist
echo LOT6B-TERMINE
