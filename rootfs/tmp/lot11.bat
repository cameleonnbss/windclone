@echo off
reg add HKLM\Software\WCLot11 /v T1 /d bonjour /t REG_SZ
reg add HKLM\Software\WCLot11 /v T2 /d "C:\outils" /t REG_EXPAND_SZ
reg add HKLM\Software\WCLot11 /v T3 /d 0xff /t REG_DWORD
reg query HKLM\Software\WCLot11 /v T1
reg query HKLM\Software\WCLot11 /v T2
reg query HKLM\Software\WCLot11 /v T3
reg add HKCU\Software\WCLot11 /v U1 /d utilisateur /t REG_SZ
reg add HKCU\Software\WCLot11 /v U2 /d 16 /t REG_DWORD
reg query HKCU\Software\WCLot11 /v U2
reg export HKCU\Software\WCLot11 /tmp/hkcu11.reg
reg delete HKCU\Software\WCLot11 /v U1
reg import /tmp/hkcu11.reg
reg query HKCU\Software\WCLot11 /v U1
reg query HKLM\Software\WCLot11 /v U1
setx WCL11 user-val
setx /m WCSYS11 sys-val
echo U=%WCL11% S=%WCSYS11%
echo LOT11-TERMINE
