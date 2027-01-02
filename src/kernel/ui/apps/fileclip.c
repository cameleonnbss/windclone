/* WindClone — shared file clipboard and file operation engine.
 * See fileclip.h for the contract.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "fileclip.h"
#include "vfs.h"
#include "disk.h"
#include "serial.h"
#include "log.h"
#include "gfx.h"
#include "i18n.h"
#include "string.h"
#include "explorer.h"
#include "mouse.h"
#include "wcabi.h"

#define FC_PATH   160
#define FC_MAX_TASK 128
#define FC_CHUNK  4096

struct fc_task {
    char src[FC_PATH];
    char dst[FC_PATH];
    int  is_dir;
};

struct fc_top {
    char src[FC_PATH];
    char dst[FC_PATH];
    int  clip_idx;
};

enum { FC_IDLE = 0, FC_PREP, FC_PROMPT, FC_RUNNING };

static char fc_clip[FILECLIP_MAX][FC_PATH];
static int  fc_clip_n;
static int  fc_clip_cut;

static int  fc_state;
static char fc_dest[FC_PATH];
static int  fc_job_cut;
static int  fc_job_explorer;
static int  fc_prep_i;

static char fc_conflict_src[FC_PATH];
static char fc_conflict_dst[FC_PATH];
static int  fc_conflict_dir;

static struct fc_task fc_tasks[FC_MAX_TASK];
static int  fc_task_n;
static int  fc_task_i;
static unsigned fc_total_files;
static unsigned fc_done_files;
static unsigned fc_total_tasks;
static unsigned fc_done_tasks;
static uint64_t fc_total_bytes;
static uint64_t fc_plan_bytes;    /* total bytes the job will copy */
static uint64_t fc_done_bytes;    /* bytes really written so far   */
static int  fc_error;
static int  fc_show_progress;
static int  fc_need_refresh;

/* One file is copied in chunks across desktop ticks, so a large file moves
 * the progress bar while it is still being written instead of jumping from
 * 0 to 100 at the end. */
static int  fc_cur_open;
static int  fc_cur_src_fd, fc_cur_dst_fd;
static char fc_cur_dst[FC_PATH];
static uint64_t fc_cur_total, fc_cur_done, fc_cur_mt;
static unsigned char fc_chunk[FC_CHUNK];

static struct fc_top fc_tops[FILECLIP_MAX];
static int  fc_top_n;

/* Last paste target of each clipboard item and how many times the same
 * clipboard was pasted there: pasting the same name a second time into the
 * same folder gives "nom (2).ext" without asking. Reset on clipboard change. */
static char fc_last_target[FILECLIP_MAX][FC_PATH];
static int  fc_last_count[FILECLIP_MAX];
static char fc_job_target[FILECLIP_MAX][FC_PATH];
static int  fc_job_num[FILECLIP_MAX];

/* --- small string helpers ------------------------------------------------ */

static void fc_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] != '\0' && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void fc_append(char *dst, int cap, const char *src)
{
    int i = 0;
    while (dst[i] != '\0') i++;
    int j = 0;
    while (src && src[j] != '\0' && i < cap - 1) dst[i++] = src[j++];
    dst[i] = '\0';
}

static const char *fc_base(const char *p)
{
    const char *b = p;
    for (const char *q = p; *q; q++)
        if (*q == '/') b = q + 1;
    return b;
}

static void fc_join(char *out, int cap, const char *dir, const char *name)
{
    int i = 0;
    if (dir && dir[0]) {
        while (dir[i] && i < cap - 2) { out[i] = dir[i]; i++; }
        if (i > 0 && out[i - 1] != '/') out[i++] = '/';
    }
    int j = 0;
    while (name && name[j] && i < cap - 1) out[i++] = name[j++];
    out[i] = '\0';
}

static void fc_num(char *out, int cap, unsigned v)
{
    char tmp[16];
    int t = 0, n = 0;
    do { tmp[t++] = (char)('0' + (v % 10)); v /= 10; } while (v && t < 15);
    while (t > 0 && n < cap - 1) out[n++] = tmp[--t];
    out[n] = '\0';
}

static void fc_ratio(char *out, int cap, unsigned a, unsigned b)
{
    fc_copy(out, cap, "");
    char n1[16], n2[16];
    fc_num(n1, sizeof n1, a);
    fc_num(n2, sizeof n2, b);
    fc_append(out, cap, n1);
    fc_append(out, cap, " / ");
    fc_append(out, cap, n2);
    fc_append(out, cap, " fichiers");
}

/* Windows-style free name beside an existing one: "note.txt" becomes
 * "note - Copie.txt", then "note - Copie (2).txt". Folders keep their whole
 * name: "dossier" -> "dossier - Copie". */
static void fc_unique_name(const char *dir, const char *name, int is_dir,
                           char *out, int cap)
{
    char stem[FC_PATH], ext[32];
    stem[0] = '\0';
    ext[0] = '\0';
    if (is_dir) {
        fc_copy(stem, sizeof stem, name);
    } else {
        const char *dot = NULL;
        for (const char *p = name; *p; p++)
            if (*p == '.') dot = p;
        if (dot && dot != name) {
            int sl = (int)(dot - name);
            if (sl > FC_PATH - 1) sl = FC_PATH - 1;
            for (int i = 0; i < sl; i++) stem[i] = name[i];
            stem[sl] = '\0';
            fc_copy(ext, sizeof ext, dot);
        } else {
            fc_copy(stem, sizeof stem, name);
        }
    }
    for (int n = 1; n < 100; n++) {
        char cand[FC_PATH];
        fc_copy(cand, (int)sizeof cand, stem);
        fc_append(cand, (int)sizeof cand, " - Copie");
        if (n > 1) {
            char cnt[16];
            cnt[0] = ' ';
            cnt[1] = '(';
            char digits[8];
            fc_num(digits, sizeof digits, (unsigned)n);
            int l = 2;
            for (int k = 0; digits[k] && l < 12; k++) cnt[l++] = digits[k];
            cnt[l++] = ')';
            cnt[l] = '\0';
            fc_append(cand, (int)sizeof cand, cnt);
        }
        fc_append(cand, (int)sizeof cand, ext);
        fc_join(out, cap, dir, cand);
        if (!vfs_exists(out))
            return;
    }
}

/* --- clipboard ----------------------------------------------------------- */

/* "nom.ext" -> "nom (2).ext", folders "dossier" -> "dossier (2)". */
static void fc_numbered_name(const char *dir, const char *name, int is_dir,
                             int n, char *out, int cap)
{
    char stem[FC_PATH], ext[32];
    stem[0] = '\0'; ext[0] = '\0';
    if (is_dir) {
        fc_copy(stem, (int)sizeof stem, name);
    } else {
        const char *dot = NULL;
        for (const char *p = name; *p; p++)
            if (*p == '.') dot = p;
        if (dot && dot != name) {
            int sl = (int)(dot - name);
            if (sl > FC_PATH - 1) sl = FC_PATH - 1;
            for (int i = 0; i < sl; i++) stem[i] = name[i];
            stem[sl] = '\0';
            fc_copy(ext, (int)sizeof ext, dot);
        } else {
            fc_copy(stem, (int)sizeof stem, name);
        }
    }
    for (; n < 100; n++) {
        char cand[FC_PATH];
        char digits[16];
        fc_num(digits, (int)sizeof digits, (unsigned)n);
        fc_copy(cand, (int)sizeof cand, stem);
        fc_append(cand, (int)sizeof cand, " (");
        fc_append(cand, (int)sizeof cand, digits);
        fc_append(cand, (int)sizeof cand, ")");
        fc_append(cand, (int)sizeof cand, ext);
        fc_join(out, cap, dir, cand);
        if (!vfs_exists(out) && vfs_isdir(out) == -1)
            return;
    }
}

void fileclip_clear(void)
{
    fc_clip_n = 0;
    fc_clip_cut = 0;
    for (int i = 0; i < FILECLIP_MAX; i++) {
        fc_clip[i][0] = '\0';
        fc_last_target[i][0] = '\0';
        fc_last_count[i] = 0;
    }
}

int fileclip_count(void) { return fc_clip_n; }
int fileclip_is_cut(void) { return fc_clip_cut; }
const char *fileclip_item(int index)
{
    if (index < 0 || index >= fc_clip_n) return "";
    return fc_clip[index];
}

int fileclip_is_cut_path(const char *path)
{
    if (!fc_clip_cut || path == NULL) return 0;
    for (int i = 0; i < fc_clip_n; i++) {
        /* Desktop paths are "/Bureau/x"; strip a leading slash on either side
         * so the same file compares equal whichever store spelling was used. */
        const char *a = fc_clip[i];
        const char *b = path;
        if (*a == '/') a++;
        if (*b == '/') b++;
        if (strcmp(a, b) == 0) return 1;
    }
    return 0;
}

int fileclip_set(const char *const *paths, int n, int cut)
{
    if (paths == NULL || n <= 0 || n > FILECLIP_MAX)
        return WC_EINVAL;
    fc_clip_n = 0;
    fc_clip_cut = cut ? 1 : 0;
    for (int i = 0; i < FILECLIP_MAX; i++) {
        fc_last_target[i][0] = '\0';
        fc_last_count[i] = 0;
    }
    for (int i = 0; i < n; i++) {
        if (paths[i] == NULL || paths[i][0] == '\0')
            continue;
        fc_copy(fc_clip[fc_clip_n], FC_PATH, paths[i]);
        fc_clip_n++;
    }
    return fc_clip_n > 0 ? 0 : WC_EINVAL;
}

/* --- job state ----------------------------------------------------------- */

static void fc_close_cur(void);

static void fc_fail(int64_t r)
{
    fc_error = 1;
    klog("wm: fileclip refused %d", (int)r);
    if (fc_job_explorer)
        klog("wm: explorer paste refused %d", (int)r);
    if (fc_cur_open) fc_close_cur();
    fc_state = FC_IDLE;
    fc_tasks[0].src[0] = '\0';
    fc_task_n = fc_task_i = 0;
    fc_show_progress = 0;
    fc_need_refresh = 1;
    if (fc_job_explorer)
        explorer_paste_result(0, fc_job_cut, 0);
}

static int fc_add_task(const char *src, const char *dst, int is_dir)
{
    if (fc_task_n >= FC_MAX_TASK)
        return WC_ENOSPC;
    struct fc_task *t = &fc_tasks[fc_task_n++];
    fc_copy(t->src, FC_PATH, src);
    fc_copy(t->dst, FC_PATH, dst);
    t->is_dir = is_dir;
    fc_total_tasks++;
    if (!is_dir) {
        fc_total_files++;
        struct wc_stat st;
        if (vfs_stat(src, &st) == 0 && st.size > 0)
            fc_plan_bytes += st.size;
    }
    return 0;
}

static int fc_add_tree(const char *src, const char *dst, int depth)
{
    if (depth > 10)
        return WC_EINVAL;
    if (vfs_isdir(src) == 1) {
        int r = fc_add_task(src, dst, 1);
        if (r < 0) return r;
        /* Flat store: children are names with `src/` as prefix and no deeper
         * slash. Same walk vfs_copy_path uses, so both agree on the tree. */
        const char *scan = src;
        if (*scan == '/') scan++;
        int sl = (int)strlen(scan);
        for (uint64_t i = 0;; i++) {
            struct wc_dirent de;
            if (vfs_dirent(i, &de) < 0) break;
            if ((int)de.namelen <= sl + 1) continue;
            if (strncmp(de.name, scan, (size_t)sl) != 0) continue;
            if (de.name[sl] != '/') continue;
            const char *rest = de.name + sl + 1;
            if (*rest == '\0') continue;
            int nested = 0;
            for (const char *p = rest; *p; p++)
                if (*p == '/') { nested = 1; break; }
            if (nested) continue;
            char child_dst[FC_PATH];
            fc_join(child_dst, (int)sizeof child_dst, dst, rest);
            r = fc_add_tree(de.name, child_dst, depth + 1);
            if (r < 0) return r;
        }
        return 0;
    }
    if (!vfs_exists(src))
        return WC_ENOENT;
    return fc_add_task(src, dst, 0);
}

static int fc_record_top(const char *src, const char *dst, int clip_idx)
{
    if (fc_top_n >= FILECLIP_MAX)
        return WC_ENOSPC;
    fc_copy(fc_tops[fc_top_n].src, FC_PATH, src);
    fc_copy(fc_tops[fc_top_n].dst, FC_PATH, dst);
    fc_tops[fc_top_n].clip_idx = clip_idx;
    fc_top_n++;
    return 0;
}

static int fc_item_is_dir(const char *path)
{
    return vfs_isdir(path) == 1;
}

static void fc_commit_item(int idx, const char *dst)
{
    const char *src = fc_clip[idx];
    int r = fc_add_tree(src, dst, 0);
    if (r < 0) {
        fc_fail(r);
        return;
    }
    if (fc_record_top(src, dst, idx) < 0) {
        fc_fail(WC_ENOSPC);
        return;
    }
    fc_prep_i++;
}

static void fc_finish_ok(void);

/* Walk the clipboard and either prepare tasks or stop on the first conflict
 * so the prompt can ask. Called at paste start and after each choice. */
static void fc_advance(void)
{
    while (fc_state == FC_PREP && fc_prep_i < fc_clip_n) {
        const char *src = fc_clip[fc_prep_i];
        const char *base = fc_base(src);
        int is_dir = fc_item_is_dir(src);
        char dst[FC_PATH];
        fc_join(dst, (int)sizeof dst, fc_dest, base);

        /* Copying/pasting onto the same path is not an overwrite question:
         * Windows simply keeps both with the suffix. */
        if (strcmp(src, dst) == 0) {
            fc_unique_name(fc_dest, base, is_dir, dst, (int)sizeof dst);
        } else {
            int sl = (int)strlen(src);
            if (is_dir && strncmp(dst, src, (size_t)sl) == 0 && dst[sl] == '/') {
                fc_fail(WC_EINVAL);
                return;
            }
        }

        fc_copy(fc_job_target[fc_prep_i], FC_PATH, dst);
        fc_job_num[fc_prep_i] = 1;
        if (vfs_exists(dst) || vfs_isdir(dst) != -1) {
            if (fc_last_count[fc_prep_i] > 0 &&
                strcmp(fc_last_target[fc_prep_i], dst) == 0) {
                int num = fc_last_count[fc_prep_i] + 1;
                fc_numbered_name(fc_dest, base, is_dir, num, dst,
                                 (int)sizeof dst);
                fc_job_num[fc_prep_i] = num;
                klog("wm: fileclip duplicate %s -> %s", src, dst);
                serial_write("wm: fileclip duplicate numbered ");
                serial_write(dst);
                serial_write("\n");
            } else {
                fc_copy(fc_conflict_src, FC_PATH, src);
                fc_copy(fc_conflict_dst, FC_PATH, dst);
                fc_conflict_dir = is_dir;
                fc_state = FC_PROMPT;
                klog("wm: fileclip conflict %s -> %s", src, dst);
                return;
            }
        }
        fc_commit_item(fc_prep_i, dst);
        if (fc_state != FC_PREP)
            return;
    }
    if (fc_state != FC_PREP)
        return;
    if (fc_prep_i >= fc_clip_n) {
        fc_state = FC_RUNNING;
        fc_task_i = 0;
        fc_show_progress = fc_total_files > 0;
        if (fc_show_progress)
            klog("wm: fileclip progress show %u files", fc_total_files);
        klog("wm: fileclip paste start %d items -> %s", fc_clip_n,
             fc_dest[0] ? fc_dest : "C:");
    }
}

int fileclip_paste(const char *dest, int from_explorer)
{
    if (fc_state != FC_IDLE)
        return WC_EBUSY;
    if (fc_clip_n <= 0)
        return WC_ENOENT;
    fc_dest[0] = '\0';
    if (dest) fc_copy(fc_dest, FC_PATH, dest);
    /* Strip a trailing slash unless it is a bare root. */
    int dl = (int)strlen(fc_dest);
    while (dl > 1 && fc_dest[dl - 1] == '/') { fc_dest[dl - 1] = '\0'; dl--; }
    fc_job_cut = fc_clip_cut;
    fc_job_explorer = from_explorer ? 1 : 0;
    fc_prep_i = 0;
    fc_task_n = fc_task_i = 0;
    fc_top_n = 0;
    fc_total_files = fc_done_files = 0;
    fc_total_tasks = fc_done_tasks = 0;
    fc_total_bytes = 0;
    fc_plan_bytes = 0;
    fc_done_bytes = 0;
    fc_cur_open = 0;
    fc_error = 0;
    fc_show_progress = 0;
    fc_state = FC_PREP;
    fc_advance();
    return fc_state == FC_IDLE && fc_error ? fc_error : 0;
}

static void fc_finish_ok(void)
{
    int del_fail = 0;
    if (fc_job_cut) {
        for (int i = 0; i < fc_top_n; i++) {
            int64_t r = vfs_remove_tree(fc_tops[i].src);
            if (r < 0) {
                del_fail = 1;
                klog("wm: fileclip source delete refused %s", fc_tops[i].src);
            }
        }
        if (!del_fail) {
            klog("wm: fileclip cut source removed");
            fileclip_clear();
        }
    }
    for (int i = 0; i < fc_top_n; i++) {
        if (fc_job_explorer)
            klog("wm: explorer paste %s -> %s", fc_tops[i].src, fc_tops[i].dst);
        else
            klog("wm: desk paste %s -> %s", fc_tops[i].src, fc_tops[i].dst);
    }
    if (fc_job_explorer)
        klog("wm: explorer copy result %u files, %u bytes",
             fc_total_files, (unsigned)fc_total_bytes);
    klog("wm: fileclip done %u files, %u bytes", fc_total_files,
         (unsigned)fc_total_bytes);
    if (!del_fail && !fc_job_cut) {
        for (int i = 0; i < fc_top_n; i++) {
            int ci = fc_tops[i].clip_idx;
            if (ci < 0 || ci >= FILECLIP_MAX) continue;
            fc_copy(fc_last_target[ci], FC_PATH, fc_job_target[ci]);
            fc_last_count[ci] = fc_job_num[ci];
        }
    }
    if (!del_fail) {
        explorer_history_record_batch_begin(fc_job_cut ? EX_H_MOVE : EX_H_COPY);
        for (int i = 0; i < fc_top_n; i++)
            explorer_history_record_batch_add(fc_tops[i].src, fc_tops[i].dst);
        explorer_history_record_batch_commit();
    }
    disk_save();
    if (fc_cur_open) fc_close_cur();
    fc_state = FC_IDLE;
    fc_task_n = fc_task_i = 0;
    fc_show_progress = 0;
    fc_need_refresh = 1;
    if (fc_job_explorer)
        explorer_paste_result(del_fail ? 0 : 1, fc_job_cut, 0);
}

static void fc_close_cur(void)
{
    if (fc_cur_src_fd >= 0) vfs_close(fc_cur_src_fd);
    if (fc_cur_dst_fd >= 0) vfs_close(fc_cur_dst_fd);
    fc_cur_src_fd = fc_cur_dst_fd = -1;
    fc_cur_open = 0;
}

/* Copy one chunk of the current file. Returns 0 when the file is complete,
 * 1 when more chunks remain, or a negative WC_E* on error. A copy of n bytes
 * really writes n bytes (through vfs_read/vfs_write), so the progress bar is
 * driven by the bytes that reached the destination. */
static int fc_copy_chunk(void)
{
    if (!fc_cur_open)
        return 0;
    if (fc_cur_done < fc_cur_total) {
        uint64_t rem = fc_cur_total - fc_cur_done;
        uint64_t want = rem < FC_CHUNK ? rem : FC_CHUNK;
        int64_t r = vfs_read(fc_cur_src_fd, fc_chunk, want);
        if (r < 0) {
            int err = (int)r;
            fc_close_cur();
            return err;
        }
        if (r == 0) {
            fc_cur_total = fc_cur_done;    /* source shorter than stat said */
        } else {
            uint64_t off = 0;
            while (off < (uint64_t)r) {
                int64_t wr = vfs_write(fc_cur_dst_fd, fc_chunk + off,
                                       (uint64_t)r - off);
                if (wr <= 0) {
                    fc_close_cur();
                    return wr < 0 ? (int)wr : WC_ENOSPC;
                }
                off += (uint64_t)wr;
            }
            fc_cur_done += (uint64_t)r;
            fc_done_bytes += (uint64_t)r;
            klog("wm: fileclip copy %s %u/%u", fc_cur_dst,
                 (unsigned)fc_cur_done, (unsigned)fc_cur_total);
        }
    }
    if (fc_cur_done < fc_cur_total)
        return 1;

    /* The whole file is written: close, carry the date, report the same
     * metadata line the Explorer tests compare. */
    char dst[FC_PATH];
    fc_copy(dst, (int)sizeof dst, fc_cur_dst);
    uint64_t src_mt = fc_cur_mt;
    unsigned bytes = (unsigned)fc_cur_total;
    fc_close_cur();
    if (src_mt != 0) vfs_set_mtime(dst, src_mt);
    uint64_t dst_mt = vfs_mtime(dst);
    fc_done_tasks++;
    fc_done_files++;
    fc_total_bytes += bytes;
    klog("wm: fileclip meta %s %u %u %u", dst, bytes,
         (unsigned)src_mt, (unsigned)dst_mt);
    if (fc_show_progress) {
        if (fc_plan_bytes > 0)
            klog("wm: fileclip progress %u/%u bytes=%u/%u", fc_done_files,
                 fc_total_files, (unsigned)fc_done_bytes,
                 (unsigned)fc_plan_bytes);
        else
            klog("wm: fileclip progress %u/%u", fc_done_files, fc_total_files);
    }
    fc_task_i++;
    return 0;
}

/* Execute one chunk, or queue the next task. Returns 1 while the job keeps
 * going. */
static int fc_step(void)
{
    if (fc_state != FC_RUNNING)
        return 0;
    if (fc_cur_open) {
        int r = fc_copy_chunk();
        if (r < 0) {
            fc_fail(r);
            return 0;
        }
        if (fc_cur_open)
            return 1;              /* more chunks of this file next tick */
        if (fc_task_i >= fc_task_n) {
            fc_finish_ok();
            return 0;
        }
        return 1;
    }
    if (fc_task_i >= fc_task_n) {
        fc_finish_ok();
        return 0;
    }
    struct fc_task *t = &fc_tasks[fc_task_i];
    if (t->is_dir) {
        int64_t r = vfs_mkdir(t->dst);
        if (r < 0 && r != WC_EEXIST) {
            fc_fail(r);
            return 0;
        }
        uint64_t mt = vfs_mtime(t->src);
        if (mt != 0) vfs_set_mtime(t->dst, mt);
        fc_done_tasks++;
        fc_task_i++;
        if (fc_task_i >= fc_task_n) {
            fc_finish_ok();
            return 0;
        }
        return 1;
    }
    int64_t sfd = vfs_open(t->src);
    if (sfd < 0) {
        fc_fail((int)sfd);
        return 0;
    }
    int64_t dfd = vfs_open_flags(t->dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (dfd < 0) {
        vfs_close(sfd);
        fc_fail((int)dfd);
        return 0;
    }
    int64_t sz = vfs_size(sfd);
    fc_cur_src_fd = (int)sfd;
    fc_cur_dst_fd = (int)dfd;
    fc_cur_total = sz > 0 ? (uint64_t)sz : 0;
    fc_cur_done = 0;
    fc_cur_mt = vfs_mtime(t->src);
    fc_copy(fc_cur_dst, (int)sizeof fc_cur_dst, t->dst);
    fc_cur_open = 1;
    int r = fc_copy_chunk();
    if (r < 0) {
        fc_fail(r);
        return 0;
    }
    if (fc_cur_open)
        return 1;
    if (fc_task_i >= fc_task_n) {
        fc_finish_ok();
        return 0;
    }
    return 1;
}

int fileclip_running(void) { return fc_state == FC_RUNNING; }
int fileclip_modal(void) { return fc_state != FC_IDLE; }
int fileclip_take_refresh(void)
{
    int r = fc_need_refresh;
    fc_need_refresh = 0;
    return r;
}

int fileclip_tick(void)
{
    if (fc_state == FC_PREP)
        fc_advance();
    if (fc_state == FC_RUNNING)
        return fc_step();
    return 0;
}

/* --- conflict prompt ----------------------------------------------------- */

#define FC_PROMPT_W 560
#define FC_PROMPT_H 200
#define FC_BTN_Y    146
#define FC_BTN_H    32

static void fc_prompt_rects(int W, int H, int *px, int *py)
{
    *px = (W - FC_PROMPT_W) / 2;
    *py = (H - FC_PROMPT_H) / 2;
    if (*px < 4) *px = 4;
    if (*py < 4) *py = 4;
}

static void fc_choose(int choice)
{
    if (fc_state != FC_PROMPT)
        return;
    if (choice == 3) {
        klog("wm: fileclip paste cancelled");
        fc_state = FC_IDLE;
        fc_task_n = fc_task_i = 0;
        fc_show_progress = 0;
        fc_need_refresh = 1;
        if (fc_job_explorer)
            explorer_paste_result(0, fc_job_cut, 1);
        return;
    }
    int idx = fc_prep_i;
    const char *src = fc_clip[idx];
    const char *base = fc_base(src);
    char target[FC_PATH];
    fc_copy(target, (int)sizeof target, fc_conflict_dst);
    if (choice == 1) {
        /* Remplacer */
        klog("wm: fileclip conflict replace %s", target);
        int64_t r;
        if (vfs_isdir(target) == 1)
            r = vfs_remove_tree(target);
        else
            r = vfs_remove(target);
        if (r < 0) {
            fc_fail(r);
            return;
        }
    } else {
        /* Conserver les deux: suffixe "- Copie" */
        fc_unique_name(fc_dest, base, fc_conflict_dir, target,
                       (int)sizeof target);
        klog("wm: fileclip conflict keepboth %s -> %s", src, target);
    }
    fc_state = FC_PREP;
    fc_commit_item(idx, target);
    fc_advance();
}

int fileclip_click(int mx, int my, int W, int H)
{
    if (fc_state != FC_PROMPT)
        return fc_state == FC_RUNNING;
    int px, py;
    fc_prompt_rects(W, H, &px, &py);
    int by = py + FC_BTN_Y;
    int bx0 = px + 24;
    int b1x = bx0, b1w = 140;
    int b2x = bx0 + 152, b2w = 200;
    int b3x = bx0 + 364, b3w = 100;
    if (my >= by && my < by + FC_BTN_H) {
        if (mx >= b1x && mx < b1x + b1w) { fc_choose(1); return 1; }
        if (mx >= b2x && mx < b2x + b2w) { fc_choose(2); return 1; }
        if (mx >= b3x && mx < b3x + b3w) { fc_choose(3); return 1; }
    }
    return 1;      /* modal: swallow every press */
}

int fileclip_key(int ch)
{
    if (fc_state == FC_PROMPT) {
        if (ch == 27 || ch == 'n' || ch == 'N') { fc_choose(3); return 1; }
        if (ch == '\n' || ch == '\r' || ch == 'r' || ch == 'R') { fc_choose(1); return 1; }
        if (ch == 'c' || ch == 'C' || ch == 'k' || ch == 'K') { fc_choose(2); return 1; }
        return 1;
    }
    if (fc_state == FC_RUNNING)
        return 1;                  /* progress: ignore input until it ends */
    return 0;
}

/* --- drawing ------------------------------------------------------------- */

static void fc_draw_button(int x, int y, int w, int h, const char *label,
                           int primary, int mx, int my)
{
    int hot = mx >= x && mx < x + w && my >= y && my < y + h;
    uint32_t bg = primary ? gfx_rgb(0x00, 0x78, 0xD4)
                          : (hot ? gfx_rgb(0xE8, 0xE8, 0xE8) : gfx_rgb(0xF2, 0xF2, 0xF2));
    gfx_round_rect(x, y, w, h, 4, bg);
    gfx_round_rect(x, y, w, h, 4, primary ? gfx_rgb(0x00, 0x78, 0xD4)
                                          : gfx_rgb(0xCF, 0xCF, 0xCF));
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 3, bg);
    int tw = gfx_text_ui_width(label);
    gfx_text_ui(x + (w - tw) / 2, y + (h - 12) / 2, label,
                primary ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
}

void fileclip_draw(int W, int H)
{
    int mx = mouse_x();
    int my = mouse_y();

    if (fc_state == FC_PROMPT) {
        int px, py;
        fc_prompt_rects(W, H, &px, &py);
        gfx_blend_rect(0, 0, W, H, gfx_rgb(0x00, 0x00, 0x00), 96);
        gfx_round_rect(px + 5, py + 7, FC_PROMPT_W, FC_PROMPT_H, 8,
                       gfx_rgb(0x50, 0x50, 0x50));
        gfx_round_rect(px, py, FC_PROMPT_W, FC_PROMPT_H, 8, gfx_rgb(0xE0, 0xE0, 0xE0));
        gfx_round_rect(px + 1, py + 1, FC_PROMPT_W - 2, FC_PROMPT_H - 2, 7,
                       gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_text_ui_bold(px + 20, py + 18,
                         tr("fileclip_conflict_title"),
                         gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui_ellipsis(px + 20, py + 48, fc_conflict_dst,
                             FC_PROMPT_W - 40, gfx_rgb(0x00, 0x78, 0xD4));
        gfx_text_ui(px + 20, py + 76,
                    tr(fc_conflict_dir ? "fileclip_conflict_folder"
                                       : "fileclip_conflict_file"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_text_ui(px + 20, py + 100,
                    tr("fileclip_conflict_keep_hint"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
        int by = py + FC_BTN_Y;
        int bx0 = px + 24;
        fc_draw_button(bx0, by, 140, FC_BTN_H, tr("replace"), 1, mx, my);
        fc_draw_button(bx0 + 152, by, 200, FC_BTN_H, tr("keep_both"), 0, mx, my);
        fc_draw_button(bx0 + 364, by, 100, FC_BTN_H, tr("cancel"), 0, mx, my);
        return;
    }

    if (fc_state == FC_RUNNING && fc_show_progress) {
        int pw = 420, ph = 130;
        int px = (W - pw) / 2, py = (H - ph) / 2;
        gfx_round_rect(px + 5, py + 7, pw, ph, 8, gfx_rgb(0x50, 0x50, 0x50));
        gfx_round_rect(px, py, pw, ph, 8, gfx_rgb(0xE0, 0xE0, 0xE0));
        gfx_round_rect(px + 1, py + 1, pw - 2, ph - 2, 7, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_text_ui_bold(px + 18, py + 16,
                         tr(fc_job_cut ? "fileclip_moving" : "fileclip_copying"),
                         gfx_rgb(0x1A, 0x1A, 0x1A));
        char ratio[48];
        fc_ratio(ratio, (int)sizeof ratio, fc_done_files, fc_total_files);
        gfx_text_ui(px + 18, py + 46, ratio, gfx_rgb(0x5C, 0x5C, 0x5C));
        int barx = px + 18, bary = py + 78, barw = pw - 36, barh = 14;
        gfx_round_rect(barx, bary, barw, barh, 4, gfx_rgb(0xE6, 0xE6, 0xE6));
        /* Real progress: bytes written against the whole job when the job
         * has bytes, file count otherwise (empty files or folders only). */
        unsigned pct = 0;
        if (fc_plan_bytes > 0)
            pct = (unsigned)(fc_done_bytes * 100 / fc_plan_bytes);
        else if (fc_total_files > 0)
            pct = fc_done_files * 100 / fc_total_files;
        if (pct > 100) pct = 100;
        unsigned fillw = pct * (unsigned)(barw - 4) / 100;
        if (fillw > 0)
            gfx_round_rect(barx + 2, bary + 2, (int)fillw, barh - 4, 3,
                           gfx_rgb(0x00, 0x78, 0xD4));
        char pbuf[16];
        fc_num(pbuf, 12, pct);
        fc_append(pbuf, (int)sizeof pbuf, " %");
        gfx_text_ui(px + pw - 18 - gfx_text_ui_width(pbuf), py + 46, pbuf,
                    gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_text_ui(px + 18, py + 102, tr("fileclip_wait"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
    }
}
