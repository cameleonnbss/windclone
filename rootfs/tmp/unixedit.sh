#!/bin/sh
# WindClone editor check (0.1.923): validates the files left by the fixed
# unixedit guest keystroke sequence: three typed lines saved with Ctrl+O and
# compared byte-for-byte with cat/cmp, a quit without saving that keeps the
# original bytes, and a clear refusal when opening a directory.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixedit: $name ok"
        ok=$((ok + 1))
    else
        echo "unixedit: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
cmp -s /tmp/wc_unixedit_file /tmp/wc_unixedit_want
check saved_file_bytes "$?" 0
cmp -s /tmp/wc_unixedit_got /tmp/wc_unixedit_want
check cat_output_bytes "$?" 0
if [ -r /tmp/wc_unixedit_keep_got ]; then
    read keep < /tmp/wc_unixedit_keep_got
else
    keep="<missing>"
fi
check discard_keeps_original "$keep" keep
check dir_refused_message \
    "$(grep -F -c 'Is a directory' /tmp/wc_unixedit_direrr 2>/dev/null)" 1
if [ -r /tmp/wc_unixedit_dirrc ]; then
    read drc < /tmp/wc_unixedit_dirrc
else
    drc="<missing>"
fi
check dir_refused_status "$drc" 1
check hist_edit \
    "$(grep -F -c 'edit /tmp/wc_unixedit_file' /tmp/wc_unixedit_hist 2>/dev/null)" 1
check hist_cat \
    "$(grep -F -c 'cat /tmp/wc_unixedit_file' /tmp/wc_unixedit_hist 2>/dev/null)" 1

if [ "$bad" = 0 ]; then
    echo "unixedit: ALL OK ($ok checks)"
else
    echo "unixedit: $bad FAILURES"
    exit 1
fi
