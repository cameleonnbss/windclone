@echo off
echo === LOT 21 SET /A COMPOSE ET TUBES ETENDUS ===
md /tmp/l21
set N=10
set /a N+=5
echo N1=%N%
set /a N-=3
echo N2=%N%
set /a N*=4
echo N3=%N%
set /a N/=5
echo N4=%N%
set /a N%%=4
echo N5=%N%
set N=12
set /a N&=10
echo N6=%N%
set /a N|=1
echo N7=%N%
set /a N^^=3
echo N8=%N%
set /a N<<=2
echo N9=%N%
set /a N>>=3
echo N10=%N%
set /a N+=0x10
echo N11=%N%
set /a Z+=7
echo Z=%Z%
set /a D=100
set /a D/=0
echo DERR=%errorlevel%
set /a SP=2
set /a SP *= 3
echo SP=%SP%
echo === DIX ETAGES ===
echo TENSTAGESOK | findstr TEN | findstr STAGES | findstr OK | findstr TEN | findstr STAGES | findstr OK | findstr TEN | findstr STAGES | findstr OK > /tmp/l21/ten.txt
if errorlevel 1 echo TEN-STAGE-FAIL
findstr /c:"TENSTAGESOK" /tmp/l21/ten.txt
if errorlevel 1 echo TEN-OUT-FAIL
echo === GROS TUBE PLUS DE 32 KO ===
for /l %%i in (1,1,500) do echo LIGNE-%%i-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX>> /tmp/l21/big.txt
echo ENDLINE-LOT21>> /tmp/l21/big.txt
type /tmp/l21/big.txt | findstr /c:"ENDLINE-LOT21" > /tmp/l21/pipeout.txt
if errorlevel 1 echo BIG-PIPE-FAIL
findstr /c:"ENDLINE-LOT21" /tmp/l21/pipeout.txt
if errorlevel 1 echo BIG-OUT-FAIL
echo LOT21-TERMINE
