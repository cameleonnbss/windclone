/* WindClone — /bin/trash: list, restore, empty and purge /Corbeille.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "trash_api.h"
#include "locale_user.h"

static struct trash_item trash_items[TRASH_MAX_ITEMS];

static void tr_reason(long er)
{
    char msg[LOC_VAL_MAX];
    loc_strerror(er, msg, (int)sizeof msg);
    ut_err(msg);
}

static int parse_number(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    int v = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (s[i] - '0');
        if (v > 100000)
            return -1;
    }
    return v < 1 ? -1 : v;
}

/* Format seconds since the Unix epoch as UTC YYYY-MM-DD HH:MM. */
static void format_date(uint64_t secs, char *out, int cap)
{
    int64_t days = (int64_t)(secs / 86400u);
    unsigned rem = (unsigned)(secs % 86400u);
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    int hour = (int)(rem / 3600);
    int minute = (int)((rem % 3600) / 60);
    int n = 0;
    out[0] = '\0';
    char num[16];
    int k = 0;
    int yy = y;
    if (yy < 0)
        yy = 0;
    do {
        num[k++] = (char)('0' + yy % 10);
        yy /= 10;
    } while (yy > 0 && k < (int)sizeof num);
    while (k < 4)
        num[k++] = '0';
    while (k > 0 && n < cap - 1)
        out[n++] = num[--k];
    if (n < cap - 1) out[n++] = '-';
    if (n < cap - 1) out[n++] = (char)('0' + (int)m / 10);
    if (n < cap - 1) out[n++] = (char)('0' + (int)m % 10);
    if (n < cap - 1) out[n++] = '-';
    if (n < cap - 1) out[n++] = (char)('0' + (int)d / 10);
    if (n < cap - 1) out[n++] = (char)('0' + (int)d % 10);
    if (n < cap - 1) out[n++] = ' ';
    if (n < cap - 1) out[n++] = (char)('0' + hour / 10);
    if (n < cap - 1) out[n++] = (char)('0' + hour % 10);
    if (n < cap - 1) out[n++] = ':';
    if (n < cap - 1) out[n++] = (char)('0' + minute / 10);
    if (n < cap - 1) out[n++] = (char)('0' + minute % 10);
    out[n] = '\0';
}

static void put_item_line(int idx, const struct trash_item *it)
{
    char date[32];
    format_date(it->mtime, date, (int)sizeof date);
    char line[768];
    int n = 0;
    line[0] = '\0';
    if (trash_append_u64(line, (int)sizeof line, &n, (uint64_t)idx) != 0 ||
        trash_append(line, (int)sizeof line, &n, "  ") != 0 ||
        trash_append(line, (int)sizeof line, &n, date) != 0 ||
        trash_append(line, (int)sizeof line, &n, "  ") != 0 ||
        trash_append_u64(line, (int)sizeof line, &n, it->size) != 0 ||
        trash_append(line, (int)sizeof line, &n, "  ") != 0 ||
        trash_append(line, (int)sizeof line, &n, it->orig) != 0)
        return;
    line[n++] = '\n';
    ut_write_all(STDOUT_FILENO, line, n);
}

static void print_usage(void)
{
    ut_err("usage: trash list | restore <n> | empty | purge <n>\n");
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        print_usage();
        wc_exit(2);
    }
    char root[UT_PATH_MAX];
    trash_root(root, (int)sizeof root);

    if (wc_streq(argv[1], "list")) {
        int n = trash_list(root, trash_items, TRASH_MAX_ITEMS);
        if (n < 0) {
            ut_err("trash: cannot read trash: ");
            tr_reason(n);
            ut_err("\n");
            wc_exit(1);
        }
        for (int i = 0; i < n; i++)
            put_item_line(i + 1, &trash_items[i]);
        wc_exit(0);
    }
    if (wc_streq(argv[1], "restore")) {
        int idx = argc >= 3 ? parse_number(argv[2]) : -1;
        if (idx < 1) {
            ut_err2("trash: invalid item number '", argc >= 3 ? argv[2] : "");
            wc_exit(2);
        }
        char dest[UT_PATH_MAX];
        int rr = trash_restore(root, idx, dest, (int)sizeof dest);
        if (rr == TRASH_ERR_NOITEM) {
            ut_err("trash: item not found\n");
            wc_exit(1);
        }
        if (rr == TRASH_ERR_NOPATH) {
            ut_err("trash: item has no original path\n");
            wc_exit(1);
        }
        if (rr != 0) {
            ut_err("trash: cannot restore item: ");
            tr_reason(rr);
            ut_err("\n");
            wc_exit(1);
        }
        ut_err("Restored: ");
        ut_err(dest);
        ut_err("\n");
        wc_exit(0);
    }
    if (wc_streq(argv[1], "purge")) {
        int idx = argc >= 3 ? parse_number(argv[2]) : -1;
        if (idx < 1) {
            ut_err2("trash: invalid item number '", argc >= 3 ? argv[2] : "");
            wc_exit(2);
        }
        int rr = trash_purge(root, idx);
        if (rr == TRASH_ERR_NOITEM) {
            ut_err("trash: item not found\n");
            wc_exit(1);
        }
        if (rr != 0) {
            ut_err("trash: cannot purge item: ");
            tr_reason(rr);
            ut_err("\n");
            wc_exit(1);
        }
        wc_puts("Purged\n");
        wc_exit(0);
    }
    if (wc_streq(argv[1], "empty")) {
        wc_puts("Empty trash? (y/n) ");
        char ans[64];
        long n = wc_read(STDIN_FILENO, ans, sizeof ans - 1);
        if (n < 0)
            n = 0;
        ans[n] = '\0';
        int yes = (n > 0 && (ans[0] == 'y' || ans[0] == 'Y'));
        if (!yes) {
            wc_puts("Cancelled.\n");
            wc_exit(0);
        }
        int removed = 0;
        int rr = trash_empty(root, &removed);
        if (rr != 0) {
            ut_err("trash: cannot empty trash: ");
            tr_reason(rr);
            ut_err("\n");
            wc_exit(1);
        }
        if (removed == 0)
            wc_puts("Trash is empty.\n");
        else
            wc_puts("Trash emptied.\n");
        wc_exit(0);
    }
    print_usage();
    wc_exit(2);
}
