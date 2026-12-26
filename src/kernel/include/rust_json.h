/* WindClone — C side of the Rust wc_json module (JSON + INI/TOML). */
#ifndef WINDCLONE_RUST_JSON_H
#define WINDCLONE_RUST_JSON_H

int rust_json_validate(const char *buf, int len);
int rust_json_release_tag(const char *buf, int len, char *out, int cap);
int rust_json_escape(const char *in, int len, char *out, int cap);
int rust_cfg_get(const char *buf, int len, const char *section, const char *key,
                 char *out, int cap);
void rust_json_selftest(void);

#endif
