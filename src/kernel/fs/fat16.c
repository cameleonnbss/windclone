/* WindClone — legacy FAT16 entry points, now thin wrappers over the
 * multi-volume FAT12/16/32 driver (fat.c). Older call sites still compile,
 * while new code uses disk.c/fat.h directly. */
#include "fat16.h"
#include "fat.h"
#include "disk.h"
#include "serial.h"
#include "string.h"

void fat16_init(void) {}

int fat16_present(void) { return fat_volume_count() > 0 ? 1 : 0; }

static void say_num(uint64_t v)
{
    char buf[24]; int n = 0;
    if (v == 0) buf[n++] = '0';
    else { char t[24]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) buf[n++] = t[--ti]; }
    buf[n] = '\0';
    serial_write(buf);
}

void fat16_print(void)
{
    if (fat_volume_count() == 0) {
        serial_write("fat: no filesystem\n");
        return;
    }
    struct fat_vol *v = fat_volume_at(0);
    serial_write("fat: type ");
    serial_write(v->type);
    serial_write(" label ");
    serial_write(v->label);
    serial_write(" total ");
    say_num(v->total_bytes);
    serial_write(" bytes free ");
    say_num((uint64_t)(v->total_clusters - v->used_clusters) * v->cluster_bytes);
    serial_write(" bytes\n");
    struct fat_entry entries[32];
    int n = fat_list_dir(0, "/", entries, 32);
    for (int i = 0; i < n; i++) {
        serial_write("fat: ");
        serial_write(entries[i].name);
        serial_write(" ");
        if (entries[i].is_dir) serial_write("<DIR>");
        else say_num(entries[i].size);
        serial_write("\n");
    }
}

int fat16_write_file(const char *name, const void *data, uint32_t size)
{
    if (fat_volume_count() == 0) return -1;
    int r = fat_write_file(0, name, data, size);
    return r == FAT_OK ? 0 : -1;
}
int fat16_delete(const char *name)
{
    if (fat_volume_count() == 0) return -1;
    return fat_delete(0, name) == FAT_OK ? 0 : -1;
}
int fat16_mkdir(const char *name)
{
    if (fat_volume_count() == 0) return -1;
    return fat_mkdir(0, name) == FAT_OK ? 0 : -1;
}
int fat16_read_file(const char *name, char *buf, int cap)
{
    if (fat_volume_count() == 0) return -1;
    int r = fat_read_file(0, name, buf, (uint32_t)cap, NULL);
    return r < 0 ? -1 : r;
}
int fat16_write_text(const char *name, const char *text)
{
    if (fat_volume_count() == 0) return -1;
    uint32_t len = 0;
    if (text) while (text[len]) len++;
    return fat_write_file(0, name, text ? text : "", len) == FAT_OK ? 0 : -1;
}
int fat16_list_dir(const char *path)
{
    if (fat_volume_count() == 0) {
        serial_write("fat: no filesystem\n");
        return -1;
    }
    struct fat_entry entries[64];
    int n = fat_list_dir(0, path ? path : "/", entries, 64);
    if (n < 0) {
        serial_write("fatls: not found\n");
        return -1;
    }
    serial_write("fatls: ");
    serial_write(path && path[0] ? path : "/");
    serial_write("\n");
    for (int i = 0; i < n; i++) {
        serial_write("fatls: ");
        serial_write(entries[i].name);
        serial_write(" ");
        if (entries[i].is_dir) serial_write("<DIR>");
        else say_num(entries[i].size);
        serial_write("\n");
    }
    serial_write("fatls: done\n");
    return 0;
}
int fat16_mkdir_p(const char *path)
{
    if (fat_volume_count() == 0) return -1;
    return fat_mkdir_p(0, path) == FAT_OK ? 0 : -1;
}
int fat16_write_file_p(const char *path, const void *data, uint32_t size)
{
    if (fat_volume_count() == 0) return -1;
    return fat_write_file(0, path, data, size) == FAT_OK ? 0 : -1;
}
int fat16_delete_p(const char *path)
{
    if (fat_volume_count() == 0) return -1;
    return fat_delete(0, path) == FAT_OK ? 0 : -1;
}
int fat16_read_file_p(const char *path, char *buf, int cap)
{
    if (fat_volume_count() == 0) return -1;
    int r = fat_read_file(0, path, buf, (uint32_t)cap, NULL);
    return r < 0 ? -1 : r;
}
int fat16_list_names(uint16_t dir_cluster, char names[][64], int max)
{
    (void)dir_cluster; (void)names; (void)max;
    return 0;
}
int fat16_resolve_dir(const char *path, uint16_t *cluster)
{
    if (!cluster || fat_volume_count() == 0) return -1;
    struct fat_entry e;
    int r = fat_stat(0, path && path[0] ? path : "/", &e);
    if (r == FAT_OK && e.is_dir) {
        *cluster = (uint16_t)e.first_cluster;
        return 0;
    }
    return -1;
}
