/* WindClone — Magnétophone.
 *
 * Records unsigned 8-bit mono PCM from the Sound Blaster 16 ADC (microphone or
 * line input) through the 8237 DMA channel, shows the captured waveform, plays
 * it back through the same card and saves real RIFF/WAVE files in /tmp.
 * Recording is chunked from recorder_tick() so pause/resume is possible, and
 * saved recordings can be selected, played, renamed and deleted (with a
 * confirmation prompt).
 */
#include <stdint.h>
#include <stddef.h>
#include "recorder.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "audio.h"
#include "state.h"
#include "timer.h"
#include "win11.h"
#include "mouse.h"

#define REC_RATE 8000u
#define REC_MS   100u
#define REC_CHUNK 800u
#define REC_MAX  16000u
#define REC_FILES 16
#define REC_LIST_W 270

static int active;
static uint8_t pcm[REC_MAX];
static unsigned pcm_len;
static int rec_state;           /* 0 idle, 1 recording, 2 paused */
static int playing;             /* audio queue active */
static int play_paused;
static unsigned play_pos;
static char status[128];
static char saved_path[96];
static char wav_buf[44 + REC_MAX];

static char files[REC_FILES][96];
static unsigned file_sizes[REC_FILES];
static char file_dates[REC_FILES][16];
static int file_count;
static int sel_file;

static int mic_level;           /* 0..100, average deviation of the last chunk */
static int mic_peak;            /* 0..100, held peak marker                   */
static uint64_t mic_peak_until;

static int rename_active;
static char name_buf[48];
static int name_len;

static int confirm_delete;

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void snum(char *d, int cap, int *n, unsigned v)
{
    char t[12]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    while (v > 0 && ti < 11) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && *n < cap - 1) d[(*n)++] = t[--ti];
    d[*n] = '\0';
}

static void put_le16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
}
static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void set_recorded_status(void)
{
    status[0] = '\0';
    int k = 0;
    scopy(status, (int)sizeof status, tr("recorder_recorded"));
    k = (int)strlen(status);
    status[k++] = ' ';
    snum(status, (int)sizeof status, &k, pcm_len / REC_RATE);
    status[k++] = '.';
    unsigned ms = (pcm_len % REC_RATE) * 1000u / REC_RATE;
    if (ms < 100) status[k++] = '0';
    if (ms < 10) status[k++] = '0';
    snum(status, (int)sizeof status, &k, ms);
    status[k++] = ' '; status[k++] = 's'; status[k] = '\0';
}

static unsigned wav_duration_ms(unsigned size)
{
    if (size <= 44) return 0;
    return ((size - 44u) * 1000u) / REC_RATE;
}

static void fmt_duration(char *out, int cap, unsigned size)
{
    unsigned ms = wav_duration_ms(size);
    if (ms > 99999999u) ms = 99999999u;
    unsigned sec = ms / 1000u, frac = ms % 1000u;
    char rv[12]; int ri = 0;
    if (sec == 0) rv[ri++] = '0';
    else { char t[12]; int ti = 0; while (sec > 0 && ti < 11) { t[ti++] = (char)('0' + sec % 10); sec /= 10; } while (ti > 0) rv[ri++] = t[--ti]; }
    int n = 0;
    for (int i = 0; i < ri && n < cap - 1; i++) out[n++] = rv[i];
    if (n < cap - 1) out[n++] = '.';
    if (n < cap - 1) out[n++] = (char)('0' + (frac / 100u) % 10u);
    if (n < cap - 1) out[n++] = ' ';
    if (n < cap - 1) out[n++] = 's';
    out[n] = '\0';
}

static void fmt_date(uint64_t t, char *out, int cap)
{
    if (t == 0) { scopy(out, cap, "-"); return; }
    unsigned days = (unsigned)(t / 86400ULL);
    unsigned z = days + 719468;
    unsigned era = z / 146097;
    unsigned doe = z - era * 146097;
    unsigned yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
    unsigned y = yoe + era * 400;
    unsigned doy = doe - (365*yoe + yoe/4 - yoe/100);
    unsigned mp = (5*doy + 2)/153;
    unsigned d = doy - (153*mp + 2)/5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    int n = 0;
    char tmp[8]; int ti = 0; unsigned v;
    if (d < 10) { if (n < cap - 1) out[n++] = '0'; if (n < cap - 1) out[n++] = (char)('0' + d); }
    else { ti = 0; v = d; while (v > 0 && ti < 7) { tmp[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0 && n < cap - 1) out[n++] = tmp[--ti]; }
    if (n < cap - 1) out[n++] = '/';
    if (m < 10) { if (n < cap - 1) out[n++] = '0'; if (n < cap - 1) out[n++] = (char)('0' + m); }
    else { ti = 0; v = m; while (v > 0 && ti < 7) { tmp[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0 && n < cap - 1) out[n++] = tmp[--ti]; }
    if (n < cap - 1) out[n++] = '/';
    ti = 0; v = y;
    if (v == 0) tmp[ti++] = '0';
    while (v > 0 && ti < 7) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && n < cap - 1) out[n++] = tmp[--ti];
    out[n] = '\0';
}

static void refresh_files(void)
{
    file_count = 0;
    for (uint64_t i = 0; file_count < REC_FILES; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        if (de.flags & WC_ENTRY_DIR) continue;
        if (de.namelen <= 4 || strncmp(de.name, "tmp/", 4) != 0) continue;
        size_t l = (size_t)de.namelen;
        if (l < 4 || de.name[l - 4] != '.' || de.name[l - 3] != 'w' ||
            de.name[l - 2] != 'a' || de.name[l - 1] != 'v') continue;
        int n = 0;
        files[file_count][n++] = '/';
        for (size_t k = 0; k < l && n < 95; k++) files[file_count][n++] = de.name[k];
        files[file_count][n] = '\0';
        file_sizes[file_count] = (unsigned)de.size;
        file_count++;
    }
    for (int i = 1; i < file_count; i++) {
        char tp[96]; unsigned ts;
        scopy(tp, (int)sizeof tp, files[i]); ts = file_sizes[i];
        int j = i - 1;
        while (j >= 0 && strcmp(files[j], tp) > 0) {
            scopy(files[j + 1], (int)sizeof files[j + 1], files[j]);
            file_sizes[j + 1] = file_sizes[j];
            j--;
        }
        scopy(files[j + 1], (int)sizeof files[j + 1], tp);
        file_sizes[j + 1] = ts;
    }
    if (sel_file >= file_count) sel_file = file_count > 0 ? file_count - 1 : 0;
    if (sel_file < 0) sel_file = 0;
    for (int i = 0; i < file_count; i++) {
        char dur[24];
        fmt_duration(dur, (int)sizeof dur, file_sizes[i]);
        fmt_date(vfs_mtime(files[i]), file_dates[i], (int)sizeof file_dates[i]);
        serial_write("recorder: file ");
        serial_write(files[i]);
        serial_write(" ");
        serial_write(dur);
        serial_write(" date=");
        serial_write(file_dates[i]);
        serial_write("\n");
    }
}

static int find_file(const char *path)
{
    for (int i = 0; i < file_count; i++)
        if (strcmp(files[i], path) == 0) return i;
    return -1;
}

static int load_wav_path(const char *path)
{
    int got = state_load(path, wav_buf, (int)sizeof wav_buf);
    if (got <= 44 || wav_buf[0] != 'R' || wav_buf[1] != 'I' ||
        wav_buf[2] != 'F' || wav_buf[3] != 'F' ||
        wav_buf[8] != 'W' || wav_buf[9] != 'A' || wav_buf[10] != 'V' ||
        wav_buf[11] != 'E')
        return 0;
    unsigned dlen = (unsigned)(got - 44);
    if (dlen > REC_MAX) dlen = REC_MAX;
    memcpy(pcm, wav_buf + 44, dlen);
    pcm_len = dlen;
    scopy(saved_path, (int)sizeof saved_path, path);
    return 1;
}

static void select_file(int idx)
{
    if (idx < 0 || idx >= file_count) return;
    sel_file = idx;
    if (load_wav_path(files[idx])) {
        set_recorded_status();
        serial_write("recorder: selected ");
        serial_write(files[idx]);
        serial_write(" ");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
    }
}

static void start_record(void)
{
    if (rec_state == 1 || rec_state == 2) return;
    if (!audio_present()) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: no SB16 present\n");
        return;
    }
    if (playing) { audio_stop(); playing = 0; }
    play_paused = 0; play_pos = 0;
    rec_state = 1;
    pcm_len = 0;
    mic_level = 0;
    mic_peak = 0;
    mic_peak_until = 0;
    saved_path[0] = '\0';
    scopy(status, (int)sizeof status, tr("recorder_recording"));
    serial_write("recorder: recording start\n");
}

static void finish_record(int failed)
{
    rec_state = 0;
    if (failed || pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: capture failed\n");
        return;
    }
    serial_write("recorder: recorded ");
    serial_write_dec(pcm_len);
    serial_write(" samples @ ");
    serial_write_dec(REC_RATE);
    serial_write(" Hz\n");
    set_recorded_status();
}

static int start_audio_from(unsigned pos)
{
    if (!audio_present()) return -1;
    if (pos >= pcm_len) return 0;
    int r = audio_play_pcm(pcm + pos, pcm_len - pos, REC_RATE);
    if (r < 0) return -1;
    playing = 1;
    return 1;
}

static void do_play(void)
{
    if (pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_empty"));
        serial_write("recorder: empty\n");
        return;
    }
    if (!audio_present()) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: no SB16 present\n");
        return;
    }
    if (rec_state != 0) return;
    if (!play_paused) { play_pos = 0; }
    if (play_pos >= pcm_len) { play_pos = 0; play_paused = 0; }
    if (playing) { audio_stop(); playing = 0; }
    serial_write("recorder: play ");
    serial_write_dec(pcm_len - play_pos);
    serial_write(" samples\n");
    int r = start_audio_from(play_pos);
    if (r <= 0) {
        if (r < 0) {
            scopy(status, (int)sizeof status, tr("recorder_no_sound"));
            serial_write("recorder: play failed\n");
        }
    } else {
        play_paused = 0;
        scopy(status, (int)sizeof status, tr("recorder_playing"));
    }
}

static void do_pause(void)
{
    if (rec_state == 1) {
        rec_state = 2;
        serial_write("recorder: recording pause ");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
        scopy(status, (int)sizeof status, tr("recorder_paused"));
        return;
    }
    if (rec_state == 2) {
        rec_state = 1;
        serial_write("recorder: recording resume ");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
        scopy(status, (int)sizeof status, tr("recorder_recording"));
        return;
    }
    if (playing) {
        int pos = audio_pcm16_pos();
        audio_stop();
        playing = 0;
        if (pos < 0) pos = 0;
        if ((unsigned)pos >= pcm_len) pos = 0;
        play_pos = (unsigned)pos;
        play_paused = 1;
        serial_write("recorder: pause ");
        serial_write_dec(play_pos);
        serial_write("/");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
        scopy(status, (int)sizeof status, tr("recorder_paused"));
        return;
    }
    if (play_paused) {
        serial_write("recorder: resume ");
        serial_write_dec(play_pos);
        serial_write("/");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
        do_play();
    }
}

static void do_save(void)
{
    if (pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_empty"));
        return;
    }
    char path[96];
    if (saved_path[0]) {
        scopy(path, (int)sizeof path, saved_path);
    } else {
        scopy(path, (int)sizeof path, "/tmp/enregistrement.wav");
        int n = 2;
        while (vfs_exists(path) && n < 100) {
            scopy(path, (int)sizeof path, "/tmp/enregistrement_");
            int k = (int)strlen(path);
            snum(path, (int)sizeof path, &k, (unsigned)n);
            path[k++] = '.'; path[k++] = 'w'; path[k++] = 'a'; path[k++] = 'v'; path[k] = '\0';
            n++;
        }
    }
    uint8_t hdr[44];
    uint32_t data = pcm_len;
    uint32_t riff = 36u + data;
    memcpy(hdr, "RIFF", 4); put_le32(hdr + 4, riff);
    memcpy(hdr + 8, "WAVEfmt ", 8); put_le32(hdr + 16, 16);
    put_le16(hdr + 20, 1); put_le16(hdr + 22, 1);
    put_le32(hdr + 24, REC_RATE); put_le32(hdr + 28, REC_RATE);
    put_le16(hdr + 32, 1); put_le16(hdr + 34, 8);
    memcpy(hdr + 36, "data", 4); put_le32(hdr + 40, data);
    memcpy(wav_buf, hdr, 44);
    memcpy(wav_buf + 44, pcm, pcm_len);
    if (state_save(path, wav_buf, (int)(44 + pcm_len)) != 0) {
        scopy(status, (int)sizeof status, tr("recorder_save_failed"));
        serial_write("recorder: save failed\n");
        return;
    }
    scopy(saved_path, (int)sizeof saved_path, path);
    serial_write("recorder: saved ");
    serial_write(path);
    serial_write(" ");
    serial_write_dec(44u + pcm_len);
    serial_write(" bytes\n");
    scopy(status, (int)sizeof status, tr("recorder_saved"));
    refresh_files();
    int f = find_file(path);
    if (f >= 0) sel_file = f;
    serial_write("recorder: files ");
    serial_write_dec((uint64_t)file_count);
    serial_write("\n");
}

static void begin_rename(void)
{
    if (file_count <= 0) {
        serial_write("recorder: no file to rename\n");
        return;
    }
    if (sel_file < 0 || sel_file >= file_count) sel_file = 0;
    const char *p = files[sel_file];
    const char *base = p;
    while (*p) { if (*p == '/') base = p + 1; p++; }
    name_len = 0;
    while (base[name_len] && base[name_len] != '.' && name_len < 40) {
        name_buf[name_len] = base[name_len];
        name_len++;
    }
    name_buf[name_len] = '\0';
    rename_active = 1;
    confirm_delete = 0;
    serial_write("recorder: rename prompt ");
    serial_write(files[sel_file]);
    serial_write("\n");
}

static void commit_rename(void)
{
    rename_active = 0;
    if (name_len == 0) {
        serial_write("recorder: rename cancelled\n");
        return;
    }
    char oldp[96], newp[96];
    scopy(oldp, (int)sizeof oldp, files[sel_file]);
    int n = 0;
    const char *pre = "/tmp/";
    while (*pre && n < 90) newp[n++] = *pre++;
    for (int i = 0; i < name_len && n < 90; i++) {
        char c = name_buf[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')
            newp[n++] = c;
        else
            newp[n++] = '_';
    }
    int four = n >= 4;
    if (four) {
        if (!(newp[n - 4] == '.' && (newp[n - 3] == 'w' || newp[n - 3] == 'W') &&
              (newp[n - 2] == 'a' || newp[n - 2] == 'A') &&
              (newp[n - 1] == 'v' || newp[n - 1] == 'V'))) four = 0;
    }
    if (!four) {
        newp[n++] = '.'; newp[n++] = 'w'; newp[n++] = 'a'; newp[n++] = 'v';
    }
    newp[n] = '\0';
    if (strcmp(oldp, newp) == 0) {
        serial_write("recorder: rename unchanged\n");
        return;
    }
    if (state_rename(oldp, newp) != 0) {
        serial_write("recorder: rename failed ");
        serial_write(oldp);
        serial_write(" -> ");
        serial_write(newp);
        serial_write("\n");
        scopy(status, (int)sizeof status, "Renommage impossible");
        return;
    }
    int was_current = strcmp(saved_path, oldp) == 0;
    serial_write("recorder: rename ");
    serial_write(oldp);
    serial_write(" -> ");
    serial_write(newp);
    serial_write("\n");
    refresh_files();
    int f = find_file(newp);
    if (f >= 0) sel_file = f;
    if (was_current) scopy(saved_path, (int)sizeof saved_path, newp);
    scopy(status, (int)sizeof status, "Fichier renomme");
}

static void confirm_delete_now(void)
{
    confirm_delete = 0;
    if (file_count <= 0 || sel_file < 0 || sel_file >= file_count) return;
    char path[96];
    scopy(path, (int)sizeof path, files[sel_file]);
    if (state_remove(path) != 0) {
        serial_write("recorder: delete failed ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    serial_write("recorder: delete ");
    serial_write(path);
    serial_write("\n");
    if (strcmp(saved_path, path) == 0) {
        saved_path[0] = '\0';
        pcm_len = 0;
        status[0] = '\0';
        if (playing) { audio_stop(); playing = 0; }
    }
    refresh_files();
    serial_write("recorder: files ");
    serial_write_dec((uint64_t)file_count);
    serial_write("\n");
    scopy(status, (int)sizeof status, "Enregistrement supprime");
}

void recorder_open(void)
{
    active = 1;
    rec_state = 0;
    pcm_len = 0;
    playing = 0;
    play_paused = 0;
    play_pos = 0;
    rename_active = 0;
    confirm_delete = 0;
    name_len = 0;
    status[0] = '\0';
    saved_path[0] = '\0';
    refresh_files();
    sel_file = 0;
    if (load_wav_path("/tmp/enregistrement.wav")) {
        set_recorded_status();
        serial_write("recorder: loaded /tmp/enregistrement.wav ");
        serial_write_dec(pcm_len);
        serial_write(" samples\n");
        int f = find_file("/tmp/enregistrement.wav");
        if (f >= 0) sel_file = f;
    }
    serial_write("recorder: files ");
    serial_write_dec((uint64_t)file_count);
    serial_write("\n");
    serial_write("recorder: opened\n");
}

int recorder_active(void) { return active; }
void recorder_close(void)
{
    if (!active) return;
    if (playing) { audio_stop(); playing = 0; }
    rec_state = 0;
    active = 0;
    serial_write("recorder: closed\n");
}

int recorder_wants_frame(void)
{
    return active && (rec_state == 1 || playing);
}

int recorder_tick(void)
{
    if (!active) return 0;
    if (rec_state == 1) {
        unsigned room = REC_MAX - pcm_len;
        if (room == 0) { finish_record(0); return 1; }
        unsigned want = room < REC_CHUNK ? room : REC_CHUNK;
        unsigned old_len = pcm_len;
        int n = audio_record_pcm(pcm + pcm_len, want, REC_RATE, REC_MS);
        if (n <= 0) { finish_record(1); return 1; }
        pcm_len += (unsigned)n;
        {
            unsigned sum = 0;
            int maxdev = 0;
            for (unsigned i = old_len; i < pcm_len; i++) {
                int d = (int)pcm[i] - 128;
                if (d < 0) d = -d;
                sum += (unsigned)d;
                if (d > maxdev) maxdev = d;
            }
            unsigned cnt = pcm_len - old_len;
            int lvl = cnt ? (int)((sum * 100u) / (cnt * 128u)) : 0;
            int pk = (maxdev * 100 + 64) / 128;
            if (maxdev > 0 && pk < 1) pk = 1;
            if (maxdev > 0 && lvl < 1) lvl = 1;
            mic_level = lvl;
            uint64_t now = timer_ticks();
            if (pk >= mic_peak || now >= mic_peak_until) {
                mic_peak = pk;
                mic_peak_until = now + 100;
            }
            serial_write("recorder: mic level ");
            serial_write_dec((uint64_t)mic_level);
            serial_write("% peak ");
            serial_write_dec((uint64_t)mic_peak);
            serial_write("%\n");
        }
        if (pcm_len >= REC_MAX) finish_record(0);
        return 1;
    }
    if (playing) {
        if (!audio_pcm16_poll()) {
            playing = 0;
            play_paused = 0;
            play_pos = 0;
            serial_write("recorder: played\n");
            scopy(status, (int)sizeof status, tr("recorder_played"));
            return 1;
        }
    }
    return 0;
}

void recorder_key(int ch)
{
    if (!active) return;
    if (confirm_delete) {
        if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y' || ch == '\n') {
            confirm_delete_now();
            return;
        }
        if (ch == 'n' || ch == 'N' || ch == 27) {
            serial_write("recorder: delete cancelled\n");
            confirm_delete = 0;
            return;
        }
        return;
    }
    if (rename_active) {
        if (ch == '\n') { commit_rename(); return; }
        if (ch == 27) {
            rename_active = 0;
            serial_write("recorder: rename cancelled\n");
            return;
        }
        if (ch == '\b' || ch == 127) {
            if (name_len > 0) name_buf[--name_len] = '\0';
            return;
        }
        if (ch >= 32 && ch < 127 && name_len < 40) {
            name_buf[name_len++] = (char)ch;
            name_buf[name_len] = '\0';
        }
        return;
    }
    if (ch == 'q' || ch == 'Q' || ch == 27) { recorder_close(); return; }
    if (ch == 'r' || ch == 'R') { start_record(); return; }
    if (ch == 'p' || ch == 'P') { do_play(); return; }
    if (ch == ' ') { do_pause(); return; }
    if (ch == 'a' || ch == 'A') { do_pause(); return; }
    if (ch == 's' || ch == 'S') { do_save(); return; }
    if (ch == 'n' || ch == 'N') { begin_rename(); return; }
    if (ch == 'd' || ch == 'D') {
        if (file_count <= 0) {
            serial_write("recorder: no file to delete\n");
            return;
        }
        if (sel_file < 0 || sel_file >= file_count) sel_file = 0;
        confirm_delete = 1;
        serial_write("recorder: confirm delete ");
        serial_write(files[sel_file]);
        serial_write("\n");
        return;
    }
    if (ch == 'j' || ch == 'J') {
        if (sel_file < file_count - 1) select_file(sel_file + 1);
        return;
    }
    if (ch == 'k' || ch == 'K') {
        if (sel_file > 0) select_file(sel_file - 1);
        return;
    }
}

void recorder_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)ww; (void)wh;
    if (confirm_delete) {
        int bx = wx + 120, by = wy + 150;
        if (my >= by + 120 && my < by + 150) {
            if (mx >= bx && mx < bx + 110) { confirm_delete_now(); return; }
            if (mx >= bx + 130 && mx < bx + 240) {
                serial_write("recorder: delete cancelled\n");
                confirm_delete = 0;
                return;
            }
        }
        return;
    }
    if (rename_active) return;
    if (my >= wy + 8 && my < wy + 36) {
        if (mx >= wx + 12 && mx < wx + 124) { start_record(); return; }
        if (mx >= wx + 132 && mx < wx + 244) { do_play(); return; }
        if (mx >= wx + 252 && mx < wx + 364) { do_save(); return; }
        if (mx >= wx + 372 && mx < wx + 484) { do_pause(); return; }
    }
    int lx = wx + ww - REC_LIST_W - 12, ly = wy + 62, lh = wh - 62 - 44;
    int btn_y = ly + lh - 32;
    if (mx >= lx && mx < lx + REC_LIST_W) {
        if (my >= btn_y && my < btn_y + 26) {
            if (mx >= lx + 4 && mx < lx + 78) {
                if (file_count > 0) {
                    serial_write("recorder: list play\n");
                    do_play();
                }
                return;
            }
            if (mx >= lx + 82 && mx < lx + 168) { begin_rename(); return; }
            if (mx >= lx + 172 && mx < lx + 268) {
                if (file_count > 0) {
                    confirm_delete = 1;
                    serial_write("recorder: confirm delete ");
                    serial_write(files[sel_file]);
                    serial_write("\n");
                }
                return;
            }
        }
        if (my >= ly + 28 && my < btn_y - 4) {
            int row = (my - (ly + 28)) / 34;
            if (row >= 0 && row < file_count) select_file(row);
        }
    }
}

void recorder_draw(int x, int y, int w, int h)
{
    if (!active) return;
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, w, h, w11_bg());

    /* Barre de commandes Fluent : memes zones de clic que l'ancien ruban. */
    gfx_fill(x, y, w, 46, w11_layer());
    w11_separator(x, y + 45, w);
    const char *labels[4];
    labels[0] = tr("recorder_record");
    labels[1] = tr("recorder_play");
    labels[2] = tr("recorder_save");
    labels[3] = tr("recorder_pause");
    int bx[4] = { 12, 132, 252, 372 };
    for (int i = 0; i < 4; i++) {
        int hot = mx >= x + bx[i] && mx < x + bx[i] + 112 && my >= y + 8 && my < y + 36;
        if (i == 0) {
            w11_box(x + bx[i], y + 8, 112, 28, 6,
                    hot ? gfx_rgb(0xD8, 0x36, 0x24) : gfx_rgb(0xC4, 0x2B, 0x1C),
                    gfx_rgb(0x8E, 0x1C, 0x12));
            int lw = gfx_text_ui_width(labels[0]);
            gfx_text_ui(x + bx[i] + (112 - lw) / 2, y + 15, labels[0], w11_white());
        } else {
            w11_button(x + bx[i], y + 8, 112, 28, labels[i], hot, 0, 1);
        }
    }
    int shx = x + 500;
    if (rec_state == 1) {
        gfx_round_rect(shx, y + 15, 8, 8, 4, gfx_rgb(0xC4, 0x2B, 0x1C));
        gfx_text_ui(shx + 14, y + 13, "REC", gfx_rgb(0xC4, 0x2B, 0x1C));
    } else if (rec_state == 2)
        gfx_text_ui(shx, y + 13, tr("recorder_paused_short"), w11_muted());
    else if (playing)
        gfx_text_ui(shx, y + 13, tr("recorder_playing"), gfx_rgb(0x0A, 0x7A, 0x3A));
    else if (play_paused)
        gfx_text_ui(shx, y + 13, tr("recorder_paused_short"), w11_muted());

    /* Panneau de forme d'onde a gauche. */
    int lx = x + w - REC_LIST_W - 12, ly = y + 62, lh = h - 62 - 44;
    int px = x + 12, py = y + 62, pw = lx - px - 8, ph = lh;
    if (pw < 40) pw = 40;
    if (ph < 40) ph = 40;
    w11_panel(px, py, pw, ph, 10);
    int mid = py + ph / 2;
    gfx_fill(px + 12, mid, pw - 24, 1, w11_border());
    if (pcm_len == 0) {
        gfx_text_ui(px + 16, py + 16, tr("recorder_empty"), w11_muted());
    } else {
        int cols = pw - 24;
        if (cols < 1) cols = 1;
        for (int c = 0; c < cols; c++) {
            unsigned i0 = (unsigned)((uint64_t)c * pcm_len / (unsigned)cols);
            unsigned i1 = (unsigned)((uint64_t)(c + 1) * pcm_len / (unsigned)cols);
            if (i1 <= i0) i1 = i0 + 1;
            if (i1 > pcm_len) i1 = pcm_len;
            int lo = 255, hi = 0;
            for (unsigned i = i0; i < i1; i++) {
                int v = pcm[i];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            int y0 = mid + ((lo - 128) * (ph / 2 - 14)) / 128;
            int y1 = mid + ((hi - 128) * (ph / 2 - 14)) / 128;
            if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
            if (y1 - y0 < 1) y1 = y0 + 1;
            if (y0 < py + 8) y0 = py + 8;
            if (y1 > py + ph - 8) y1 = py + ph - 8;
            gfx_fill(px + 12 + c, y0, 1, y1 - y0, w11_accent());
        }
    }

    /* Niveau du microphone avec temoin de crete. */
    {
        int my_y = py + ph - 30;
        int mbx = px + 56, mbw = pw - 136;
        if (mbw < 20) mbw = 20;
        gfx_text_ui(px + 16, my_y + 3, "Micro", w11_ink());
        w11_box(mbx, my_y, mbw, 14, 4, w11_track(), w11_border());
        int lw = (mic_level * (mbw - 4)) / 100;
        if (lw > mbw - 4) lw = mbw - 4;
        if (lw > 0) {
            uint32_t col = mic_level >= 85 ? gfx_rgb(0xC4, 0x2B, 0x1C) :
                           mic_level >= 60 ? gfx_rgb(0xD8, 0x84, 0x00) :
                                             gfx_rgb(0x0A, 0x7A, 0x3A);
            gfx_round_rect(mbx + 2, my_y + 2, lw, 10, 3, col);
        }
        int pxm = mbx + 2 + (mic_peak * (mbw - 5)) / 100;
        if (pxm >= mbx + mbw) pxm = mbx + mbw - 3;
        gfx_fill(pxm, my_y - 2, 2, 18, gfx_rgb(0xC4, 0x2B, 0x1C));
        char pbuf[24]; int pn = 0;
        const char *pre = "Pic ";
        while (*pre) pbuf[pn++] = *pre++;
        char t[8]; int tn = 0; int v = mic_peak;
        if (v == 0) t[tn++] = '0';
        while (v > 0) { t[tn++] = (char)('0' + v % 10); v /= 10; }
        while (tn > 0) pbuf[pn++] = t[--tn];
        pbuf[pn++] = '%'; pbuf[pn] = '\0';
        gfx_text_ui(mbx + mbw + 8, my_y + 2, pbuf, gfx_rgb(0xC4, 0x2B, 0x1C));
    }

    /* Liste des enregistrements a droite. */
    w11_panel(lx, ly, REC_LIST_W, lh, 10);
    gfx_text_ui_bold(lx + 12, ly + 10, "Enregistrements", w11_ink());
    gfx_fill(lx + 12, ly + 28, REC_LIST_W - 24, 1, w11_border());
    int list_rows = (lh - 28 - 42) / 34;
    if (list_rows < 1) list_rows = 1;
    for (int i = 0; i < file_count && i < list_rows; i++) {
        int ry = ly + 34 + i * 34;
        if (i == sel_file) {
            gfx_round_rect(lx + 6, ry - 2, REC_LIST_W - 12, 30, 6, w11_accent_soft());
            gfx_round_rect(lx + 8, ry + 4, 3, 18, 1, w11_accent());
        }
        const char *name = files[i];
        for (const char *p = files[i]; *p; p++) if (*p == '/') name = p + 1;
        char dur[24];
        fmt_duration(dur, (int)sizeof dur, file_sizes[i]);
        int dw = gfx_text_ui_width(dur);
        int nmax = REC_LIST_W - 28 - dw - 8;
        if (nmax < 40) nmax = 40;
        gfx_text_ui_ellipsis(lx + 14, ry, name, nmax, w11_ink());
        gfx_text_ui(lx + REC_LIST_W - 10 - dw, ry, dur, w11_muted());
        gfx_text_ui(lx + 14, ry + 15, file_dates[i], w11_muted());
    }
    if (file_count == 0)
        gfx_text_ui(lx + 14, ly + 40, "Aucun fichier WAV", w11_muted());
    int btn_y = ly + lh - 32;
    w11_button(lx + 4, btn_y, 74, 26, tr("recorder_listen"),
               mx >= lx + 4 && mx < lx + 78 && my >= btn_y && my < btn_y + 26, 0, 1);
    w11_button(lx + 82, btn_y, 86, 26, tr("recorder_rename"),
               mx >= lx + 82 && mx < lx + 168 && my >= btn_y && my < btn_y + 26, 0, 1);
    {
        int dhot = mx >= lx + 172 && mx < lx + 268 && my >= btn_y && my < btn_y + 26;
        w11_box(lx + 172, btn_y, 96, 26, 5,
                dhot ? gfx_rgb(0xD8, 0x36, 0x24) : gfx_rgb(0xC4, 0x2B, 0x1C),
                gfx_rgb(0x8E, 0x1C, 0x12));
        int dw = gfx_text_ui_width(tr("recorder_delete"));
        gfx_text_ui(lx + 172 + (96 - dw) / 2, btn_y + 6, tr("recorder_delete"), w11_white());
    }

    /* Barre d'etat. */
    gfx_fill(x, y + h - 38, w, 38, w11_layer());
    w11_separator(x, y + h - 38, w);
    if (rename_active) {
        char prompt[96];
        int n = 0;
        const char *pre = "Nouveau nom : ";
        while (pre[n] && n < 90) { prompt[n] = pre[n]; n++; }
        for (int i = 0; i < name_len && n < 92; i++) prompt[n++] = name_buf[i];
        prompt[n++] = '_'; prompt[n] = '\0';
        gfx_text_ui_ellipsis(x + 12, y + h - 28, prompt, w - 24, w11_ink());
        gfx_text_ui(x + 12, y + h - 14, "Entree = valider   Echap = annuler", w11_muted());
    } else {
        gfx_text_ui_ellipsis(x + 12, y + h - 28, status, w - 24, w11_ink());
        if (saved_path[0])
            gfx_text_ui_ellipsis(x + 12, y + h - 14, saved_path, w - 24, w11_muted());
    }

    if (confirm_delete && file_count > 0) {
        int dx = x + 120, dy = y + 150;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 90);
        w11_panel(dx, dy, 380, 170, 10);
        gfx_text_ui_bold(dx + 18, dy + 16, "Supprimer cet enregistrement ?", w11_ink());
        gfx_text_ui_ellipsis(dx + 18, dy + 46, files[sel_file], 340, w11_muted());
        gfx_text_ui(dx + 18, dy + 70, "Cette action est definitive.", w11_muted());
        w11_box(dx + 18, dy + 120, 110, 30, 5, gfx_rgb(0xC4, 0x2B, 0x1C), gfx_rgb(0x8E, 0x1C, 0x12));
        int lw = gfx_text_ui_width("Oui (O)");
        gfx_text_ui(dx + 18 + (110 - lw) / 2, dy + 128, "Oui (O)", w11_white());
        int nh = mx >= dx + 148 && mx < dx + 258 && my >= dy + 120 && my < dy + 150;
        w11_button(dx + 148, dy + 120, 110, 30, "Non (N)", nh, 0, 1);
    }
}
