@echo off
echo === MORE PAGE REELLE ===
md /tmp/l16b
for /l %%i in (1,1,20) do echo ligne-%%i>> /tmp/l16b/lines.txt
type /tmp/l16b/lines.txt | more
echo LOT16B-TERMINE
