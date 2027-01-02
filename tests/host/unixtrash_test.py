#!/usr/bin/env python3
"""Host replay of the guest unixtrash scenario without QEMU (0.1.924).

Drives the real rm and trash host binaries against a private root through
WC_HOST_ROOT, so /Corbeille and /work live inside a temporary directory.
Checks the shared /Corbeille layout, original path/time/size, file and
directory restore, missing parent recreation, homonym suffix, empty bin,
clean refusal for a missing item, and confirmation on trash empty.

Run: python3 tests/host/unixtrash_test.py build/rm_host_bin build/trash_host_bin
SPDX-License-Identifier: MIT
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = tempfile.mkdtemp(prefix="wc_unixtrash_")
RM = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/rm_host_bin")
TRASH = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "build/trash_host_bin")
ENV = dict(os.environ)
ENV["WC_HOST_ROOT"] = ROOT
ENV.pop("WC_TRASH_DIR", None)
PASS = 0
FAIL = 0


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print("ok   " + name)
    else:
        FAIL += 1
        print("FAIL " + name + (" :: " + detail if detail else ""))


def hpath(guest):
    return ROOT + guest


def write(guest, data):
    p = hpath(guest)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data)


def read(guest):
    with open(hpath(guest), "rb") as f:
        return f.read()


def run(binary, *args, stdin=None):
    r = subprocess.run([binary] + list(args), input=stdin, env=ENV,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.returncode, r.stdout.decode("latin1"), r.stderr.decode("latin1")


def trash_items(path="/Corbeille"):
    p = hpath(path)
    if not os.path.isdir(p):
        return []
    return sorted(x for x in os.listdir(p)
                  if x != ".wc-trash-meta" and not x.endswith(".orig"))


def item_number(listing, orig):
    for line in listing.splitlines():
        m = re.match(r"^(\d+)\s+.*\s+(\S+)\s+(\S+)$", line)
        if line.rstrip().endswith("  " + orig):
            return int(line.split()[0])
    return None


try:
    os.makedirs(hpath("/work"), exist_ok=True)

    # 1. rm moves a file to /Corbeille, keeping path, time and size.
    payload = b"hello trash\n"
    write("/work/note.txt", payload)
    os.utime(hpath("/work/note.txt"), (1234567890, 1234567890))
    rc, out, err = run(RM, "/work/note.txt")
    check("rm_exit", rc == 0, "rc=%d err=%s" % (rc, err))
    check("rm_original_gone", not os.path.exists(hpath("/work/note.txt")))
    check("rm_in_trash_bytes", read("/Corbeille/note.txt") == payload)
    check("rm_orig_sidecar", read("/Corbeille/note.txt.orig") == b"/work/note.txt")
    check("rm_meta_exists", os.path.exists(hpath("/Corbeille/.wc-trash-meta/note.txt.meta")))
    meta = read("/Corbeille/.wc-trash-meta/note.txt.meta").decode("latin1")
    check("meta_has_path", "path=/work/note.txt\n" in meta, meta)
    check("meta_has_mtime", "mtime=1234567890\n" in meta, meta)
    check("meta_has_size", "size=%d\n" % len(payload) in meta, meta)
    check("meta_has_dir0", "dir=0\n" in meta, meta)

    rc, out, err = run(TRASH, "list")
    check("list_exit", rc == 0, err)
    check("list_date_size_path",
          bool(re.search(r"^1\s+2009-02-13 23:31\s+12\s+/work/note\.txt$", out, re.M)),
          out)
    check("list_hides_sidecars",
          ".orig" not in out and ".wc-trash-meta" not in out, out)

    # restore the file, byte-for-byte and with its time
    rc, out, err = run(TRASH, "restore", "1")
    check("restore_file_exit", rc == 0, err)
    check("restore_file_bytes", read("/work/note.txt") == payload)
    st = os.stat(hpath("/work/note.txt"))
    check("restore_file_mtime", int(st.st_mtime) == 1234567890, str(st.st_mtime))
    check("restore_file_bin_clean", trash_items() == [], str(trash_items()))
    check("restore_file_sidecar_gone", not os.path.exists(hpath("/Corbeille/note.txt.orig")))
    check("restore_file_meta_gone", not os.path.exists(hpath("/Corbeille/.wc-trash-meta/note.txt.meta")))

    # 2. Homonym recreated between rm and restore: do not overwrite it.
    write("/work/dup.txt", b"old copy")
    rc, out, err = run(RM, "/work/dup.txt")
    check("dup_trashed", rc == 0, err)
    write("/work/dup.txt", b"new copy")
    rc, out, err = run(TRASH, "list")
    n = item_number(out, "/work/dup.txt")
    check("dup_listed", n is not None, out)
    rc, out, err = run(TRASH, "restore", str(n))
    check("dup_restore_exit", rc == 0, err)
    check("dup_original_kept", read("/work/dup.txt") == b"new copy")
    check("dup_new_suffix", read("/work/dup (2).txt") == b"old copy")
    check("dup_restore_message", "dup (2).txt" in err, err)
    check("dup_bin_clean", trash_items() == [], str(trash_items()))

    # 3. Restore a complete directory with its content and nested entries.
    write("/work/proj/root.txt", b"root-dir-file\n")
    write("/work/proj/sub/deep.bin", bytes(range(256)))
    write("/work/proj/sub/empty-marker", b"")
    os.utime(hpath("/work/proj/root.txt"), (1300000000, 1300000000))
    rc, out, err = run(RM, "-r", "/work/proj")
    check("rm_r_exit", rc == 0, err)
    check("rm_r_original_gone", not os.path.exists(hpath("/work/proj")))
    check("rm_r_in_trash_tree",
          read("/Corbeille/proj/sub/deep.bin") == bytes(range(256)))
    rc, out, err = run(TRASH, "list")
    check("dir_listed_as_dir", bool(re.search(r"^1\s+\S+\s+\S+\s+.*\s+/work/proj$", out, re.M)), out)
    rc, out, err = run(TRASH, "restore", "1")
    check("restore_dir_exit", rc == 0, err)
    check("restore_dir_root", read("/work/proj/root.txt") == b"root-dir-file\n")
    check("restore_dir_deep", read("/work/proj/sub/deep.bin") == bytes(range(256)))
    check("restore_dir_marker", os.path.exists(hpath("/work/proj/sub/empty-marker")))
    st = os.stat(hpath("/work/proj/root.txt"))
    check("restore_dir_child_mtime", int(st.st_mtime) == 1300000000, str(st.st_mtime))
    check("restore_dir_bin_clean", trash_items() == [], str(trash_items()))

    # 4. Restore recreates missing parent directories.
    write("/work/missing/deep/target.txt", b"recreate parents\n")
    rc, out, err = run(RM, "/work/missing/deep/target.txt")
    check("missing_parent_trash", rc == 0, err)
    shutil.rmtree(hpath("/work/missing"))
    rc, out, err = run(TRASH, "list")
    n = item_number(out, "/work/missing/deep/target.txt")
    rc, out, err = run(TRASH, "restore", str(n))
    check("missing_parent_restore_exit", rc == 0, err)
    check("missing_parent_recreated", read("/work/missing/deep/target.txt") == b"recreate parents\n")

    # 5. rm -f follows the same bin rule; missing -f is silent success.
    write("/work/force.txt", b"force")
    rc, out, err = run(RM, "-f", "/work/force.txt")
    check("rm_f_trash", rc == 0 and trash_items() == ["force.txt"],
          "%d %s %s" % (rc, trash_items(), err))
    rc, out, err = run(TRASH, "list")
    nforce = item_number(out, "/work/force.txt")
    rc, out, err = run(TRASH, "purge", str(nforce))
    check("force_purged_for_next_cases", rc == 0 and trash_items() == [], err)
    rc, out, err = run(RM, "-f", "/work/does-not-exist")
    check("rm_f_missing_ok", rc == 0 and out == "" and err == "", err)
    rc, out, err = run(RM, "/work/does-not-exist")
    check("rm_missing_error", rc != 0 and err != "", "rc=%d err=%s" % (rc, err))

    # 6. rm --purge really deletes, file and tree.
    write("/work/purge.txt", b"bye")
    rc, out, err = run(RM, "--purge", "/work/purge.txt")
    check("purge_file_exit", rc == 0, err)
    check("purge_file_gone", not os.path.exists(hpath("/work/purge.txt")))
    check("purge_file_not_in_bin",
          not os.path.exists(hpath("/Corbeille/purge.txt")))
    write("/work/purge-dir/a/b", b"x")
    rc, out, err = run(RM, "-r", "--purge", "/work/purge-dir")
    check("purge_dir_exit", rc == 0, err)
    check("purge_dir_gone", not os.path.exists(hpath("/work/purge-dir")))
    check("purge_dir_not_in_bin",
          not os.path.exists(hpath("/Corbeille/purge-dir")))

    # 7. trash purge removes one item, leaving the other in the bin.
    write("/work/keep.txt", b"keep")
    write("/work/drop.txt", b"drop")
    run(RM, "/work/keep.txt")
    run(RM, "/work/drop.txt")
    rc, out, err = run(TRASH, "list")
    ndrop = item_number(out, "/work/drop.txt")
    nkeep = item_number(out, "/work/keep.txt")
    rc, out, err = run(TRASH, "purge", str(ndrop))
    check("purge_one_exit", rc == 0, err)
    check("purge_one_gone", not os.path.exists(hpath("/Corbeille/drop.txt")))
    check("purge_one_sidecar_gone", not os.path.exists(hpath("/Corbeille/drop.txt.orig")))
    check("purge_one_keeps_other", os.path.exists(hpath("/Corbeille/keep.txt")))
    rc, out, err = run(TRASH, "list")
    check("purge_one_renumbered", item_number(out, "/work/keep.txt") == 1, out)

    # 8. Refusal when the item number does not exist.
    rc, out, err = run(TRASH, "restore", "99")
    check("restore_missing_refused", rc == 1 and "not found" in err,
          "rc=%d err=%s" % (rc, err))
    rc, out, err = run(TRASH, "purge", "99")
    check("purge_missing_refused", rc == 1 and "not found" in err,
          "rc=%d err=%s" % (rc, err))
    check("refusal_keeps_item", os.path.exists(hpath("/Corbeille/keep.txt")))

    # 9. GUI-style entry (only a .orig sidecar) is readable and restorable too.
    write("/Corbeille/gui-entry.txt", b"from explorer")
    write("/Corbeille/gui-entry.txt.orig", b"/work/gui-entry.txt")
    rc, out, err = run(TRASH, "list")
    ngui = item_number(out, "/work/gui-entry.txt")
    check("gui_entry_listed", ngui is not None, out)
    rc, out, err = run(TRASH, "restore", str(ngui))
    check("gui_entry_restored", rc == 0 and read("/work/gui-entry.txt") == b"from explorer",
          err)

    # 10. empty asks for confirmation, cancels on n, cancels keep items.
    write("/work/empty1.txt", b"1")
    write("/work/empty2.txt", b"2")
    run(RM, "/work/empty1.txt")
    run(RM, "/work/empty2.txt")
    rc, out, err = run(TRASH, "empty", stdin=b"n\n")
    check("empty_cancel_exit", rc == 0, err)
    check("empty_cancel_prompt", "Empty trash? (y/n)" in out and "Cancelled" in out, out)
    check("empty_cancel_keeps",
          trash_items() == ["empty1.txt", "empty2.txt", "keep.txt"],
          str(trash_items()))
    rc, out, err = run(TRASH, "empty", stdin=b"y\n")
    check("empty_confirm_exit", rc == 0, err)
    check("empty_confirm_bin_clean", trash_items() == [], str(trash_items()))
    check("empty_confirm_dir_clean",
          os.path.isdir(hpath("/Corbeille")) and
          os.listdir(hpath("/Corbeille")) == [],
          str(os.listdir(hpath("/Corbeille"))))
    rc, out, err = run(TRASH, "list")
    check("empty_list_empty", rc == 0 and out == "", out)
    rc, out, err = run(TRASH, "empty", stdin=b"y\n")
    check("empty_already_empty_ok",
          rc == 0 and "Trash is empty" in out and err == "",
          "rc=%d out=%s err=%s" % (rc, out, err))

    # 11. usage and invalid numbers are clean refusals.
    rc, out, err = run(TRASH)
    check("trash_usage", rc == 2 and "usage:" in err, err)
    rc, out, err = run(TRASH, "restore")
    check("restore_noarg_refused", rc != 0, "rc=%d" % rc)
    rc, out, err = run(TRASH, "restore", "abc")
    check("restore_badnum_refused", rc == 2, "rc=%d" % rc)
    rc, out, err = run(RM, "-r")
    check("rm_noarg_usage", rc == 2, "rc=%d" % rc)

finally:
    shutil.rmtree(ROOT, ignore_errors=True)

print("unixtrash: %d/%d checks OK" % (PASS, PASS + FAIL))
sys.exit(1 if FAIL else 0)
