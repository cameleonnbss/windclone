@echo off
set D=/tmp/lot2dir
mkdir %D%
cd %D%
echo alpha> a.txt
echo beta>> a.txt
copy a.txt b.txt
ren b.txt c.txt
move c.txt d.txt
type d.txt
dir
attrib +h d.txt
attrib -h d.txt
find beta /tmp/lot2dir/a.txt
sort /tmp/lot2dir/a.txt
more a.txt
fc /tmp/lot2dir/a.txt /tmp/lot2dir/d.txt
echo hi | findstr hi
mkdir sub
xcopy d.txt sub\d2.txt
start echo
title Lot2
ver
date
time
pushd sub
cd
popd
path C:\Windows;C:\WindClone\bin
path
del d.txt
del sub\d2.txt
rd sub
cls
echo LOT2-TERMINE
