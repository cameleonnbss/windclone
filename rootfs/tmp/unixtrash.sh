#!/bin/sh
# WindClone trash check (0.1.924): validates the files left by the fixed
# unixtrash guest sequence: rm moved a file and a directory to /Corbeille,
# the originals disappeared, trash list showed both, restore put them back
# byte-for-byte (including the directory tree), trash empty asked for and
# accepted confirmation, cleaned an empty bin without error, and a missing
# item number was refused cleanly.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixtrash: $name ok"
        ok=$((ok + 1))
    else
        echo "unixtrash: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
cmp -s /tmp/wc_unixtrash_file /tmp/wc_unixtrash_want_file
check restored_file_bytes "$?" 0
cmp -s /tmp/wc_unixtrash_tree/root.txt /tmp/wc_unixtrash_want_root
check restored_tree_root_bytes "$?" 0
cmp -s /tmp/wc_unixtrash_tree/sub/deep.bin /tmp/wc_unixtrash_want_sub
check restored_tree_sub_bytes "$?" 0
if [ -r /tmp/wc_unixtrash_file_gone ]; then
    read fg < /tmp/wc_unixtrash_file_gone
else
    fg="?"
fi
if [ -r /tmp/wc_unixtrash_tree_gone ]; then
    read tg < /tmp/wc_unixtrash_tree_gone
else
    tg="?"
fi
check file_left_original "$fg" 1
check tree_left_original "$tg" 1
check list_file_path \
    "$(grep -F -c '/tmp/wc_unixtrash_file' /tmp/wc_unixtrash_list 2>/dev/null)" 1
check list_tree_path \
    "$(grep -F -c '/tmp/wc_unixtrash_tree' /tmp/wc_unixtrash_list 2>/dev/null)" 1
check list_rc "$(cat /tmp/wc_unixtrash_list_rc 2>/dev/null)" 0
check binlist_file \
    "$(grep -F -c 'wc_unixtrash_file' /tmp/wc_unixtrash_binlist 2>/dev/null)" 1
check binlist_tree \
    "$(grep -F -c 'wc_unixtrash_tree' /tmp/wc_unixtrash_binlist 2>/dev/null)" 1
check restore_tree_rc "$(cat /tmp/wc_unixtrash_restore_tree_rc 2>/dev/null)" 0
check restore_file_rc "$(cat /tmp/wc_unixtrash_restore_file_rc 2>/dev/null)" 0
check list_after_restore_empty \
    "$(grep -F -c '/tmp/wc_unixtrash' /tmp/wc_unixtrash_list_after 2>/dev/null)" 0
check empty_confirm_rc "$(cat /tmp/wc_unixtrash_empty_rc 2>/dev/null)" 0
check empty_confirm_message \
    "$(grep -F -c 'Trash emptied' /tmp/wc_unixtrash_empty 2>/dev/null)" 1
check empty_second_rc "$(cat /tmp/wc_unixtrash_empty2_rc 2>/dev/null)" 0
check empty_second_message \
    "$(grep -F -c 'Trash is empty' /tmp/wc_unixtrash_empty2 2>/dev/null)" 1
check list_empty \
    "$(grep -F -c 'wc_unixtrash' /tmp/wc_unixtrash_list_empty 2>/dev/null)" 0
if [ -r /tmp/wc_unixtrash_throw_gone ]; then
    read th < /tmp/wc_unixtrash_throw_gone
else
    th="?"
fi
check throw_gone_from_original "$th" 1
check binlist_empty \
    "$(grep -F -c 'wc_unixtrash' /tmp/wc_unixtrash_binlist_empty 2>/dev/null)" 0
check missing_item_rc "$(cat /tmp/wc_unixtrash_bad_rc 2>/dev/null)" 1
check missing_item_message \
    "$(grep -F -c 'not found' /tmp/wc_unixtrash_bad 2>/dev/null)" 1

if [ "$bad" = 0 ]; then
    echo "unixtrash: ALL OK ($ok checks)"
else
    echo "unixtrash: $bad FAILURES"
    exit 1
fi
