@echo off
if defined PZ (
echo yes
)
if not defined NOPE (
echo notdef
)
if exist /tmp/none (
echo wrong
) else (
echo right
)
echo end
