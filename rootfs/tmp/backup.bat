@echo off
echo === Sauvegarde de WindApp ===
mkdir /tmp/backup
xcopy /tmp/windapp/version.txt /tmp/backup/version.txt
copy /tmp/windapp/bin/app.dat /tmp/backup/app.dat
if exist /tmp/backup/version.txt echo BACKUP-VERIF-OK
if exist /tmp/backup/app.dat echo BACKUP-DATA-OK
echo BACKUP-OK
