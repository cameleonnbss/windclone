/* WindClone MicroPython port: a small os module backed by WindClone syscalls.
 *
 * The interpreter only exposed open() and sys.path before; real system
 * utilities such as /bin/backup and /bin/findfile need to list directories
 * and stat entries. These functions wrap wc_readdir(), wc_stat(), wc_mkdir(),
 * wc_unlink(), wc_rmdir(), wc_rename(), wc_chdir(), wc_getcwd() and
 * wc_disk_sync() from src/user/wcuser.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stddef.h>
#include <stdint.h>

#include "wcuser.h"
#include "py/runtime.h"
#include "py/obj.h"

static size_t os_strlen(const char *s) {
    size_t n = 0;
    while (s != NULL && s[n] != '\0') {
        n++;
    }
    return n;
}

static void os_check(long r) {
    if (r < 0) {
        mp_raise_OSError((int)(-r));
    }
}

static mp_obj_t os_listdir(size_t n_args, const mp_obj_t *args) {
    const char *path = n_args >= 1 ? mp_obj_str_get_str(args[0]) : "/";
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (unsigned long i = 0; ; i++) {
        struct wc_dirent de;
        long r = wc_readdir(path, i, &de);
        if (r < 0) {
            if (-r == -WC_ENOENT) {
                break;
            }
            os_check(r);
        }
        size_t len = (size_t)de.namelen;
        if (len >= WC_NAME_MAX) {
            len = WC_NAME_MAX - 1;
        }
        mp_obj_list_append(list, mp_obj_new_str(de.name, len));
    }
    return list;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(os_listdir_obj, 0, 1, os_listdir);

/* stat(path) -> (mode, size, mtime, type, uid, gid).
 * type is WC_ENTRY_DIR (1) for directories, 0 for files. */
static mp_obj_t os_stat(mp_obj_t path_in) {
    struct wc_stat st;
    const char *path = mp_obj_str_get_str(path_in);
    os_check(wc_stat(path, &st));
    mp_obj_t items[6];
    items[0] = mp_obj_new_int((mp_int_t)st.mode);
    items[1] = mp_obj_new_int((mp_int_t)st.size);
    items[2] = mp_obj_new_int((mp_int_t)st.mtime);
    items[3] = mp_obj_new_int((mp_int_t)st.type);
    items[4] = mp_obj_new_int((mp_int_t)st.uid);
    items[5] = mp_obj_new_int((mp_int_t)st.gid);
    return mp_obj_new_tuple(6, items);
}
MP_DEFINE_CONST_FUN_OBJ_1(os_stat_obj, os_stat);

static mp_obj_t os_mkdir(size_t n_args, const mp_obj_t *args) {
    long mode = n_args >= 2 ? (long)mp_obj_get_int(args[1]) : 0777;
    os_check(wc_mkdir(mp_obj_str_get_str(args[0]), mode));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(os_mkdir_obj, 1, 2, os_mkdir);

static mp_obj_t os_remove(mp_obj_t path_in) {
    os_check(wc_unlink(mp_obj_str_get_str(path_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(os_remove_obj, os_remove);

static mp_obj_t os_rmdir(mp_obj_t path_in) {
    os_check(wc_rmdir(mp_obj_str_get_str(path_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(os_rmdir_obj, os_rmdir);

static mp_obj_t os_rename(mp_obj_t old_in, mp_obj_t new_in) {
    os_check(wc_rename(mp_obj_str_get_str(old_in), mp_obj_str_get_str(new_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(os_rename_obj, os_rename);

static mp_obj_t os_chdir(mp_obj_t path_in) {
    os_check(wc_chdir(mp_obj_str_get_str(path_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(os_chdir_obj, os_chdir);

static mp_obj_t os_getcwd(void) {
    char cwd[256];
    os_check(wc_getcwd(cwd, sizeof cwd));
    return mp_obj_new_str(cwd, os_strlen(cwd));
}
MP_DEFINE_CONST_FUN_OBJ_0(os_getcwd_obj, os_getcwd);

static mp_obj_t os_sync(void) {
    os_check(wc_disk_sync());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(os_sync_obj, os_sync);

static const mp_rom_map_elem_t mp_module_os_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_os) },
    { MP_ROM_QSTR(MP_QSTR_listdir), MP_ROM_PTR(&os_listdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_stat), MP_ROM_PTR(&os_stat_obj) },
    { MP_ROM_QSTR(MP_QSTR_mkdir), MP_ROM_PTR(&os_mkdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_remove), MP_ROM_PTR(&os_remove_obj) },
    { MP_ROM_QSTR(MP_QSTR_unlink), MP_ROM_PTR(&os_remove_obj) },
    { MP_ROM_QSTR(MP_QSTR_rmdir), MP_ROM_PTR(&os_rmdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_rename), MP_ROM_PTR(&os_rename_obj) },
    { MP_ROM_QSTR(MP_QSTR_chdir), MP_ROM_PTR(&os_chdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_getcwd), MP_ROM_PTR(&os_getcwd_obj) },
    { MP_ROM_QSTR(MP_QSTR_sync), MP_ROM_PTR(&os_sync_obj) },
};

static MP_DEFINE_CONST_DICT(mp_module_os_globals, mp_module_os_globals_table);

const mp_obj_module_t mp_module_wc_os = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&mp_module_os_globals,
};

MP_REGISTER_MODULE(MP_QSTR_os, mp_module_wc_os);
