@echo off
:menu
echo === Menu WindClone ===
echo 1. Installer WindApp
echo 2. Sauvegarder WindApp
echo 3. Tester les sous-programmes
echo q. Quitter
set /p CHOIX=Votre choix :
if "%CHOIX%"=="1" call install
if "%CHOIX%"=="2" call backup
if "%CHOIX%"=="3" call subparams
if "%CHOIX%"=="q" echo MENU-TERMINE
if "%CHOIX%"=="q" exit /b 0
if not "%CHOIX%"=="1" if not "%CHOIX%"=="2" if not "%CHOIX%"=="3" if not "%CHOIX%"=="q" echo CHOIX INCONNU
goto menu
