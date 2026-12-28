@echo off
echo === ASSOC FTYPE SANS PLAFOND ===
assoc .a1=Type1
assoc .a2=Type2
assoc .a3=Type3
assoc .a4=Type4
assoc .a5=Type5
assoc .a6=Type6
assoc .a7=Type7
assoc .a8=Type8
assoc .a9=Type9
assoc .a10=Type10
assoc .a11=Type11
assoc .a12=Type12
assoc .a13=Type13
assoc .a14=Type14
assoc .a15=Type15
assoc .a16=Type16
assoc .a17=Type17
assoc .a18=Type18
assoc .a19=Type19
assoc .a20=Type20
assoc .a21=Type21
assoc .a22=Type22
assoc .a23=Type23
assoc .a24=Type24
assoc .a25=Type25
assoc .a26=Type26
assoc .a27=Type27
assoc .a28=Type28
assoc .a29=Type29
assoc .a30=Type30
assoc .a31=Type31
assoc .a32=Type32
assoc .a33=Type33
assoc .a34=Type34
assoc .a35=Type35
assoc .a36=Type36
assoc .a37=Type37
assoc .a38=Type38
assoc .a39=Type39
assoc .a40=Type40
assoc
ftype Type1=note ^%1
ftype Type40=note ^%1
ftype Type1
if errorlevel 1 echo FTYPE-VALID-FAIL
ftype TypeBad=programme_absent_xyz.exe ^%1
if not errorlevel 1 echo FTYPE-INVALID-WRONG
assoc badkey=Type1
if not errorlevel 1 echo ASSOC-INVALID-WRONG
assoc .a40
if errorlevel 1 echo ASSOC-40-FAIL
ftype Type40
if errorlevel 1 echo FTYPE-40-FAIL
echo LOT14D-TERMINE
