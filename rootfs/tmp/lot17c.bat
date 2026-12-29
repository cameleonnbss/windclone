@echo off
echo === MORE DEFILEMENT ARRIERE ===
md /tmp/l17c
for /l %%i in (1,1,40) do echo ligne-%%i>> /tmp/l17c/lines.txt
type /tmp/l17c/lines.txt | more
echo LOT17C-TERMINE
