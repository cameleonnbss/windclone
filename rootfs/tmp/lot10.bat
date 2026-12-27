@echo off
md /tmp/l10
md /tmp/l10/src
md /tmp/l10/src/sub
md /tmp/l10/dir1
echo a> /tmp/l10/src/a.txt
echo log> /tmp/l10/src/b.log
echo c> /tmp/l10/src/sub/c.txt
attrib +a /tmp/l10/src/a.txt
attrib /tmp/l10/src/a.txt
attrib -a /tmp/l10/src/a.txt
attrib /tmp/l10/src/a.txt
attrib /s +a /tmp/l10/src
attrib /tmp/l10/src/sub/c.txt
attrib /d +h +r /tmp/l10/dir1
attrib /tmp/l10/dir1
xcopy /s /e /y /tmp/l10/src /tmp/l10/x1
if exist /tmp/l10/x1/sub/c.txt echo XCOPY-E-OK
echo extra> /tmp/l10/x1/extra.txt
robocopy /mir /tmp/l10/src /tmp/l10/x1
if not exist /tmp/l10/x1/extra.txt echo ROBOCOPY-MIR-OK
robocopy /e /d:2999-01-01 /tmp/l10/src /tmp/l10/x2
if exist /tmp/l10/x2/a.txt echo DATE-WRONG
robocopy /e /d:1970-01-01 /tmp/l10/src /tmp/l10/x3
if exist /tmp/l10/x3/a.txt echo DATE-OK
echo alpha> /tmp/l10/words.txt
echo beta>> /tmp/l10/words.txt
echo gamma>> /tmp/l10/words.txt
findstr /r "^al.*a$" /tmp/l10/words.txt && echo REGEX-OK
findstr /r "^b.ta$" /tmp/l10/words.txt && echo REGEX-DOT-OK
findstr /i /n /v beta /tmp/l10/words.txt
type /tmp/l10/words.txt /tmp/l10/src/a.txt
tree /f /tmp/l10/src
echo LOT10-TERMINE
