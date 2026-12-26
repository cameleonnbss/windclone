@echo off
echo === Installation simulee de WindApp ===
mkdir /tmp/windapp
mkdir /tmp/windapp/bin
echo version=1.0> /tmp/windapp/version.txt
echo donnees-application> /tmp/windapp/bin/app.dat
copy /tmp/windapp/version.txt /tmp/windapp/version.bak
if exist /tmp/windapp/bin/app.dat echo FICHIER-COPIE-OK
type /tmp/windapp/version.txt
echo INSTALL-OK
