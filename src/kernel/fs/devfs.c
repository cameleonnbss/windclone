/* WindClone — devtmpfs node table (see include/devfs.h).
 * SPDX-License-Identifier: MIT */
#include "devfs.h"
#include "string.h"

static struct devfs_node nodes[DEVFS_MAX];

static int copy_name(char *dst, int cap, const char *src)
{
    int i = 0;
    if (src == NULL || cap <= 0)
        return -1;
    if (strncmp(src, "/dev/", 5) == 0)
        src += 5;
    else if (strncmp(src, "dev/", 4) == 0)
        src += 4;
    while (src[i] != '\0' && src[i] != '/' && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    if (src[i] == '/' || i == 0)
        return -1;
    dst[i] = '\0';
    return 0;
}

static int find_name(const char *name)
{
    for (int i = 0; i < DEVFS_MAX; i++)
        if (nodes[i].used && strcmp(nodes[i].name, name) == 0)
            return i;
    return -1;
}

static int add_node(const char *name, int type, int major, int minor, int kind)
{
    char nm[32];
    if (copy_name(nm, (int)sizeof nm, name) != 0)
        return -1;
    if (find_name(nm) >= 0)
        return -1;
    for (int i = 0; i < DEVFS_MAX; i++) {
        if (nodes[i].used)
            continue;
        memset(&nodes[i], 0, sizeof nodes[i]);
        nodes[i].used = 1;
        nodes[i].type = type;
        nodes[i].major = major;
        nodes[i].minor = minor;
        nodes[i].kind = kind;
        memcpy(nodes[i].name, nm, strlen(nm) + 1);
        return 0;
    }
    return -1;
}

static int char_kind(int major, int minor)
{
    if (major == 1 && minor == 3) return DEVFS_KIND_NULL;
    if (major == 1 && minor == 5) return DEVFS_KIND_ZERO;
    if (major == 1 && minor == 7) return DEVFS_KIND_FULL;
    if (major == 1 && minor == 8) return DEVFS_KIND_RANDOM;
    if (major == 1 && minor == 9) return DEVFS_KIND_URANDOM;
    if (major == 4 || (major == 5 && minor == 0)) return DEVFS_KIND_TTY;
    return DEVFS_KIND_GENERIC;
}

void devfs_init(void)
{
    memset(nodes, 0, sizeof nodes);
    (void)add_node("null", DEVFS_TYPE_CHAR, 1, 3, DEVFS_KIND_NULL);
    (void)add_node("zero", DEVFS_TYPE_CHAR, 1, 5, DEVFS_KIND_ZERO);
    (void)add_node("full", DEVFS_TYPE_CHAR, 1, 7, DEVFS_KIND_FULL);
    (void)add_node("random", DEVFS_TYPE_CHAR, 1, 8, DEVFS_KIND_RANDOM);
    (void)add_node("urandom", DEVFS_TYPE_CHAR, 1, 9, DEVFS_KIND_URANDOM);
    (void)add_node("tty", DEVFS_TYPE_CHAR, 5, 0, DEVFS_KIND_TTY);
}

void devfs_reset_blocks(void)
{
    for (int i = 0; i < DEVFS_MAX; i++)
        if (nodes[i].used && nodes[i].type == DEVFS_TYPE_BLOCK)
            nodes[i].used = 0;
}

int devfs_add_char(const char *name, int major, int minor, int kind)
{
    if (kind == DEVFS_KIND_NONE)
        kind = char_kind(major, minor);
    return add_node(name, DEVFS_TYPE_CHAR, major, minor, kind);
}

int devfs_add_block(const char *name, int major, int minor,
                    int slot, uint32_t start, uint32_t sectors)
{
    int r = add_node(name, DEVFS_TYPE_BLOCK, major, minor, DEVFS_KIND_NONE);
    if (r != 0)
        return r;
    int i = find_name(name);
    if (i >= 0) {
        nodes[i].disk_slot = slot;
        nodes[i].part_start = start;
        nodes[i].part_sectors = sectors;
    }
    return 0;
}

int devfs_remove(const char *path)
{
    char nm[32];
    if (copy_name(nm, (int)sizeof nm, path) != 0)
        return -1;
    int i = find_name(nm);
    if (i < 0)
        return -1;
    nodes[i].used = 0;
    return 0;
}

int devfs_find(const char *path, struct devfs_node *out)
{
    char nm[32];
    if (path == NULL)
        return 0;
    if (strncmp(path, "/dev/", 5) != 0 && strncmp(path, "dev/", 4) != 0)
        return 0;
    if (copy_name(nm, (int)sizeof nm, path) != 0)
        return 0;
    int i = find_name(nm);
    if (i < 0)
        return 0;
    if (out != NULL)
        *out = nodes[i];
    return 1;
}

int devfs_count(void)
{
    int n = 0;
    for (int i = 0; i < DEVFS_MAX; i++)
        if (nodes[i].used)
            n++;
    return n;
}

int devfs_at(int idx, char *name, int cap, struct devfs_node *out)
{
    int seen = 0;
    if (idx < 0)
        return -1;
    for (int i = 0; i < DEVFS_MAX; i++) {
        if (!nodes[i].used)
            continue;
        if (seen++ != idx)
            continue;
        if (name != NULL && cap > 0) {
            size_t n = strlen(nodes[i].name);
            if (n >= (size_t)cap)
                n = (size_t)cap - 1;
            memcpy(name, nodes[i].name, n);
            name[n] = '\0';
        }
        if (out != NULL)
            *out = nodes[i];
        return 0;
    }
    return -1;
}
