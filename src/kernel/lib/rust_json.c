/* WindClone — C ABI to the Rust wc_json parser/encoder/config reader.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include "rust_json.h"
#include "serial.h"
#include "kassert.h"

extern int wc_json_validate(const uint8_t *ptr, size_t len);
extern int wc_json_release_tag(const uint8_t *ptr, size_t len, uint8_t *out, size_t cap);
extern int wc_json_escape(const uint8_t *ip, size_t ilen, uint8_t *out, size_t cap);
extern int wc_cfg_get(const uint8_t *ptr, size_t len, const uint8_t *sec,
                      const uint8_t *key, uint8_t *out, size_t cap);

int rust_json_validate(const char *buf, int len)
{
    if (len < 0 || (buf == NULL && len > 0)) return 0;
    return wc_json_validate((const uint8_t *)buf, (size_t)len) ? 1 : 0;
}

int rust_json_release_tag(const char *buf, int len, char *out, int cap)
{
    if (len < 0 || out == NULL || cap <= 0) return -1;
    if (buf == NULL) return -1;
    return wc_json_release_tag((const uint8_t *)buf, (size_t)len,
                               (uint8_t *)out, (size_t)cap);
}

int rust_json_escape(const char *in, int len, char *out, int cap)
{
    if (len < 0 || out == NULL || cap <= 0 || (in == NULL && len > 0)) return -1;
    return wc_json_escape((const uint8_t *)in, (size_t)len, (uint8_t *)out, (size_t)cap);
}

int rust_cfg_get(const char *buf, int len, const char *section, const char *key,
                 char *out, int cap)
{
    if (buf == NULL || section == NULL || key == NULL || out == NULL || cap <= 0 || len < 0)
        return 0;
    int r = wc_cfg_get((const uint8_t *)buf, (size_t)len, (const uint8_t *)section,
                       (const uint8_t *)key, (uint8_t *)out, (size_t)cap);
    return r > 0 ? 1 : 0;
}

static void jcheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("rust: wc_json selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_json selftest failed");
    }
}

void rust_json_selftest(void)
{
    serial_write("rust: wc_json selftest (JSON parser/encoder + INI/TOML reader)\n");
    static const char doc[] =
        "[{\"tag_name\":\"v0.1.2\"},{\"tag_name\":\"v0.1.10\"},{\"tag_name\":\"0.1.9\"}]";
    jcheck("validate ok", rust_json_validate(doc, (int)sizeof doc - 1), 1);
    jcheck("validate bad", rust_json_validate("{\"a\":}", 6), 0);
    char tag[32];
    jcheck("release tag", rust_json_release_tag(doc, (int)sizeof doc - 1, tag, (int)sizeof tag), 1);
    jcheck("highest tag", tag[0] == '0' && tag[1] == '.' && tag[2] == '1' &&
                          tag[3] == '.' && tag[4] == '1' && tag[5] == '0' && tag[6] == '\0', 1);
    char esc[64];
    int en = rust_json_escape("a\"b\n\x01", 5, esc, (int)sizeof esc);
    jcheck("escape len", en, 14);
    jcheck("escape valid", rust_json_validate(esc, en), 1);
    static const char cfg[] = "[bureau]\niconsize=2\n theme=1 \n[reseau]\nville=Lille\n";
    char v[32];
    jcheck("cfg ini", rust_cfg_get(cfg, (int)sizeof cfg - 1, "BUREAU", "theme", v, (int)sizeof v), 1);
    jcheck("cfg ini val", v[0] == '1' && v[1] == '\0', 1);
    static const char toml[] = "theme = \"1\"\n[reseau]\nville = \"Paris\" # inline\n";
    jcheck("cfg toml", rust_cfg_get(toml, (int)sizeof toml - 1, "", "theme", v, (int)sizeof v), 1);
    jcheck("cfg toml val", v[0] == '1' && v[1] == '\0', 1);
    jcheck("cfg toml section", rust_cfg_get(toml, (int)sizeof toml - 1, "reseau", "ville", v, (int)sizeof v), 1);
    jcheck("cfg toml section val", v[0] == 'P' && v[4] == 's' && v[5] == '\0', 1);
    serial_write("rust: wc_json valid/tag=0.1.10 escape=14 cfg=ini+toml\n");
    serial_write("step: rust json ok (wc_json no_std parser/encoder + ini/toml reader)\n");
}
