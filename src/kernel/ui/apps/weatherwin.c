/* WindClone — Météo.
 *
 * A real network weather window: it fetches an Open-Meteo JSON forecast over
 * the kernel's HTTPS stack (net_start_https, DNS + TLS 1.2), parses current
 * conditions (temperature, wind, humidity, WMO code) and three daily cards
 * (date, min, max, condition), and stays honest offline: no lease, refused
 * request, timeout or a bad body all produce a clear offline state with a
 * working Retry button. The URL can be overridden with a "weather.url" file
 * in the VFS, which is how the test harness points it at a local TLS server.
 */
#include <stdint.h>
#include <stddef.h>
#include "weatherwin.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "timer.h"
#include "net.h"
#include "wcabi.h"
#include "state.h"
#include "settings.h"
#include "win11.h"
#include "mouse.h"

#define WX_GEO_BASE \
    "https://geocoding-api.open-meteo.com/v1/search?name="
#define WX_FORECAST_BASE \
    "https://api.open-meteo.com/v1/forecast?latitude="
#define WX_FORECAST_TAIL \
    "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,weather_code" \
    "&daily=temperature_2m_max,temperature_2m_min,weather_code" \
    "&timezone=auto&forecast_days=3"

#define WX_DEST "net/weather.json"
#define WX_GEO_DEST "net/weather-geo.json"

static int active;
static int state;                 /* 0 idle 1 fetching 2 ready 3 offline */
static char url[384];
static char geo_url[256];
static char w_city[64];
static int  use_direct_url;
static uint64_t fetch_t0;
static int fetch_done_logged;

static char w_temp[12];
static char w_wind[12];
static char w_hum[12];
static int  w_code;
static int  w_days;
static char d_date[3][12];
static char d_max[3][12];
static char d_min[3][12];
static int  d_code[3];
static char w_updated[16];
static char w_source[24];
static char w_error[96];
static char status[128];
static int w_dirty = 1;
static int wx_tab = 0;            /* 0 meteo, 1 actualites */

#define WX_FAV_MAX 5
static char fav[WX_FAV_MAX][48];
static int  fav_n;
static int  fav_active;
static int  search_active;
static char search_buf[48];
static int  search_len;
static void start_fetch(void);
static void switch_fav(int idx);

static void wcopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void strip(char *s)
{
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\r' || s[n - 1] == '\n' ||
                     s[n - 1] == '\t')) s[--n] = '\0';
    int i = 0;
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n') i++;
    if (i) {
        int j = 0;
        while (s[i]) s[j++] = s[i++];
        s[j] = '\0';
    }
}

static int read_small(const char *path, char *buf, int cap)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0;
    for (;;) {
        if (n >= cap - 1) break;
        int64_t r = vfs_read((int)fd, buf + n, (uint64_t)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    buf[n] = '\0';
    return n;
}

static int append_str(char *dst, int pos, int cap, const char *src)
{
    while (src && *src && pos < cap - 1) dst[pos++] = *src++;
    dst[pos] = '\0';
    return pos;
}

static void build_geo_url(const char *city)
{
    int n = append_str(geo_url, 0, sizeof geo_url, WX_GEO_BASE);
    for (int i = 0; city[i] && n < (int)sizeof geo_url - 16; i++) {
        unsigned char c = (unsigned char)city[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            geo_url[n++] = (char)c;
        } else if (c == ' ') {
            geo_url[n++] = '%'; geo_url[n++] = '2'; geo_url[n++] = '0';
        } else {
            static const char hex[] = "0123456789ABCDEF";
            geo_url[n++] = '%'; geo_url[n++] = hex[c >> 4]; geo_url[n++] = hex[c & 15];
        }
    }
    append_str(geo_url, n, sizeof geo_url,
               "&count=1&language=fr&format=json");
}

static int fav_find(const char *name)
{
    for (int i = 0; i < fav_n; i++)
        if (strcmp(fav[i], name) == 0) return i;
    return -1;
}

static void fav_save(void)
{
    char buf[768];
    int n = 0;
    const char *ap = "active=";
    for (int i = 0; ap[i] && n < 760; i++) buf[n++] = ap[i];
    if (fav_n > 0 && fav_active >= 0 && fav_active < fav_n) {
        for (int i = 0; fav[fav_active][i] && n < 760; i++) buf[n++] = fav[fav_active][i];
    }
    buf[n++] = '\n';
    for (int k = 0; k < fav_n; k++) {
        const char *cp = "city=";
        for (int i = 0; cp[i] && n < 760; i++) buf[n++] = cp[i];
        for (int i = 0; fav[k][i] && n < 760; i++) buf[n++] = fav[k][i];
        buf[n++] = '\n';
    }
    state_save("/weather.ini", buf, n);
}

static void fav_log(void)
{
    serial_write("weather: cities ");
    serial_write_dec((uint64_t)fav_n);
    serial_write(" active=");
    if (fav_n > 0 && fav_active >= 0 && fav_active < fav_n) serial_write(fav[fav_active]);
    else serial_write("-");
    serial_write("\n");
}

static void fav_add_raw(const char *name)
{
    if (fav_n >= WX_FAV_MAX || !name || !name[0]) return;
    char t[48]; int n = 0;
    for (int i = 0; name[i] && n < 47; i++) {
        char c = name[i];
        if (c == '\r' || c == '\n' || c == '\t') continue;
        t[n++] = c;
    }
    t[n] = '\0';
    while (n > 0 && t[n - 1] == ' ') t[--n] = '\0';
    int i = 0; while (t[i] == ' ') i++;
    if (!t[i]) return;
    if (fav_find(t + i) >= 0) return;
    wcopy(fav[fav_n], (int)sizeof fav[fav_n], t + i);
    fav_n++;
}

static void fav_load(void)
{
    char buf[512];
    char active[48]; active[0] = '\0';
    fav_n = 0; fav_active = 0;
    int n = state_load("/weather.ini", buf, (int)sizeof buf);
    if (n > 0) {
        int p = 0;
        while (p < n) {
            int e = p;
            while (e < n && buf[e] != '\n') e++;
            char line[64]; int len = e - p;
            if (len > 62) len = 62;
            for (int i = 0; i < len; i++) line[i] = buf[p + i];
            line[len] = '\0';
            if (strncmp(line, "active=", 7) == 0) wcopy(active, (int)sizeof active, line + 7);
            else if (strncmp(line, "city=", 5) == 0) fav_add_raw(line + 5);
            p = e;
            while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
        }
    }
    if (fav_n == 0) {
        static char tmp[128];
        int got = read_small("weather.city", tmp, (int)sizeof tmp);
        if (got > 0) {
            strip(tmp);
            fav_add_raw(tmp[0] ? tmp : "Lille");
        } else {
            fav_add_raw("Lille");
        }
    }
    if (active[0]) {
        int f = fav_find(active);
        if (f >= 0) fav_active = f;
    }
    if (fav_active < 0 || fav_active >= fav_n) fav_active = 0;
    if (settings_weather_city_chosen()) {
        const char *sc = settings_weather_city();
        int si = fav_find(sc);
        if (si < 0 && fav_n < WX_FAV_MAX) { fav_add_raw(sc); si = fav_find(sc); }
        if (si >= 0) {
            fav_active = si;
            serial_write("weather: city from settings ");
            serial_write(sc);
            serial_write("\n");
        }
    }
}

static void load_url(void)
{
    static char tmp[512];
    use_direct_url = 0;
    if (fav_n > 0 && fav_active >= 0 && fav_active < fav_n)
        wcopy(w_city, sizeof w_city, fav[fav_active]);
    else
        wcopy(w_city, sizeof w_city, "Lille, France");
    int n = read_small("weather.url", tmp, (int)sizeof tmp);
    if (n > 0) {
        strip(tmp);
        if (tmp[0]) {
            use_direct_url = 1;
            wcopy(url, sizeof url, tmp);
            serial_write("weather: local url ");
            serial_write(url);
            serial_write("\n");
            return;
        }
    }
    char city[48];
    if (fav_n > 0 && fav_active >= 0 && fav_active < fav_n)
        wcopy(city, sizeof city, fav[fav_active]);
    else
        wcopy(city, sizeof city, "Lille");
    build_geo_url(city);
    serial_write("weather: place query ");
    serial_write(city);
    serial_write("\n");
}

/* --- tiny JSON field extraction (Open-Meteo shape only) ---------------- */
static const char *find_sub(const char *hay, const char *needle, const char *end)
{
    int nl = (int)strlen(needle);
    for (const char *p = hay; p < end && *p; p++) {
        if (p + nl > end) break;
        int k = 0;
        while (k < nl && p[k] == needle[k]) k++;
        if (k == nl) return p;
    }
    return 0;
}

static int token_after(const char *obj, const char *end, const char *key,
                       char *out, int cap)
{
    char pat[64];
    int n = 0;
    while (key[n] && n < 50) { pat[n] = key[n]; n++; }
    pat[n++] = '"'; pat[n++] = ':'; pat[n] = '\0';
    const char *p = find_sub(obj, pat, end);
    if (!p) return 0;
    p += n;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    int o = 0;
    if (*p == '"') {
        p++;
        while (p < end && *p != '"' && o < cap - 1) out[o++] = *p++;
    } else {
        while (p < end && *p != ',' && *p != '}' && *p != ']' &&
               *p != ' ' && *p != '\n' && *p != '\r' && o < cap - 1)
            out[o++] = *p++;
    }
    out[o] = '\0';
    return o > 0;
}

static int array_after(const char *obj, const char *end, const char *key,
                       char out[][12], int rows, int is_string)
{
    char pat[48];
    int n = 0;
    while (key[n] && n < 36) { pat[n] = key[n]; n++; }
    pat[n++] = '"'; pat[n++] = ':'; pat[n++] = '['; pat[n] = '\0';
    const char *p = find_sub(obj, pat, end);
    if (!p) return 0;
    p += n;
    int got = 0;
    while (p < end && got < rows) {
        while (p < end && (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' ||
                           *p == '\t')) p++;
        if (p >= end || *p == ']') break;
        int o = 0;
        if (*p == '"') {
            p++;
            while (p < end && *p != '"' && o < 11) out[got][o++] = *p++;
            if (p < end && *p == '"') p++;
        } else {
            while (p < end && *p != ',' && *p != ']' && *p != ' ' &&
                   o < 11) out[got][o++] = *p++;
        }
        out[got][o] = '\0';
        if (o == 0) break;
        got++;
        if (!is_string) continue;
    }
    return got;
}

static int parse_weather(const char *js, int len)
{
    const char *end = js + len;
    const char *cur = find_sub(js, "\"current\":{", end);
    const char *daily = find_sub(js, "\"daily\":{", end);
    if (!cur || !daily) return 0;
    const char *cur_end = daily;
    if (!token_after(cur, cur_end, "temperature_2m", w_temp, sizeof w_temp)) return 0;
    if (!token_after(cur, cur_end, "relative_humidity_2m", w_hum, sizeof w_hum)) w_hum[0] = '\0';
    if (!token_after(cur, cur_end, "wind_speed_10m", w_wind, sizeof w_wind)) w_wind[0] = '\0';
    char codebuf[8];
    if (!token_after(cur, cur_end, "weather_code", codebuf, sizeof codebuf)) codebuf[0] = '\0';
    w_code = 0;
    for (const char *p = codebuf; *p; p++)
        if (*p >= '0' && *p <= '9') w_code = w_code * 10 + (*p - '0');
    token_after(cur, cur_end, "time", w_updated, sizeof w_updated);

    w_days = array_after(daily, end, "time", d_date, 3, 1);
    int nmax = array_after(daily, end, "temperature_2m_max", d_max, 3, 0);
    int nmin = array_after(daily, end, "temperature_2m_min", d_min, 3, 0);
    w_days = w_days < nmax ? w_days : nmax;
    w_days = w_days < nmin ? w_days : nmin;
    if (w_days < 1) return 0;
    return 1;
}

/* The WMO weather code parser needs integers, so do that array separately. */
static int parse_codes(const char *js, int len)
{
    const char *end = js + len;
    const char *daily = find_sub(js, "\"daily\":{", end);
    if (!daily) return 0;
    char pat[] = "\"weather_code\":[";
    const char *p = find_sub(daily, pat, end);
    if (!p) return 0;
    p += (int)strlen(pat);
    int got = 0;
    while (p < end && got < 3) {
        while (p < end && (*p == ' ' || *p == ',')) p++;
        if (p >= end || *p == ']') break;
        int v = 0, any = 0;
        while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
        if (!any) break;
        d_code[got++] = v;
    }
    return got;
}

static const char *code_text(int c)
{
    if (c == 0) return tr("weather_clear");
    if (c == 1 || c == 2) return tr("weather_partly");
    if (c == 3) return tr("weather_overcast");
    if (c == 45 || c == 48) return tr("weather_fog");
    if (c >= 51 && c <= 57) return tr("weather_drizzle");
    if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return tr("weather_rain");
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return tr("weather_snow");
    if (c >= 95) return tr("weather_thunder");
    return tr("weather_unknown");
}

/* Coherence des previsions : dates AAAA-MM-JJ valides et strictement
 * croissantes, min <= max, code WMO connu. Refuse une journee incoherente
 * plutot que d'afficher n'importe quoi. */
static int wx_temp_tenths(const char *s, int *out)
{
    int sign = 1, v = 0, any = 0;
    if (!s) return 0;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; any = 1; if (v > 9999) return 0; }
    if (!any) return 0;
    int frac = 0;
    if (*s == '.') {
        s++;
        if (*s >= '0' && *s <= '9') { frac = *s - '0'; s++; }
    }
    if (*s) return 0;
    *out = sign * (v * 10 + frac);
    return 1;
}

static int wx_date_ok(const char *d)
{
    if (!d) return 0;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) { if (d[i] != '-') return 0; }
        else if (d[i] < '0' || d[i] > '9') return 0;
    }
    if (d[10]) return 0;
    int y = (d[0]-'0')*1000 + (d[1]-'0')*100 + (d[2]-'0')*10 + (d[3]-'0');
    int m = (d[5]-'0')*10 + (d[6]-'0');
    int day = (d[8]-'0')*10 + (d[9]-'0');
    if (y < 1970 || y > 2100 || m < 1 || m > 12 || day < 1) return 0;
    static const int mdays[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    int lim = mdays[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) lim = 29;
    return day <= lim;
}

static int wx_code_ok(int c)
{
    if (c == 0 || c == 1 || c == 2 || c == 3 || c == 45 || c == 48) return 1;
    if (c >= 51 && c <= 57) return 1;
    if (c >= 61 && c <= 67) return 1;
    if (c >= 71 && c <= 77) return 1;
    if (c >= 80 && c <= 86) return 1;
    if (c == 95 || c == 96 || c == 99) return 1;
    return 0;
}

static int wx_forecast_valid(int days)
{
    if (days < 1) return 0;
    char prev[12]; prev[0] = '\0';
    for (int i = 0; i < days; i++) {
        int mn, mx;
        if (!wx_date_ok(d_date[i])) {
            serial_write("weather: forecast check invalid day=");
            serial_write_dec((uint64_t)i); serial_write(" reason=date\n");
            return 0;
        }
        if (prev[0] && strcmp(d_date[i], prev) <= 0) {
            serial_write("weather: forecast check invalid day=");
            serial_write_dec((uint64_t)i); serial_write(" reason=order\n");
            return 0;
        }
        if (!wx_temp_tenths(d_min[i], &mn) || !wx_temp_tenths(d_max[i], &mx)) {
            serial_write("weather: forecast check invalid day=");
            serial_write_dec((uint64_t)i); serial_write(" reason=temp\n");
            return 0;
        }
        if (mn > mx) {
            serial_write("weather: forecast check invalid day=");
            serial_write_dec((uint64_t)i); serial_write(" reason=min_gt_max\n");
            return 0;
        }
        if (!wx_code_ok(d_code[i])) {
            serial_write("weather: forecast check invalid day=");
            serial_write_dec((uint64_t)i); serial_write(" reason=code\n");
            return 0;
        }
        wcopy(prev, sizeof prev, d_date[i]);
    }
    serial_write("weather: forecast check ok days=");
    serial_write_dec((uint64_t)days);
    serial_write("\n");
    return 1;
}

static int parse_file(void)
{
    static char body[8192];
    int n = read_small(WX_DEST, body, (int)sizeof body);
    if (n <= 0) return 0;
    if (!parse_weather(body, n)) return 0;
    int codes = parse_codes(body, n);
    for (int i = codes; i < w_days && i < 3; i++) d_code[i] = 0;
    if (!wx_forecast_valid(w_days)) return 0;
    return 1;
}

/* Open-Meteo geocoding response: results[0] carries name, country, lat, lon.
 * The forecast URL is built from those coordinates and the displayed city is
 * the name returned by the HTTP service, never a hard-coded label. */
static int parse_geo_file(void)
{
    static char body[4096];
    int n = read_small(WX_GEO_DEST, body, (int)sizeof body);
    if (n <= 0) return 0;
    const char *end = body + n;
    const char *res = find_sub(body, "\"results\":[", end);
    if (!res) return 0;
    char name[40], country[40], lat[24], lon[24];
    if (!token_after(res, end, "name", name, sizeof name)) return 0;
    if (!token_after(res, end, "latitude", lat, sizeof lat)) return 0;
    if (!token_after(res, end, "longitude", lon, sizeof lon)) return 0;
    country[0] = '\0';
    token_after(res, end, "country", country, sizeof country);
    int c = 0;
    for (int i = 0; name[i] && c < (int)sizeof w_city - 3; i++) w_city[c++] = name[i];
    if (country[0]) {
        if (c < (int)sizeof w_city - 2) w_city[c++] = ',';
        if (c < (int)sizeof w_city - 2) w_city[c++] = ' ';
        for (int i = 0; country[i] && c < (int)sizeof w_city - 1; i++)
            w_city[c++] = country[i];
    }
    w_city[c] = '\0';
    int u = append_str(url, 0, sizeof url, WX_FORECAST_BASE);
    u = append_str(url, u, sizeof url, lat);
    u = append_str(url, u, sizeof url, "&longitude=");
    u = append_str(url, u, sizeof url, lon);
    append_str(url, u, sizeof url, WX_FORECAST_TAIL);
    return 1;
}

static void clear_weather_data(void)
{
    w_days = 0;
    w_temp[0] = w_wind[0] = w_hum[0] = w_error[0] = '\0';
    w_code = 0;
    w_updated[0] = '\0';
}

/* Last successful reading, persisted per city so an offline attempt still
 * shows the last known temperature and conditions. */
#define WX_CACHE "weather-cache.ini"
static int wx_append(char *b, int n, int cap, const char *t)
{
    while (t && *t && n < cap - 1) b[n++] = *t++;
    b[n] = '\0';
    return n;
}
static void cache_save(void)
{
    char b[512];
    int n = 0;
    const char *ck = (fav_n > 0 && fav_active >= 0 && fav_active < fav_n) ? fav[fav_active] : w_city;
    n = wx_append(b, n, sizeof b, "city=");
    n = wx_append(b, n, sizeof b, ck);
    n = wx_append(b, n, sizeof b, "\ntemp=");
    n = wx_append(b, n, sizeof b, w_temp);
    n = wx_append(b, n, sizeof b, "\nhum=");
    n = wx_append(b, n, sizeof b, w_hum);
    n = wx_append(b, n, sizeof b, "\nwind=");
    n = wx_append(b, n, sizeof b, w_wind);
    n = wx_append(b, n, sizeof b, "\nupdated=");
    n = wx_append(b, n, sizeof b, w_updated);
    char cb[16]; int cn = 0; int v = w_code;
    if (v == 0) cb[cn++] = '0';
    else { char t[12]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) cb[cn++] = t[--ti]; }
    cb[cn] = '\0';
    n = wx_append(b, n, sizeof b, "\ncode=");
    n = wx_append(b, n, sizeof b, cb);
    for (int i = 0; i < w_days && i < 3; i++) {
        n = wx_append(b, n, sizeof b, "\nday");
        char db[4]; db[0] = (char)('0' + i); db[1] = '='; db[2] = '\0';
        n = wx_append(b, n, sizeof b, db);
        n = wx_append(b, n, sizeof b, d_date[i]);
        n = wx_append(b, n, sizeof b, "|");
        n = wx_append(b, n, sizeof b, d_min[i]);
        n = wx_append(b, n, sizeof b, "|");
        n = wx_append(b, n, sizeof b, d_max[i]);
        n = wx_append(b, n, sizeof b, "|");
        int v2 = d_code[i];
        char nb[8]; int nn = 0;
        if (v2 == 0) nb[nn++] = '0';
        else { char t[8]; int ti = 0; while (v2 > 0) { t[ti++] = (char)('0' + v2 % 10); v2 /= 10; } while (ti > 0) nb[nn++] = t[--ti]; }
        nb[nn] = '\0';
        n = wx_append(b, n, sizeof b, nb);
    }
    n = wx_append(b, n, sizeof b, "\n");
    state_save("/" WX_CACHE, b, n);
    serial_write("weather: cache saved city=");
    serial_write(w_city);
    serial_write(" temp=");
    serial_write(w_temp);
    serial_write(" days=");
    serial_write_dec((uint64_t)w_days);
    serial_write("\n");
}
static int cache_load(const char *city)
{
    char b[768];
    int n = state_load("/" WX_CACHE, b, (int)sizeof b - 1);
    if (n <= 0) return 0;
    b[n] = '\0';
    char cc[48], tt[12], hh[12], ww[12], uu[16], cod[8];
    cc[0] = tt[0] = hh[0] = ww[0] = uu[0] = cod[0] = '\0';
    char cday_date[3][12], cday_min[3][12], cday_max[3][12];
    int cday_code[3];
    int cday_n = 0;
    for (int i = 0; i < 3; i++) {
        cday_date[i][0] = cday_min[i][0] = cday_max[i][0] = '\0';
        cday_code[i] = -1;
    }
    int p = 0;
    while (p < n) {
        int e = p; while (e < n && b[e] != '\n') e++;
        char line[64]; int len = e - p; if (len > 62) len = 62;
        for (int i = 0; i < len; i++) line[i] = b[p + i];
        line[len] = '\0';
        if (strncmp(line, "city=", 5) == 0) wcopy(cc, sizeof cc, line + 5);
        else if (strncmp(line, "temp=", 5) == 0) wcopy(tt, sizeof tt, line + 5);
        else if (strncmp(line, "hum=", 4) == 0) wcopy(hh, sizeof hh, line + 4);
        else if (strncmp(line, "wind=", 5) == 0) wcopy(ww, sizeof ww, line + 5);
        else if (strncmp(line, "updated=", 8) == 0) wcopy(uu, sizeof uu, line + 8);
        else if (strncmp(line, "code=", 5) == 0) wcopy(cod, sizeof cod, line + 5);
        else if (strncmp(line, "day", 3) == 0 && line[3] >= '0' && line[3] <= '2' && line[4] == '=') {
            int di = line[3] - '0';
            const char *f = line + 5;
            const char *s1 = f; while (*s1 && *s1 != '|') s1++;
            const char *s2 = (*s1 == '|') ? s1 + 1 : s1; while (*s2 && *s2 != '|') s2++;
            const char *s3 = (*s2 == '|') ? s2 + 1 : s2; while (*s3 && *s3 != '|') s3++;
            const char *s4 = (*s3 == '|') ? s3 + 1 : s3;
            if (*s1 == '|' && *s2 == '|' && *s3 == '|') {
                int l1 = (int)(s1 - f);
                if (l1 > 11) l1 = 11;
                for (int i = 0; i < l1; i++) { cday_date[di][i] = f[i]; }
                cday_date[di][l1] = '\0';
                int l2 = (int)(s2 - s1 - 1);
                if (l2 > 11) l2 = 11;
                for (int i = 0; i < l2; i++) { cday_min[di][i] = s1[1 + i]; }
                cday_min[di][l2] = '\0';
                int l3 = (int)(s3 - s2 - 1);
                if (l3 > 11) l3 = 11;
                for (int i = 0; i < l3; i++) { cday_max[di][i] = s2[1 + i]; }
                cday_max[di][l3] = '\0';
                int cv = 0, any = 0;
                for (const char *q = s4; *q && *q != '|' && *q != '\n'; q++) {
                    if (*q >= '0' && *q <= '9') { cv = cv * 10 + (*q - '0'); any = 1; }
                }
                cday_code[di] = any ? cv : -1;
            }
        }
        p = e;
        while (p < n && (b[p] == '\n' || b[p] == '\r')) p++;
    }
    if (strcmp(cc, city) != 0 || tt[0] == '\0') return 0;
    wcopy(w_temp, sizeof w_temp, tt);
    wcopy(w_hum, sizeof w_hum, hh);
    wcopy(w_wind, sizeof w_wind, ww);
    wcopy(w_updated, sizeof w_updated, uu);
    w_code = 0;
    for (const char *q = cod; *q; q++) if (*q >= '0' && *q <= '9') w_code = w_code * 10 + (*q - '0');
    w_days = 0;
    int di = 0;
    for (int i = 0; i < 3; i++) {
        if (!cday_date[i][0]) continue;
        int mn, mx;
        if (!wx_date_ok(cday_date[i]) || !wx_temp_tenths(cday_min[i], &mn) ||
            !wx_temp_tenths(cday_max[i], &mx) || mn > mx || !wx_code_ok(cday_code[i])) {
            serial_write("weather: cache forecast discarded day=");
            serial_write_dec((uint64_t)i);
            serial_write("\n");
            continue;
        }
        wcopy(d_date[di], sizeof d_date[di], cday_date[i]);
        wcopy(d_min[di], sizeof d_min[di], cday_min[i]);
        wcopy(d_max[di], sizeof d_max[di], cday_max[i]);
        d_code[di] = cday_code[i];
        di++;
    }
    w_days = di;
    (void)cday_n;
    serial_write("weather: cache loaded city=");
    serial_write(city);
    serial_write(" temp=");
    serial_write(w_temp);
    serial_write(" days=");
    serial_write_dec((uint64_t)w_days);
    serial_write("\n");
    return 1;
}

static void switch_fav(int idx)
{
    if (idx < 0 || idx >= fav_n) return;
    fav_active = idx;
    fav_save();
    serial_write("weather: active ");
    serial_write(fav[fav_active]);
    serial_write("\n");
    fav_log();
    clear_weather_data();
    state = 0;
    wcopy(w_city, sizeof w_city, fav[fav_active]);
    cache_load(w_city);
    w_dirty = 1;
    load_url();
    start_fetch();
}

static void delete_active_fav(void)
{
    if (fav_n <= 0) {
        serial_write("weather: no city to delete\n");
        return;
    }
    char removed[48];
    wcopy(removed, (int)sizeof removed, fav[fav_active]);
    serial_write("weather: delete ");
    serial_write(removed);
    serial_write("\n");
    for (int i = fav_active; i < fav_n - 1; i++)
        wcopy(fav[i], (int)sizeof fav[i], fav[i + 1]);
    fav_n--;
    if (fav_n == 0) {
        fav_active = 0;
        w_city[0] = '\0';
        clear_weather_data();
        state = 0;
        status[0] = '\0';
        fav_save();
        fav_log();
        w_dirty = 1;
        return;
    }
    if (fav_active >= fav_n) fav_active = fav_n - 1;
    fav_save();
    switch_fav(fav_active);
}

static void begin_search(void)
{
    search_active = 1;
    search_len = 0;
    search_buf[0] = '\0';
    serial_write("weather: add prompt\n");
    w_dirty = 1;
}

static void apply_search(void)
{
    char name[48]; int n = 0;
    while (search_len > 0 && search_buf[search_len - 1] == ' ') search_len--;
    int i = 0; while (i < search_len && search_buf[i] == ' ') i++;
    for (; i < search_len && n < 47; i++) name[n++] = search_buf[i];
    name[n] = '\0';
    search_active = 0;
    if (!name[0]) {
        serial_write("weather: add cancelled\n");
        return;
    }
    int f = fav_find(name);
    if (f >= 0) {
        switch_fav(f);
        return;
    }
    if (fav_n >= WX_FAV_MAX) {
        serial_write("weather: cities full\n");
        return;
    }
    fav_add_raw(name);
    f = fav_find(name);
    serial_write("weather: add ");
    serial_write(name);
    serial_write("\n");
    if (f >= 0) switch_fav(f);
}

static void set_offline(const char *why, const char *detail)
{
    state = 3;
    wcopy(w_error, sizeof w_error, tr(why));
    wcopy(status, sizeof status, tr("weather_offline"));
    serial_write("weather: offline ");
    serial_write(why);
    if (detail && detail[0]) {
        serial_write(" ");
        serial_write(detail);
    }
    serial_write("\n");
    w_dirty = 1;
}

static void start_fetch(void)
{
    if (!net_resolved()) {
        set_offline("weather_offline_net", "");
        return;
    }
    if (net_fetch_busy()) {
        set_offline("weather_offline_busy", "");
        return;
    }
    if (!use_direct_url) {
        if (!net_start_https(geo_url, WX_GEO_DEST)) {
            set_offline("weather_offline_busy", "");
            return;
        }
        state = 4;
        fetch_t0 = timer_ticks();
        fetch_done_logged = 0;
        wcopy(status, sizeof status, tr("weather_loading"));
        serial_write("weather: fetch ");
        serial_write(geo_url);
        serial_write("\n");
        w_dirty = 1;
        return;
    }
    if (!net_start_https(url, WX_DEST)) {
        set_offline("weather_offline_busy", "");
        return;
    }
    state = 1;
    fetch_t0 = timer_ticks();
    fetch_done_logged = 0;
    wcopy(status, sizeof status, tr("weather_loading"));
    serial_write("weather: fetch ");
    serial_write(url);
    serial_write("\n");
    w_dirty = 1;
}

void weatherwin_open(void)
{
    active = 1;
    state = 0;
    w_days = 0;
    w_temp[0] = w_wind[0] = w_hum[0] = w_error[0] = '\0';
    wcopy(w_source, sizeof w_source, "Open-Meteo");
    search_active = 0; search_len = 0; search_buf[0] = '\0';
    fav_load();
    load_url();
    cache_load(w_city);
    w_dirty = 1;
    serial_write("weather: opened\n");
    fav_log();
    start_fetch();
}

int weatherwin_active(void) { return active; }
int weatherwin_wants_frame(void) { return active && (state == 1 || state == 4); }

void weatherwin_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("weather: closed\n");
}

int weatherwin_tick(void)
{
    if (!active || (state != 1 && state != 4)) return 0;
    int t = (int)timer_ticks();
    if (net_fetch_busy()) {
        if (t - (int)fetch_t0 > 4500) {
            set_offline("weather_offline_timeout", "");
            return 1;
        }
        return 0;
    }
    if (state == 4) {
        if (!parse_geo_file()) {
            set_offline("weather_offline_data", "");
            return 1;
        }
        serial_write("weather: place ");
        serial_write(w_city);
        serial_write("\n");
        if (!net_start_https(url, WX_DEST)) {
            set_offline("weather_offline_busy", "");
            return 1;
        }
        state = 1;
        fetch_t0 = timer_ticks();
        serial_write("weather: fetch ");
        serial_write(url);
        serial_write("\n");
        w_dirty = 1;
        return 1;
    }
    {
        struct wc_net_status nst;
        net_status_info(&nst);
        if (!nst.done || !nst.ok) {
            set_offline(nst.done ? "weather_offline_unreach" : "weather_offline_net", "");
            return 1;
        }
    }
    if (parse_file()) {
        state = 2;
        cache_save();
        wcopy(status, sizeof status, tr("weather_updated"));
        w_dirty = 1;
        serial_write("weather: data temp=");
        serial_write(w_temp);
        serial_write(" wind=");
        serial_write(w_wind);
        serial_write(" hum=");
        serial_write(w_hum);
        serial_write(" code=");
        serial_write_dec((uint64_t)w_code);
        serial_write(" days=");
        serial_write_dec((uint64_t)w_days);
        serial_write("\n");
        for (int i = 0; i < w_days; i++) {
            serial_write("weather: forecast ");
            serial_write_dec((uint64_t)i);
            serial_write(" ");
            serial_write(d_date[i]);
            serial_write(" min=");
            serial_write(d_min[i]);
            serial_write(" max=");
            serial_write(d_max[i]);
            serial_write(" code=");
            serial_write_dec((uint64_t)d_code[i]);
            serial_write("\n");
        }
        w_dirty = 0;
        return 1;
    }
    set_offline("weather_offline_data", "");
    return 1;
}

void weatherwin_key(int ch)
{
    if (!active) return;
    if (search_active) {
        if (ch == '\n') { apply_search(); return; }
        if (ch == 27) {
            search_active = 0;
            serial_write("weather: add cancelled\n");
            return;
        }
        if (ch == '\b' || ch == 127) {
            if (search_len > 0) search_buf[--search_len] = '\0';
            return;
        }
        if (ch >= 32 && ch < 127 && search_len < 40) {
            search_buf[search_len++] = (char)ch;
            search_buf[search_len] = '\0';
        }
        return;
    }
    if (ch == 'q' || ch == 'Q' || ch == 27) { weatherwin_close(); return; }
    if (ch == 'n' || ch == 'N') {
        wx_tab = !wx_tab;
        serial_write(wx_tab ? "weather: tab news\n" : "weather: tab weather\n");
        return;
    }
    if (ch == 'a' || ch == 'A') { begin_search(); return; }
    if (ch == 'd' || ch == 'D') { delete_active_fav(); return; }
    if (ch == 'j' || ch == 'J') {
        if (fav_n > 1) switch_fav((fav_active + 1) % fav_n);
        return;
    }
    if (ch == 'k' || ch == 'K') {
        if (fav_n > 1) switch_fav((fav_active + fav_n - 1) % fav_n);
        return;
    }
    if (ch == 'r' || ch == 'R' || ch == '\n') {
        serial_write("weather: refresh\n");
        w_dirty = 1;
        start_fetch();
    }
}

void weatherwin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)wh;
    /* Onglets Meteo / Actualites du bandeau superieur. */
    if (my >= wy + 40 && my < wy + 68) {
        if (mx >= wx + 18 && mx < wx + 104) {
            wx_tab = 0;
            serial_write("weather: tab weather\n");
            return;
        }
        if (mx >= wx + 110 && mx < wx + 216) {
            wx_tab = 1;
            serial_write("weather: tab news\n");
            return;
        }
    }
    /* Refresh button: top right of the toolbar/header. */
    if (my >= wy + 10 && my < wy + 44 && mx >= wx + ww - 136 && mx < wx + ww - 12) {
        serial_write("weather: refresh\n");
        start_fetch();
        return;
    }
    if (state == 3 && my >= wy + 188 + 90 && my < wy + 188 + 124 &&
        mx >= wx + 84 && mx < wx + 204) {
        serial_write("weather: retry\n");
        start_fetch();
        return;
    }
    if (!search_active) {
        int by = wy + wh - 64;
        if (my >= by && my < by + 30) {
            for (int i = 0; i < fav_n; i++) {
                int cx = wx + 50 + i * 96;
                if (mx >= cx && mx < cx + 92) { switch_fav(i); return; }
            }
            if (mx >= wx + ww - 176 && mx < wx + ww - 94) { begin_search(); return; }
            if (mx >= wx + ww - 88 && mx < wx + ww - 8) { delete_active_fav(); return; }
        }
    }
}

static void draw_forecast_card(int x, int y, int w, int h, int i)
{
    w11_panel(x, y, w, h, 10);
    const char *date = d_date[i];
    char day[16];
    if (strlen(date) >= 10) {
        day[0] = date[8]; day[1] = date[9]; day[2] = '/';
        day[3] = date[5]; day[4] = date[6]; day[5] = '\0';
    } else wcopy(day, sizeof day, date);
    gfx_text_ui_bold(x + 14, y + 12, day, w11_ink());
    gfx_text_ui(x + 14, y + 34, code_text(d_code[i]), w11_muted());
    char line[32];
    int n = 0;
    line[n++] = 'm'; line[n++] = 'i'; line[n++] = 'n'; line[n++] = ' ';
    for (const char *p = d_min[i]; *p && n < 28; p++) line[n++] = *p;
    line[n] = '\0';
    gfx_text_ui(x + 14, y + h - 42, line, w11_muted());
    n = 0;
    line[n++] = 'm'; line[n++] = 'a'; line[n++] = 'x'; line[n++] = ' ';
    for (const char *p = d_max[i]; *p && n < 28; p++) line[n++] = *p;
    line[n] = '\0';
    gfx_text_ui_bold(x + 14, y + h - 22, line, w11_accent_deep());
}

static void draw_news_card(int x, int y, int w, int h,
                           const char *cat, const char *title, const char *summary,
                           const char *when)
{
    w11_panel(x, y, w, h, 10);
    gfx_round_rect(x + 1, y + 10, 3, h - 20, 1, w11_accent());
    gfx_text_ui(x + 16, y + 8, cat, w11_accent_deep());
    int tw = gfx_text_ui_width(when);
    gfx_text_ui(x + w - 16 - tw, y + 8, when, w11_muted());
    gfx_text_ui_bold(x + 16, y + 25, title, w11_ink());
    gfx_text_ui_ellipsis(x + 16, y + 43, summary, w - 32, w11_muted());
}

static void weather_draw_news(int x, int y, int w, int h)
{
    (void)h;
    gfx_text_ui_big(x + 24, y + 92, "Actualités", w11_ink());
    gfx_text_ui(x + 24, y + 120, "Les nouvelles de WindClone et du bureau Windows 11", w11_muted());
    static const struct { const char *cat, *title, *sum, *when; } news[4] = {
        { "Système", "WindClone 0.1.493 : les applis passent à Windows 11",
          "Paramètres, Explorateur, Photos, Météo et Magnétophone adoptent les cartes Fluent.",
          "Aujourd'hui" },
        { "Noyau", "Base Unix, Rust et C++ dans le même système",
          "Appels système, service d'horloge wc_clock et tri naturel wcex::NaturalOrder.",
          "Aujourd'hui" },
        { "Sécurité", "Mises à jour et vérification TLS intégrées",
          "Le centre de mise à jour signale les paquets et le navigateur vérifie les certificats.",
          "Hier" },
        { "Bureau", "Barre des tâches et fenêtres arrondies",
          "Thème clair ou sombre, accent choisi par l'utilisateur et coins arrondis cohérents.",
          "Hier" },
    };
    int cy = y + 146;
    for (int i = 0; i < 4; i++) {
        draw_news_card(x + 20, cy, w - 40, 64, news[i].cat, news[i].title,
                       news[i].sum, news[i].when);
        cy += 72;
    }
}

void weatherwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    (void)w_dirty;
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, w, h, w11_bg());

    /* Bandeau superieur Fluent : titre, onglets et bouton Actualiser. */
    gfx_fill(x, y, w, 76, w11_layer());
    w11_separator(x, y + 75, w);
    gfx_text_ui_bold(x + 20, y + 14, tr("weather_title"), w11_ink());
    int th1 = mx >= x + 18 && mx < x + 104 && my >= y + 40 && my < y + 68;
    int th2 = mx >= x + 110 && mx < x + 216 && my >= y + 40 && my < y + 68;
    w11_pivot(x + 18, y + 40, 86, 26, "Météo", wx_tab == 0, th1);
    w11_pivot(x + 110, y + 40, 106, 26, "Actualités", wx_tab == 1, th2);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_NETWORK_GLOBE, 16), 16, x + w - 160, y + 20);
    int rh = mx >= x + w - 136 && mx < x + w - 12 && my >= y + 12 && my < y + 44;
    w11_button(x + w - 136, y + 12, 124, 32, tr("weather_refresh"), rh, 0, 1);

    if (wx_tab == 1) {
        weather_draw_news(x, y, w, h);
    } else {
        /* Carte hero de la meteo courante. */
        int hx = x + 20, hy = y + 84, hw = w - 40, hh = 92;
        w11_box(hx, hy, hw, hh, 10, gfx_rgb(0x2B, 0x7C, 0xD1), gfx_rgb(0x1A, 0x5F, 0xAE));
        gfx_text_ui(x + hx + 16, hy + 12, w_city[0] ? w_city : tr("weather_city"), gfx_rgb(0xE8, 0xF2, 0xFF));
        if (state == 2) {
            char tbuf[24];
            int n = 0;
            for (const char *p = w_temp; *p && n < 14; p++) tbuf[n++] = *p;
            tbuf[n++] = ' '; tbuf[n++] = (char)0xC2; tbuf[n++] = (char)0xB0; tbuf[n++] = 'C';
            tbuf[n] = '\0';
            gfx_text_ui_big(hx + 16, hy + 34, tbuf, gfx_rgb(0xFF, 0xFF, 0xFF));
            const char *cond = code_text(w_code);
            gfx_text_ui(hx + hw - 16 - gfx_text_ui_width(cond), hy + 58, cond, gfx_rgb(0xFF, 0xFF, 0xFF));
        } else {
            gfx_text_ui(hx + 16, hy + 42,
                        state == 1 ? tr("weather_loading") : tr("weather_offline"),
                        gfx_rgb(0xFF, 0xFF, 0xFF));
        }
        gfx_blit_argb(wc_icon_pixels(WC_ICON_NETWORK_GLOBE, 32), 32, hx + hw - 48, hy + 12);

        int cy = y + 188;
        if (state == 2) {
            char line[64];
            int n = 0;
            const char *l1 = tr("weather_wind");
            for (int i = 0; l1[i] && n < 40; i++) line[n++] = l1[i];
            line[n++] = ' '; line[n++] = ':'; line[n++] = ' ';
            for (const char *p = w_wind; *p && n < 52; p++) line[n++] = *p;
            line[n++] = ' '; line[n++] = 'k'; line[n++] = 'm'; line[n++] = '/'; line[n++] = 'h';
            line[n] = '\0';
            gfx_text_ui(x + 24, cy, line, w11_ink());
            n = 0;
            const char *l2 = tr("weather_humidity");
            for (int i = 0; l2[i] && n < 40; i++) line[n++] = l2[i];
            line[n++] = ' '; line[n++] = ':'; line[n++] = ' ';
            for (const char *p = w_hum; *p && n < 52; p++) line[n++] = *p;
            line[n++] = ' '; line[n++] = '%';
            line[n] = '\0';
            gfx_text_ui(x + 224, cy, line, w11_ink());
            cy += 22;
            n = 0;
            const char *src = tr("weather_source");
            for (int i = 0; src[i] && n < 30; i++) line[n++] = src[i];
            line[n++] = ' '; line[n++] = ':'; line[n++] = ' ';
            for (const char *p = w_source; *p && n < 50; p++) line[n++] = *p;
            line[n] = '\0';
            gfx_text_ui(x + 24, cy, line, w11_muted());
            if (w_updated[0]) {
                char up[24];
                int un = 0;
                up[un++] = 'm'; up[un++] = 'a'; up[un++] = 'j'; up[un++] = ' ';
                for (int i = 0; w_updated[i] && un < 22; i++) up[un++] = w_updated[i];
                up[un] = '\0';
                gfx_text_ui(x + w - 24 - gfx_text_ui_width(up), cy, up, w11_muted());
            }

            int fy = y + 246;
            gfx_text_ui_bold(x + 24, fy, tr("weather_forecast"), w11_ink());
            int cw = (w - 48 - 2 * 14) / 3;
            if (cw > 230) cw = 230;
            for (int i = 0; i < w_days && i < 3; i++)
                draw_forecast_card(x + 24 + i * (cw + 14), fy + 24, cw, 104, i);
        } else if (state == 3) {
            w11_panel(x + 24, cy, w - 48, 132, 10);
            gfx_blit_argb(wc_icon_pixels(WC_ICON_WARNING, 32), 32, x + 40, cy + 16);
            gfx_text_ui_bold(x + 84, cy + 16,
                             w_temp[0] ? "Hors ligne - derniere valeur connue" : tr("weather_offline"),
                             w11_ink());
            gfx_text_ui_ellipsis(x + 84, cy + 38, w_error[0] ? w_error : tr("weather_offline_net"),
                                 w - 140, w11_muted());
            if (w_temp[0]) {
                char cl[128]; int cn = 0;
                const char *pre = "Derniere valeur : ";
                for (int i = 0; pre[i] && cn < 120; i++) cl[cn++] = pre[i];
                const char *ct = code_text(w_code);
                for (int i = 0; ct[i] && cn < 120; i++) cl[cn++] = ct[i];
                cl[cn++] = ' '; cl[cn++] = '-'; cl[cn++] = ' ';
                for (const char *q = w_temp; *q && cn < 120; q++) cl[cn++] = *q;
                cl[cn++] = ' '; cl[cn++] = (char)0xC2; cl[cn++] = (char)0xB0; cl[cn++] = 'C';
                if (w_wind[0]) {
                    const char *wp = "  vent ";
                    for (int i = 0; wp[i] && cn < 120; i++) cl[cn++] = wp[i];
                    for (const char *q = w_wind; *q && cn < 120; q++) cl[cn++] = *q;
                    const char *wu = " km/h";
                    for (int i = 0; wu[i] && cn < 120; i++) cl[cn++] = wu[i];
                }
                if (w_hum[0]) {
                    const char *hp = "  humidite ";
                    for (int i = 0; hp[i] && cn < 120; i++) cl[cn++] = hp[i];
                    for (const char *q = w_hum; *q && cn < 120; q++) cl[cn++] = *q;
                    cl[cn++] = '%';
                }
                cl[cn] = '\0';
                gfx_text_ui_ellipsis(x + 84, cy + 60, cl, w - 140, w11_ink());
            }
            int rb = mx >= x + 80 && mx < x + 210 && my >= cy + 90 && my < cy + 124;
            w11_button(x + 84, cy + 90, 120, 28, tr("weather_retry"), rb, 1, 1);
        } else {
            gfx_text_ui(x + 24, cy, tr("weather_loading"), w11_muted());
            for (int i = 0; i < 3; i++) {
                int dot = (int)((timer_ticks() / 25 + i) % 4);
                int dx = x + 24 + i * 16;
                if (dot > 0) gfx_fill(dx, cy + 28, 8, 8, w11_accent());
            }
        }
    }

    /* Barre des villes enregistree, sur la page Meteo seulement. */
    if (wx_tab == 0) {
        int by = y + h - 64;
        w11_box(x + 8, by - 2, w - 16, 32, 8, w11_layer(), w11_border());
        if (search_active) {
            char q[96]; int qn = 0;
            const char *pre = "Rechercher une ville : ";
            while (pre[qn] && qn < 80) { q[qn] = pre[qn]; qn++; }
            for (int i = 0; i < search_len && qn < 92; i++) q[qn++] = search_buf[i];
            q[qn++] = '_'; q[qn] = '\0';
            gfx_text_ui_ellipsis(x + 18, by + 6, q, w - 36, w11_ink());
        } else {
            gfx_text_ui(x + 16, by + 6, "Villes", w11_muted());
            for (int i = 0; i < fav_n && i < WX_FAV_MAX; i++) {
                int cx = x + 50 + i * 96;
                int on = (i == fav_active);
                if (on) w11_box(cx, by + 2, 92, 24, 12, w11_accent(), w11_accent_deep());
                else w11_box(cx, by + 2, 92, 24, 12, w11_control(), w11_border_strong());
                gfx_text_ui_ellipsis(cx + 8, by + 7, fav[i], 78, on ? w11_white() : w11_ink());
            }
            w11_button(x + w - 176, by + 2, 82, 24, "Ajouter", mx >= x + w - 176 && mx < x + w - 94 && my >= by && my < by + 30, 0, 1);
            w11_button(x + w - 88, by + 2, 80, 24, "Supprimer", mx >= x + w - 88 && mx < x + w - 8 && my >= by && my < by + 30, 0, 1);
        }
    }

    /* Pied de fenetre : resume reseau et TLS. */
    const char *tls = net_tls_info();
    char foot[160];
    int n = 0;
    const char *st = tr("weather_status");
    for (int i = 0; st[i] && n < 30; i++) foot[n++] = st[i];
    foot[n++] = ' '; foot[n++] = '='; foot[n++] = ' ';
    for (int i = 0; status[i] && n < 90; i++) foot[n++] = status[i];
    if (tls && tls[0]) {
        foot[n++] = ' '; foot[n++] = '|'; foot[n++] = ' ';
        for (int i = 0; tls[i] && n < 156; i++) foot[n++] = tls[i];
    }
    foot[n] = '\0';
    gfx_fill(x, y + h - 34, w, 34, w11_layer());
    w11_separator(x, y + h - 34, w);
    gfx_text_ui_ellipsis(x + 14, y + h - 24, foot, w - 28, w11_muted());
}
