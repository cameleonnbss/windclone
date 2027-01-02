/* WindClone — Calculatrice: a real graphical calculator window. */
#include <stdint.h>
#include <stddef.h>
#include "calcwin.h"
#include "desktop.h"
#include "i18n.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "state.h"
#include "win11.h"

#define SCALE (1LL << 24)      /* binary fixed point: multiply/divide need no libgcc */
#define PI    52707179LL
#define E_CONST 45605201LL
#define LN10  38630967LL
#define LN2   11629080LL

static int active = 0;
static int calc_changed = 0;
static int sci = 0;
static int hist_open = 0;
static int hist_sel = -1;
static int result_shown = 0;   /* display holds a result: a digit starts fresh */
static int conv = 0;           /* conversion mode: length, weight, temperature */
static int prog = 0;           /* programmer mode: HEX/DEC/OCT/BIN, bitwise ops */
static int date_mode = 0;      /* mode date: difference entre deux dates */
static char date_a[9] = "";    /* jjmmaaaa */
static char date_b[9] = "";
static int date_focus = 0;
static char date_result[64] = "";
static int prog_base = 16;     /* 16, 10, 8 or 2 */
static unsigned int prog_val = 0, prog_acc = 0;
static int prog_op = 0;        /* 0 none, 1 AND, 2 OR, 3 XOR, 4 <<, 5 >> */
static int prog_fresh = 0;
static char conv_exact[64];
static int conv_cat = 0;       /* 0 length, 1 weight, 2 temperature */
static int conv_from = 1, conv_to = 3;
static char conv_buf[24];
static int conv_len = 0;
static char conv_out[48];

/* Graphique mode: real trace of y = f(x). */
static int graph = 0;
static char graph_fn[64] = "";
static int graph_fn_len = 0;
static int graph_range = 10;   /* plage x et y: +/-5, 10, 20 ou 40, zoom libre 1..200 */
static int graph_px = 0, graph_py = 0;  /* centre de la grille (deplacement) */
static int graph_table = 0;    /* table de valeurs affichee */
static int draw_w = 358, draw_h = 487; /* derniere taille cliente (touche Entree) */
static int var_x_on = 0;       /* parseur: accepte la variable x */
static long long var_x = 0;
static int trig_rad = 0;       /* mode graphique: sin/cos/tan en radians */

static char expr[256];
static int expr_len = 0;
static char disp[128];   /* result display */
static int err = 0;
static char hist[20][256];
static int hist_n = 0;
static char mem_expr[128];
static int mem_set = 0;
static long long mem_val = 0;
static int eval_value(const char *s, long long *out);
static void format_fixed(long long r, char *out, int cap);
static long long t_exp(long long x);

#define CALC_STATE "/calc.ini"
static void calc_append(char *buf, int *n, int cap, const char *s)
{
    while (s && *s && *n < cap - 1) buf[(*n)++] = *s++;
}
static void calc_append_int(char *buf, int *n, int cap, int v)
{
    char t[16]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    while (v > 0 && ti < 15) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && *n < cap - 1) buf[(*n)++] = t[--ti];
}
static void calc_save(void)
{
    char buf[4096];
    int n = 0;
    calc_append(buf, &n, (int)sizeof buf, "sci=");
    calc_append_int(buf, &n, (int)sizeof buf, sci);
    calc_append(buf, &n, (int)sizeof buf, "\nmem=");
    calc_append(buf, &n, (int)sizeof buf, mem_set ? mem_expr : "");
    calc_append(buf, &n, (int)sizeof buf, "\nexpr=");
    calc_append(buf, &n, (int)sizeof buf, expr);
    calc_append(buf, &n, (int)sizeof buf, "\ndisp=");
    calc_append(buf, &n, (int)sizeof buf, disp);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph=");
    calc_append_int(buf, &n, (int)sizeof buf, graph);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph_range=");
    calc_append_int(buf, &n, (int)sizeof buf, graph_range);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph_px=");
    calc_append_int(buf, &n, (int)sizeof buf, graph_px);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph_py=");
    calc_append_int(buf, &n, (int)sizeof buf, graph_py);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph_table=");
    calc_append_int(buf, &n, (int)sizeof buf, graph_table);
    calc_append(buf, &n, (int)sizeof buf, "\ngraph_fn=");
    calc_append(buf, &n, (int)sizeof buf, graph_fn);
    calc_append(buf, &n, (int)sizeof buf, "\n");
    for (int i = 0; i < hist_n; i++) {
        calc_append(buf, &n, (int)sizeof buf, "h=");
        calc_append(buf, &n, (int)sizeof buf, hist[i]);
        calc_append(buf, &n, (int)sizeof buf, "\n");
    }
    if (state_save(CALC_STATE, buf, n) == 0)
        serial_write("calc: saved state\n");
}
static void calc_line(const char *v, char *out, int cap)
{
    int i = 0;
    while (v[i] && v[i] != '\n' && v[i] != '\r' && i < cap - 1) { out[i] = v[i]; i++; }
    out[i] = '\0';
}
static void calc_load(void)
{
    char buf[4096];
    int n = state_load(CALC_STATE, buf, (int)sizeof buf);
    if (n <= 0) return;
    hist_n = 0;
    graph = 0; graph_range = 10; graph_fn[0] = '\0'; graph_fn_len = 0;
    graph_px = 0; graph_py = 0; graph_table = 0;
    mem_set = 0; mem_expr[0] = '\0';
    int p = 0;
    while (p < n) {
        int e = p;
        while (e < n && buf[e] != '\n') e++;
        char line[512];
        int len = e - p;
        if (len > (int)sizeof line - 1) len = (int)sizeof line - 1;
        for (int i = 0; i < len; i++) line[i] = buf[p + i];
        line[len] = '\0';
        if (strncmp(line, "sci=", 4) == 0) sci = (line[4] == '1');
        else if (strncmp(line, "mem=", 4) == 0) {
            calc_line(line + 4, mem_expr, (int)sizeof mem_expr);
            mem_set = mem_expr[0] != '\0';
            mem_val = 0;
            if (mem_set) eval_value(mem_expr, &mem_val);
        } else if (strncmp(line, "expr=", 5) == 0) {
            calc_line(line + 5, expr, (int)sizeof expr);
            expr_len = (int)strlen(expr);
        } else if (strncmp(line, "disp=", 5) == 0) {
            calc_line(line + 5, disp, (int)sizeof disp);
        } else if (strncmp(line, "graph=", 6) == 0) {
            graph = (line[6] == '1');
        } else if (strncmp(line, "graph_range=", 12) == 0) {
            int v = 0, k = 12;
            while (line[k] >= '0' && line[k] <= '9') { v = v * 10 + (line[k] - '0'); k++; }
            if (v >= 1 && v <= 200) graph_range = v;
        } else if (strncmp(line, "graph_px=", 9) == 0) {
            int v = 0, neg = 0, k = 9;
            if (line[k] == '-') { neg = 1; k++; }
            while (line[k] >= '0' && line[k] <= '9') { v = v * 10 + (line[k] - '0'); k++; }
            graph_px = neg ? -v : v;
        } else if (strncmp(line, "graph_py=", 9) == 0) {
            int v = 0, neg = 0, k = 9;
            if (line[k] == '-') { neg = 1; k++; }
            while (line[k] >= '0' && line[k] <= '9') { v = v * 10 + (line[k] - '0'); k++; }
            graph_py = neg ? -v : v;
        } else if (strncmp(line, "graph_table=", 12) == 0) {
            graph_table = (line[12] == '1');
        } else if (strncmp(line, "graph_fn=", 9) == 0) {
            calc_line(line + 9, graph_fn, (int)sizeof graph_fn);
            graph_fn_len = 0;
            while (graph_fn[graph_fn_len]) graph_fn_len++;
        } else if (strncmp(line, "h=", 2) == 0 && hist_n < 20) {
            calc_line(line + 2, hist[hist_n], 256);
            hist_n++;
        }
        p = e;
        while (p < n && (buf[p] == '\n' || buf[p] == '\r')) p++;
    }
    serial_write("calc: loaded state\n");
}

/* use simpler labels */
static const char *L(int r,int c) {
    static const char *std[6][4] = {
        {"%","CE","C","DEL"},
        {"1/x","x2","sqrt","/"},
        {"7","8","9","*"},
        {"4","5","6","-"},
        {"1","2","3","+"},
        {"+/-","0",".","="},
    };
    static const char *sc[9][4] = {
        {"sin","cos","tan","log"},
        {"ln","sqrt","x2","x^y"},
        {"(",")","pi","e"},
        {"CE","C","DEL","%"},
        {"7","8","9","/"},
        {"4","5","6","*"},
        {"1","2","3","-"},
        {"0",".","+/-","+"},
        {"=","n!","",""},
    };
    if (sci) return sc[r][c];
    return std[r][c];
}

static int nrows(void) { return sci ? 9 : 6; }
static int ncols(void) { return 4; }

/* ---- parser ---- */
static const char *pp;
static int perr;
static long long parse_expr(void);
static long long parse_term(void);
static long long parse_factor(void);
static long long parse_primary(void);
static int is_op_char(char c);

/* We'll implement properly below via series on rad. */
/* Given complexity, implement trig with a simpler Taylor using factorial table. */
static long long fmul(long long a,long long b){ return (long long)(((__int128)a*b) >> 24); }
static unsigned long long udiv128(unsigned __int128 n, unsigned long long d){
    unsigned long long q=0, r=0;
    for(int i=127;i>=0;i--){
        r=(r<<1)|(unsigned)((n>>i)&1u);
        if(r>=d){ r-=d; if(i<64) q|=1ULL<<i; }
    }
    return q;
}
static long long fdiv(long long a,long long b){
    int neg=(a<0)^(b<0);
    unsigned long long ua=a<0?(unsigned long long)(-a):(unsigned long long)a;
    unsigned long long ub=b<0?(unsigned long long)(-b):(unsigned long long)b;
    unsigned long long q=udiv128((unsigned __int128)ua<<24,ub);
    return neg?-(long long)q:(long long)q;
}
static long long fact(int n){ long long f=1; for(int i=2;i<=n;i++) f*=i; return f; }
static long long powfx(long long x,int n){ long long r=SCALE; for(int i=0;i<n;i++) r=fmul(r,x); return r; }

static long long t_sin(long long rad){
    long long sum=0;
    for(int i=0;i<9;i++){
        int n=2*i+1;
        long long term=powfx(rad,n)/fact(n);
        if(i%2==0) sum+=term; else sum-=term;
    }
    return sum;
}
static long long t_cos(long long rad){
    long long sum=0;
    for(int i=0;i<9;i++){
        int n=2*i;
        long long term=powfx(rad,n)/fact(n);
        if(i%2==0) sum+=term; else sum-=term;
    }
    return sum;
}
static long long t_ln(long long x){
    if(x<=0){ perr=1; return 0; }
    int k=0;
    while(x>=2*SCALE){ x/=2; k++; }
    while(x<SCALE){ x*=2; k--; }
    long long t=fdiv(x-SCALE,x+SCALE);
    long long sum=t; long long tn=t; long long t2=fmul(t,t);
    for(int i=3;i<25;i+=2){ tn=fmul(tn,t2); sum+=tn/i; }
    return 2*sum + (long long)k*LN2;
}
static long long to_rad(long long deg){
    if (trig_rad) {
        /* Graph mode works in radians: reduce modulo 2*pi. */
        while (deg > PI) deg -= 2 * PI;
        while (deg < -PI) deg += 2 * PI;
        return deg;
    }
    while(deg > 180*SCALE) deg -= 360*SCALE;
    while(deg < -180*SCALE) deg += 360*SCALE;
    return (long long)(((__int128)deg * PI) / ((__int128)180 * SCALE));
}

static long long parse_number(void){
    long long ip=0, frac=0; int fd=0; int seen=0; int neg=0;
    if(*pp=='-'){ neg=1; pp++; }
    if(*pp=='+') pp++;
    while((*pp>='0'&&*pp<='9')||*pp=='.'){
        if(*pp=='.'){ seen=1; pp++; continue; }
        if(!seen) ip=ip*10+(*pp-'0');
        else if(fd<9){ frac=frac*10+(*pp-'0'); fd++; }
        pp++;
    }
    long long v=ip*SCALE;
    if(fd>0){
        long long p10=1; for(int i=0;i<fd;i++) p10*=10;
        v+=(frac*SCALE)/p10;
    }
    return neg? -v : v;
}

static long long parse_primary_atom(void){
    while(*pp==' ') pp++;
    if(*pp=='('){ pp++; long long v=parse_expr(); while(*pp==' ')pp++; if(*pp==')') pp++; return v; }
    /* functions */
    if(strncmp(pp,"sin",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_sin(to_rad(a)); } }
    if(strncmp(pp,"cos",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_cos(to_rad(a)); } }
    if(strncmp(pp,"tan",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; long long rad=to_rad(a); long long c=t_cos(rad); if(c>-100 && c<100){perr=1;return 0;} return fdiv(t_sin(rad),c); } }
    if(strncmp(pp,"log",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; /* log10 */                 return fdiv(t_ln(a),LN10); } }
    if(strncmp(pp,"ln",2)==0){ pp+=2; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_ln(a); } }
    if(strncmp(pp,"sqrt",4)==0){ pp+=4; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; if(a<0){perr=1;return 0;}                 long long r=0; for(long long b=1LL<<31;b;b>>=1) if((__int128)(r|b)*(r|b)<=(__int128)a*SCALE) r|=b; return r; } }
    if(strncmp(pp,"abs",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return a<0?-a:a; } }
    if(strncmp(pp,"exp",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_exp(a); } }
    if(*pp=='x'||*pp=='X'){ pp++; if(!var_x_on){ perr=1; return 0; } return var_x; }
    if(strncmp(pp,"pi",2)==0){ pp+=2; return PI; }
    if(*pp=='e'){ pp++; return E_CONST; }
    if(*pp=='\xb1') { pp++; /* handled as unary? */ }
    return parse_number();
}

/* Postfixe : factorielle n! pour un entier de 0 a 14 (14! tient en virgule fixe). */
static long long parse_primary(void){
    long long v=parse_primary_atom();
    while(*pp=='!'){
        pp++;
        if(v<0 || v%SCALE!=0){ perr=1; return 0; }
        long long n=v/SCALE;
        if(n>14){ perr=1; return 0; }
        long long f=1;
        for(long long i=2;i<=n;i++) f*=i;
        v=f*SCALE;
    }
    return v;
}

static long long parse_factor(void){
    while(*pp==' ') pp++;
    if(*pp=='-'){ pp++; return -parse_factor(); }
    if(*pp=='+'){ pp++; return parse_factor(); }
    long long v=parse_primary();
    /* x^y: the exponent must be a whole number this fixed-point parser can
     * reach by repeated multiplication. */
    while(*pp=='^'){
        pp++;
        long long e=parse_factor();
        if (e % SCALE != 0) { perr=1; return 0; }
        long long n = e / SCALE;
        int inv = 0;
        if (n < 0) { inv = 1; n = -n; }
        if (n > 64) { perr=1; return 0; }
        long long base = v, r = SCALE;
        while (n > 0) {
            if (n & 1) r = fmul(r, base);
            base = fmul(base, base);
            n >>= 1;
        }
        if (inv) { if (r == 0) { perr=1; return 0; } r = fdiv(SCALE, r); }
        v = r;
    }
    return v;
}
static long long parse_term(void){
    long long v=parse_factor();
    while(1){
        while(*pp==' ')pp++;
        if(*pp=='*'){ pp++; long long b=parse_factor(); v=fmul(v,b); }
        else if(*pp=='/'){ pp++; long long b=parse_factor(); if(b==0){perr=1;return 0;} v=fdiv(v,b); }
        else if(*pp=='%'){ pp++; while(*pp==' ') pp++;
            if (*pp == '\0' || *pp == ')' || is_op_char(*pp)) {
                v = fdiv(v, 100*SCALE);
            } else {
                long long b = parse_factor();
                v = fmul(v, b) / 100;
            }
        }
        else break;
    }
    return v;
}
static long long parse_expr(void){
    long long v=parse_term();
    while(1){
        while(*pp==' ')pp++;
        if(*pp=='+'){ pp++; long long b=parse_term(); v=v+b; }
        else if(*pp=='-'){ pp++; long long b=parse_term(); v=v-b; }
        else break;
    }
    return v;
}

/* exp(x) en virgule fixe, borne a +/-10 pour rester dans la plage du parseur. */
static long long t_exp(long long x){
    if (x > 10 * SCALE) x = 10 * SCALE;
    if (x < -10 * SCALE) x = -10 * SCALE;
    long long sum = SCALE, term = SCALE;
    for (int i = 1; i < 24; i++) {
        term = fmul(term, x);
        term = term / i;
        sum += term;
    }
    return sum;
}

static int eval_value(const char *s, long long *out)
{
    if (!s || !s[0]) return 0;
    int saved_err = perr;
    const char *saved_pp = pp;
    int saved_vx = var_x_on;
    long long saved_x = var_x;
    int saved_tr = trig_rad;
    perr = 0;
    var_x_on = 0;
    trig_rad = 0;
    pp = s;
    long long r = parse_expr();
    int ok = (!perr && *pp == '\0');
    perr = saved_err;
    var_x_on = saved_vx;
    var_x = saved_x;
    trig_rad = saved_tr;
    pp = saved_pp;
    if (ok && out) *out = r;
    return ok;
}

/* ---- mode graphique: trace reel de y = f(x) ---- */
static const int graph_ranges[4] = { 5, 10, 20, 40 };
static short graph_cy[200];
static int graph_cn = 0, graph_cw = 0, graph_ch = 0, graph_cr = 0;
static int graph_cpx = 0, graph_cpy = 0;   /* centre utilise par le dernier trace */
static char graph_cf[64] = "";

static int graph_parse(long long xv, long long *out)
{
    int se = perr;
    const char *sp = pp;
    int sv = var_x_on;
    long long sx = var_x;
    int st = trig_rad;
    perr = 0;
    var_x = xv;
    var_x_on = 1;
    trig_rad = 1;
    pp = graph_fn;
    long long r = parse_expr();
    int ok = (!perr && *pp == '\0');
    perr = se;
    pp = sp;
    var_x_on = sv;
    var_x = sx;
    trig_rad = st;
    if (ok && out) *out = r;
    return ok;
}

/* invalide: 0-9 . ( ) */
static void graph_input_char(char c)
{
    if (graph_fn_len < (int)sizeof graph_fn - 1) {
        graph_fn[graph_fn_len++] = c;
        graph_fn[graph_fn_len] = '\0';
    }
}
static void graph_tok(const char *s)
{
    int i = 0;
    while (s && s[i] && graph_fn_len < (int)sizeof graph_fn - 1) {
        graph_fn[graph_fn_len++] = s[i++];
    }
    graph_fn[graph_fn_len] = '\0';
}

static void graph_geom(int w, int h, int *gw, int *gh)
{
    *gw = w - 40;
    *gh = h - 150;
    if (*gw < 20) *gw = 20;
    if (*gh < 20) *gh = 20;
}

static void graph_plot(int logit)
{
    int gw, gh;
    graph_geom(draw_w, draw_h, &gw, &gh);
    int n = gw / 2 + 1;
    if (n > 200) n = 200;
    graph_cn = 0;
    graph_cw = gw;
    graph_ch = gh;
    graph_cr = graph_range;
    graph_cpx = graph_px;
    graph_cpy = graph_py;
    {
        int i = 0;
        while (graph_fn[i] && i < (int)sizeof graph_cf - 1) { graph_cf[i] = graph_fn[i]; i++; }
        graph_cf[i] = '\0';
    }
    if (!graph_fn[0]) {
        if (logit) serial_write("calc: graph fonction vide\n");
        return;
    }
    long long R = graph_range;
    long long lim = R * SCALE;
    int parsed_any = 0, valid = 0;
    for (int i = 0; i < n; i++) {
        int px = i * 2;
        long long xv = (long long)((graph_px - R) * SCALE)
            + (long long)(((__int128)2 * R * SCALE * px) / gw);
        long long yv = 0;
        graph_cy[i] = -1;
        if (!graph_parse(xv, &yv)) continue;
        parsed_any++;
        /* Fenetre verticale centree sur graph_py : y en haut = py + R. */
        long long ytop = (long long)((graph_py + R) * SCALE) - yv;
        if (ytop < 0 || ytop > 2 * lim) continue;
        long long yp = (long long)(((__int128)ytop * gh) / (2 * lim));
        if (yp < 0) yp = 0;
        if (yp > gh - 1) yp = gh - 1;
        graph_cy[i] = (short)yp;
        valid++;
    }
    graph_cn = n;
    if (!logit) return;
    if (!parsed_any) {
        serial_write("calc: graph fonction invalide\n");
        return;
    }
    serial_write("calc: graph fonction ");
    serial_write(graph_fn);
    serial_write("\ncalc: graph trace ");
    serial_write(graph_fn);
    serial_write(" plage ");
    serial_write_dec((uint64_t)graph_range);
    serial_write(" points ");
    serial_write_dec((uint64_t)valid);
    serial_write("\n");
    calc_save();
}

/* Zoom libre au clavier : [ rapproche (plage / 2), ] eloigne (plage * 2). */
static void graph_zoom(int dir)
{
    int old = graph_range;
    if (dir > 0) {
        int nv = (graph_range + 1) / 2;
        if (nv < 1) nv = 1;
        graph_range = nv;
    } else {
        long long nv = (long long)graph_range * 2;
        if (nv > 200) nv = 200;
        graph_range = (int)nv;
    }
    serial_write(dir > 0 ? "calc: graph zoom in\n" : "calc: graph zoom out\n");
    serial_write("calc: graph plage ");
    serial_write_dec((uint64_t)graph_range);
    serial_write("\n");
    if (graph_range == old && !graph_fn[0]) calc_save();
    if (graph_fn[0]) graph_plot(1); else calc_save();
}

/* Deplacement de la grille : dx/dy en unites de plage. */
static void graph_pan(int dx, int dy)
{
    graph_px += dx;
    graph_py += dy;
    serial_write("calc: graph pan x=");
    if (graph_px < 0) serial_write("-");
    serial_write_dec((uint64_t)(graph_px < 0 ? -graph_px : graph_px));
    serial_write(" y=");
    if (graph_py < 0) serial_write("-");
    serial_write_dec((uint64_t)(graph_py < 0 ? -graph_py : graph_py));
    serial_write("\n");
    if (graph_fn[0]) graph_plot(1); else calc_save();
}

/* Table de valeurs : x par pas de plage/2 et f(x) formatee. */
static void graph_table_log(void)
{
    for (int j = -2; j <= 2; j++) {
        int xi = graph_px + (j * graph_range) / 2;
        long long xv = (long long)xi * SCALE;
        long long yv = 0;
        char ybuf[32];
        serial_write("calc: table x=");
        if (xi < 0) { serial_write("-"); serial_write_dec((uint64_t)(-xi)); }
        else serial_write_dec((uint64_t)xi);
        if (!graph_parse(xv, &yv)) {
            serial_write(" f=err\n");
            continue;
        }
        format_fixed(yv, ybuf, (int)sizeof ybuf);
        serial_write(" f=");
        serial_write(ybuf);
        serial_write("\n");
    }
}

static void graph_table_toggle(void)
{
    graph_table = !graph_table;
    serial_write(graph_table ? "calc: table on\n" : "calc: table off\n");
    if (graph_table && graph_fn[0]) graph_table_log();
    calc_save();
}

static void format_fixed(long long r, char *out, int cap)
{
    long long v = r;
    int neg = 0; if (v < 0) { neg = 1; v = -v; }
    long long ip = v / SCALE; long long fr = v % SCALE;
    long long dec = (fr * 10000 + SCALE / 2) / SCALE;
    if (dec >= 10000) { ip++; dec -= 10000; }
    int n = 0;
    if (neg && n < cap - 1) out[n++] = '-';
    char buf[32]; int bi = 0;
    if (ip == 0) buf[bi++] = '0';
    else { long long m = ip; char r2[32]; int rt = 0; while (m > 0 && rt < 30) { r2[rt++] = (char)('0' + m % 10); m /= 10; } while (rt > 0 && bi < 30) buf[bi++] = r2[--rt]; }
    for (int i = 0; i < bi && n < cap - 1; i++) out[n++] = buf[i];
    char frs[4]; for (int i = 3; i >= 0; i--) { frs[i] = (char)('0' + dec % 10); dec /= 10; }
    int last = 3; while (last >= 0 && frs[last] == '0') last--;
    if (last >= 0 && n < cap - 1) {
        out[n++] = '.';
        for (int i = 0; i <= last && n < cap - 1; i++) out[n++] = frs[i];
    }
    out[n] = '\0';
}

static void evaluate(void){
    char orig[256]; int oi=0; while(expr[oi]&&oi<255){orig[oi]=expr[oi];oi++;} orig[oi]='\0';
    if(expr_len==0){ return; }
    perr=0;
    pp=expr;
    long long r=parse_expr();
    if(perr||*pp){ err=1; return; }
    /* format r */
    char tmp[128];
    format_fixed(r, tmp, (int)sizeof tmp);
    /* copy to disp */
    int i=0; while(tmp[i]&&i<127){disp[i]=tmp[i];i++;} disp[i]='\0';
    /* print calc: marker for tests */
    char logline[512]; int ll=0;
    const char *pre="calc: "; for(int t=0;pre[t];t++) logline[ll++]=pre[t];
    for(int t=0;orig[t];t++){
        char c=orig[t];
        if(c=='+'||c=='-'||c=='*'||c=='/'||c=='%'||c=='^'){ logline[ll++]=' '; logline[ll++]=c; logline[ll++]=' '; }
        else logline[ll++]=c;
    }
    const char *mid=" = "; for(int t=0;mid[t];t++) logline[ll++]=mid[t];
    for(int t=0;disp[t];t++) logline[ll++]=disp[t];
    logline[ll++]='\n'; logline[ll]='\0';
    serial_write(logline);
    /* history */
    char line[256]; int li=0;
    for(int j=0;j<expr_len&&li<200;j++) line[li++]=expr[j];
    line[li++]=' '; line[li++]='='; line[li++]=' ';
    for(int j=0;disp[j]&&li<250;j++) line[li++]=disp[j];
    line[li]='\0';
    if(hist_n<20) hist_n++;
    for(int i=hist_n-1;i>0;i--){ int j=0; while(hist[i-1][j]&&j<255){hist[i][j]=hist[i-1][j];j++;} hist[i][j]='\0'; }
    int j=0; while(line[j]&&j<255){hist[0][j]=line[j];j++;} hist[0][j]='\0';
    /* set expr to result for continuation */
    expr_len=0; int k=0; while(disp[k]&&k<255){expr[k]=disp[k];k++;} expr[k]='\0'; expr_len=k;
    err=0;
    result_shown=1;
    calc_save();
}

static void append(const char *s){
    int i=0; while(s[i]&&expr_len<250){ expr[expr_len++]=s[i]; i++; } expr[expr_len]='\0';
}

static void backspace(void){ if(expr_len>0){ expr_len--; expr[expr_len]='\0'; } }

static void clear_all(void){ expr_len=0; expr[0]='\0'; disp[0]='\0'; err=0; result_shown=0; }

static int is_op_char(char c){ return c=='+'||c=='-'||c=='*'||c=='/'||c=='%'||c=='^'; }

static void clear_entry(void)
{
    if (expr_len == 0) { disp[0]='\0'; err=0; result_shown=0; return; }
    /* Drop the last parenthesised group if the entry is one. */
    if (expr[expr_len-1] == ')') {
        int depth = 0, j = expr_len - 1;
        for (; j >= 0; j--) {
            if (expr[j] == ')') depth++;
            else if (expr[j] == '(') { depth--; if (depth == 0) break; }
        }
        if (j >= 0) { expr_len = j; expr[expr_len] = '\0'; disp[0]='\0'; err=0; result_shown=0; return; }
    }
    /* Find the last top-level operator; keep it, drop the trailing number. */
    int lastop = -1;
    int depth = 0;
    for (int k = 0; k < expr_len; k++) {
        if (expr[k] == '(') depth++;
        else if (expr[k] == ')') depth--;
        else if (depth == 0 && is_op_char(expr[k])) {
            if (k > 0 && expr[k-1] != '(' && !is_op_char(expr[k-1])) lastop = k;
        }
    }
    if (lastop >= 0) {
        expr_len = lastop + 1;
        expr[expr_len] = '\0';
    } else {
        expr_len = 0;
        expr[0] = '\0';
    }
    disp[0] = '\0';
    err = 0;
    result_shown = 0;
}

static void do_func_token(const char *tok){ append(tok); append("("); }

/* button action */
static void handle_label(const char *lab){
    if(strcmp(lab,"C")==0){ clear_all(); serial_write("calc: cleared\n"); return; }
    if(strcmp(lab,"CE")==0){ clear_entry(); serial_write("calc: cleared\n"); return; }
    if(strcmp(lab,"DEL")==0){ backspace(); return; }
    if(strcmp(lab,"=")==0){ evaluate(); return; }
    /* After '=', a digit or dot begins a new calculation; operators continue
     * with the result already in expr. */
    if(result_shown && ((lab[0]>='0'&&lab[0]<='9')||lab[0]=='.')){
        expr_len=0; expr[0]='\0'; disp[0]='\0'; result_shown=0;
    }
    if(strcmp(lab,"+/-")==0){
        if (expr_len == 0) { append("-"); return; }
        /* If expr ends with an operator or '(', start a negative entry. */
        char last = expr[expr_len-1];
        if (is_op_char(last) || last == '(') { append("-"); return; }
        /* Toggle sign of the last parenthesised group. */
        if (last == ')') {
            int depth = 0, j = expr_len - 1;
            for (; j >= 0; j--) {
                if (expr[j] == ')') depth++;
                else if (expr[j] == '(') { depth--; if (depth == 0) break; }
            }
            if (j >= 0 && (j == 0 || is_op_char(expr[j-1]) || expr[j-1] == '(')) {
                /* prepend '-' before the group */
                for (int k = expr_len; k >= j; k--) expr[k+1] = expr[k];
                expr[j] = '-';
                expr_len++;
                expr[expr_len] = '\0';
                return;
            }
            /* fall through: toggle last number */
        }
        /* Find start of the last number. */
        int start = expr_len;
        while (start > 0) {
            char c = expr[start-1];
            if ((c >= '0' && c <= '9') || c == '.') start--;
            else break;
        }
        if (start > 0 && expr[start-1] == '-' && (start == 1 || expr[start-2] == '(' || is_op_char(expr[start-2]))) {
            memmove(expr + start - 1, expr + start, expr_len - start + 1);
            expr_len--;
            expr[expr_len] = '\0';
        } else {
            for (int k = expr_len; k >= start; k--) expr[k+1] = expr[k];
            expr[start] = '-';
            expr_len++;
            expr[expr_len] = '\0';
        }
        result_shown = 0;
        return;
    }
    if(strcmp(lab,"%")==0){ append("%"); return; }
    if(strcmp(lab,"1/x")==0){
        /* wrap the current expression as 1/(expr) */
        char t[256]; t[0]='1'; t[1]='/'; t[2]='('; int ti=3;
        for(int i=0;i<expr_len&&ti<250;i++) t[ti++]=expr[i];
        t[ti++]=')'; t[ti]='\0';
        { int _i=0; while(t[_i]){ expr[_i]=t[_i]; _i++; } expr[_i]='\0'; expr_len=ti; } return;
    }
    if(strcmp(lab,"x2")==0){ 
        char t[256]; int ti=0;
        /* (expr)^2 not supported; use expr*expr */
        t[ti++]='('; for(int i=0;i<expr_len&&ti<240;i++) t[ti++]=expr[i]; t[ti++]=')'; t[ti++]='*'; t[ti++]='('; for(int i=0;i<expr_len&&ti<240;i++) t[ti++]=expr[i]; t[ti++]=')'; t[ti]='\0';
        { int _i=0; while(t[_i]){ expr[_i]=t[_i]; _i++; } expr[_i]='\0'; expr_len=ti; } return;
    }
    if(strcmp(lab,"sqrt")==0){
        if (expr_len == 0) { append("sqrt("); return; }
        char last = expr[expr_len-1];
        if (is_op_char(last) || last == '(') { append("sqrt("); return; }
        char tmp[256]; int ti = 0;
        if (last == ')') {
            int depth = 0, j = expr_len - 1;
            for (; j >= 0; j--) {
                if (expr[j] == ')') depth++;
                else if (expr[j] == '(') { depth--; if (depth == 0) break; }
            }
            if (j < 0) { append("sqrt("); return; }
            for (int k = 0; k < j; k++) tmp[ti++] = expr[k];
            const char *f = "sqrt("; for (int k = 0; f[k]; k++) tmp[ti++] = f[k];
            for (int k = j; k < expr_len; k++) tmp[ti++] = expr[k];
            tmp[ti++] = ')'; tmp[ti] = '\0';
        } else {
            int start = expr_len;
            while (start > 0) {
                char c = expr[start-1];
                if ((c >= '0' && c <= '9') || c == '.') start--;
                else break;
            }
            if (start > 0 && expr[start-1] == '-' && (start == 1 || expr[start-2] == '(' || is_op_char(expr[start-2]))) start--;
            for (int k = 0; k < start; k++) tmp[ti++] = expr[k];
            const char *f = "sqrt("; for (int k = 0; f[k]; k++) tmp[ti++] = f[k];
            for (int k = start; k < expr_len; k++) tmp[ti++] = expr[k];
            tmp[ti++] = ')'; tmp[ti] = '\0';
        }
        /* copy back */
        int i = 0; while (tmp[i] && i < 255) { expr[i] = tmp[i]; i++; }
        expr[i] = '\0'; expr_len = i;
        return;
    }
    if(strcmp(lab,"sin")==0){ do_func_token("sin"); return; }
    if(strcmp(lab,"cos")==0){ do_func_token("cos"); return; }
    if(strcmp(lab,"tan")==0){ do_func_token("tan"); return; }
    if(strcmp(lab,"log")==0){ do_func_token("log"); return; }
    if(strcmp(lab,"ln")==0){ do_func_token("ln"); return; }
    if(strcmp(lab,"pi")==0){ append("pi"); return; }
    if(strcmp(lab,"e")==0){ append("e"); return; }
    if(strcmp(lab,"(")==0){ append("("); return; }
    if(strcmp(lab,")")==0){ append(")"); return; }
    if(strcmp(lab,"x^y")==0){ append("^"); return; }
    if(strcmp(lab,"n!")==0){ append("!"); return; }
    /* digits and ops */
    append(lab);
}

static void format_fixed(long long r, char *out, int cap);
static void mem_store(void)
{
    long long v = 0;
    if (expr_len == 0 || !eval_value(expr, &v)) {
        serial_write("calc: memoire vide\n");
        return;
    }
    int was = mem_set;
    if (!was) mem_val = 0;
    long long res = mem_val + v;
    if (!was) {
        int i = 0;
        while (expr[i] && i < 127) { mem_expr[i] = expr[i]; i++; }
        mem_expr[i] = '\0';
    } else {
        format_fixed(res, mem_expr, (int)sizeof mem_expr);
    }
    mem_val = res;
    mem_set = 1;
    serial_write("calc: memoire stockee\n");
    serial_write("calc: indicateur M on\n");
    calc_save();
}
static void mem_sub(void)
{
    long long v = 0;
    if (expr_len == 0 || !eval_value(expr, &v)) {
        serial_write("calc: memoire vide\n");
        return;
    }
    if (!mem_set) mem_val = 0;
    mem_val -= v;
    mem_set = 1;
    format_fixed(mem_val, mem_expr, (int)sizeof mem_expr);
    serial_write("calc: memoire soustraite\n");
    serial_write("calc: indicateur M on\n");
    calc_save();
}
static void mem_recall(void){
    if(!mem_set){ serial_write("calc: memoire vide\n"); return; }
    if (result_shown) { expr_len = 0; expr[0] = '\0'; disp[0] = '\0'; result_shown = 0; }
    append(mem_expr);
    serial_write("calc: memoire rappelee\n");
}
static void mem_clear(void){
    mem_set=0; mem_expr[0]='\0'; mem_val=0;
    serial_write("calc: memoire effacee\n");
    serial_write("calc: indicateur M off\n");
    calc_save();
}

/* ---- unit conversion -------------------------------------------------- */
typedef struct { const char *name; long long factor; } conv_unit;
/* Factors are millionths of the base unit (metre or kilogram), so metric
 * conversions stay exact instead of rounding a small fixed-point factor. */
static const conv_unit conv_len_units[] = {
    { "m", 1000000LL },
    { "km", 1000000000LL },
    { "cm", 10000LL },
    { "mile", 1609344000LL },
    { "pied", 304800LL },
};
static const conv_unit conv_wt_units[] = {
    { "kg", 1000000LL },
    { "g", 1000LL },
    { "lb", 453592LL },
    { "oz", 28350LL },
    { "tonne", 1000000000LL },
};
static const char *conv_temp_names[] = { "\xC2\xB0" "C", "\xC2\xB0" "F", "K" };
/* Taux hors ligne fixes, 1 unite = facteur EUR (SCALE = 1). */
static const conv_unit conv_cur_units[] = {
    { "EUR", 16777216LL },
    { "USD", 15435039LL },
    { "GBP", 19629343LL },
    { "CHF", 17448305LL },
    { "JPY", 104019LL },
};
static int conv_ucount(void) { return conv_cat == 2 ? 3 : 5; }
static const char *conv_uname(int i) {
    if (conv_cat == 0) return conv_len_units[i].name;
    if (conv_cat == 1) return conv_wt_units[i].name;
    if (conv_cat == 3) return conv_cur_units[i].name;
    return conv_temp_names[i];
}
static long long conv_ufactor(int i) {
    if (conv_cat == 0) return conv_len_units[i].factor;
    if (conv_cat == 1) return conv_wt_units[i].factor;
    if (conv_cat == 3) return conv_cur_units[i].factor;
    return 1;
}
static const char *conv_cat_name(int c) {
    return c == 0 ? "longueur" : c == 1 ? "poids" : c == 2 ? "temperature" : "devises";
}
static void conv_defaults(void) {
    if (conv_cat == 0) { conv_from = 1; conv_to = 3; }
    else if (conv_cat == 1) { conv_from = 0; conv_to = 2; }
    else if (conv_cat == 3) { conv_from = 0; conv_to = 1; }
    else { conv_from = 0; conv_to = 1; }
}
static int conv_parse(const char *s, long long *out) {
    int i = 0, neg = 0, fd = 0, any = 0, dot = 0;
    long long ip = 0, frac = 0;
    if (s[i] == '-') { neg = 1; i++; }
    for (; s[i]; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            any = 1;
            if (!dot) ip = ip * 10 + (c - '0');
            else if (fd < 9) { frac = frac * 10 + (c - '0'); fd++; }
        } else if (c == '.' && !dot) { dot = 1; }
        else return 0;
    }
    if (!any) return 0;
    long long v = ip * SCALE;
    if (fd > 0) {
        long long p10 = 1; for (int k = 0; k < fd; k++) p10 *= 10;
        v += (frac * SCALE) / p10;
    }
    *out = neg ? -v : v;
    return 1;
}
static void format_conv(long long r, char *out, int cap) {
    int n = 0, neg = r < 0;
    if (neg) r = -r;
    long long ip = r / SCALE;
    long long rem = r % SCALE;
    int fr = (int)((rem * 1000 + SCALE / 2) / SCALE);
    if (fr >= 1000) { ip++; fr -= 1000; }
    if (neg) out[n++] = '-';
    char tmp[32]; int ti = 0;
    if (ip == 0) tmp[ti++] = '0';
    else { char r2[32]; int rt = 0; long long m = ip; while (m > 0 && rt < 30) { r2[rt++] = (char)('0' + m % 10); m /= 10; } while (rt > 0) tmp[ti++] = r2[--rt]; }
    for (int k = 0; k < ti && n < cap - 1; k++) out[n++] = tmp[k];
    if (fr > 0 && n < cap - 1) {
        char d[3]; d[0] = (char)('0' + fr / 100); d[1] = (char)('0' + (fr / 10) % 10); d[2] = (char)('0' + fr % 10);
        int last = 2; while (last > 0 && d[last] == '0') last--;
        out[n++] = ',';
        for (int k = 0; k <= last && n < cap - 1; k++) out[n++] = d[k];
    }
    out[n] = '\0';
}
static long long conv_ratio(long long v, long long from, long long to) {
    int neg = v < 0;
    unsigned long long uv = neg ? (unsigned long long)(-v) : (unsigned long long)v;
    unsigned __int128 n = (unsigned __int128)uv * (unsigned long long)from;
    unsigned long long q = udiv128(n, (unsigned long long)to);
    return neg ? -(long long)q : (long long)q;
}
static long long conv_to_base_temp(long long v) {
    if (conv_from == 0) return v;
    if (conv_from == 1) return ((v - 32 * SCALE) * 5) / 9;
    return v - (27315 * SCALE) / 100;
}
static long long conv_from_base_temp(long long b) {
    if (conv_to == 0) return b;
    if (conv_to == 1) return (b * 9) / 5 + 32 * SCALE;
    return b + (27315 * SCALE) / 100;
}
static long long conv_gcd(long long a, long long b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b != 0) { long long t = a % b; a = b; b = t; }
    return a ? a : 1;
}
static void conv_make_exact(long long v, long long res) {
    conv_exact[0] = '\0';
    if (conv_cat < 2 || conv_cat == 3) {
        long long f = conv_ufactor(conv_from), g = conv_ufactor(conv_to);
        long long d = conv_gcd(f, g);
        f /= d; g /= d;
        long long neg = v < 0;
        long long av = neg ? -v : v;
        /* Avoid overflow for huge input by reducing against SCALE first. */
        long long d2 = conv_gcd(av, SCALE);
        av /= d2; long long sc = SCALE / d2;
        long long num = av * f;
        long long den = sc * g;
        if (den < 0) { den = -den; num = -num; }
        long long d3 = conv_gcd(num, den);
        if (d3 > 1) { num /= d3; den /= d3; }
        if (neg) num = -num;
        int n = 0;
        char tmp[32]; int t = 0;
        long long an = num < 0 ? -num : num;
        if (num < 0) conv_exact[n++] = '-';
        if (an == 0) tmp[t++] = '0';
        while (an > 0 && t < 30) { tmp[t++] = (char)('0' + an % 10); an /= 10; }
        while (t > 0 && n < 60) conv_exact[n++] = tmp[--t];
        if (den != 1) {
            conv_exact[n++] = '/';
            t = 0;
            while (den > 0 && t < 30) { tmp[t++] = (char)('0' + den % 10); den /= 10; }
            while (t > 0 && n < 62) conv_exact[n++] = tmp[--t];
        }
        conv_exact[n] = '\0';
    } else {
        format_conv(res, conv_exact, (int)sizeof conv_exact);
    }
}
static void conv_update(int logit) {
    conv_out[0] = '\0';
    conv_exact[0] = '\0';
    if (conv_len == 0) return;
    long long v = 0;
    if (!conv_parse(conv_buf, &v)) return;
    long long res = (conv_cat < 2 || conv_cat == 3)
        ? conv_ratio(v, conv_ufactor(conv_from), conv_ufactor(conv_to))
        : conv_from_base_temp(conv_to_base_temp(v));
    conv_make_exact(v, res);
    char num[48]; format_conv(res, num, (int)sizeof num);
    int n = 0;
    while (num[n] && n < 40) { conv_out[n] = num[n]; n++; }
    conv_out[n++] = ' ';
    const char *un = conv_uname(conv_to);
    for (int k = 0; un[k] && n < 47; k++) conv_out[n++] = un[k];
    conv_out[n] = '\0';
    if (logit) {
        serial_write("calc: conversion ");
        serial_write(conv_buf);
        serial_write(" ");
        serial_write(conv_uname(conv_from));
        serial_write(" = ");
        serial_write(num);
        serial_write(" ");
        serial_write(un);
        serial_write("\n");
        serial_write("calc: conversion exact ");
        serial_write(conv_exact);
        serial_write(" ");
        serial_write(un);
        serial_write(" arrondi ");
        serial_write(num);
        serial_write(" ");
        serial_write(un);
        serial_write("\n");
    }
}
static void conv_clear(void) {
    conv_len = 0; conv_buf[0] = '\0'; conv_out[0] = '\0'; conv_exact[0] = '\0';
}
static void conv_input_char(char c) {
    if (c == '-') {
        if (conv_len != 0) return;
    } else if (c == '.') {
        for (int i = 0; i < conv_len; i++) if (conv_buf[i] == '.') return;
        if (conv_len == 0) { conv_buf[conv_len++] = '0'; }
    } else if (!(c >= '0' && c <= '9')) return;
    if (conv_len >= (int)sizeof conv_buf - 1) return;
    conv_buf[conv_len++] = c; conv_buf[conv_len] = '\0';
    if (c == '-') { conv_out[0] = '\0'; return; }
    conv_update(1);
}
static void conv_backspace(void) {
    if (conv_len > 0) conv_buf[--conv_len] = '\0';
    conv_update(conv_len > 0);
}
static void conv_set_cat(int cat) {
    if (cat < 0 || cat > 3) return;
    conv_cat = cat;
    conv_defaults();
    conv_clear();
    serial_write("calc: conversion categorie ");
    serial_write(conv_cat == 1 ? "poids" : conv_cat_name(cat));
    serial_write("\n");
    if (conv_cat == 1) serial_write("calc: conversion categorie masse\n");
    if (conv_cat == 3) serial_write("calc: conversion devises hors ligne\n");
}

static void conv_cat_rect(int x, int y, int w, int h, int cat, int *bx, int *by, int *bw, int *bh) {
    int disp_h = h / 3, gap = 4;
    *bw = (w - 16 - 2 * gap) / 3;
    *bx = x + 8 + cat * (*bw + gap);
    *by = y + disp_h + 6;
    *bh = 26;
}
static void conv_unit_rect(int x, int y, int w, int h, int row, int idx, int *bx, int *by, int *bw, int *bh) {
    int disp_h = h / 3, gap = 4, n = conv_ucount();
    int left = x + 8 + 34, avail = w - 16 - 34;
    *bw = (avail - (n - 1) * gap) / n;
    *bx = left + idx * (*bw + gap);
    *by = y + disp_h + (row ? 68 : 38);
    *bh = 24;
}
static void conv_key_rect(int x, int y, int w, int h, int r, int c, int *bx, int *by, int *bw, int *bh) {
    int disp_h = h / 3, gap = 4;
    int top = y + disp_h + 100;
    *bw = (w - 16 - 3 * gap) / 4;
    *bh = (h - disp_h - 100 - 8 - 3 * gap) / 4;
    *bx = x + 8 + c * (*bw + gap);
    *by = top + r * (*bh + gap);
}
static const char *conv_key_label(int r, int c) {
    static const char *keys[4][4] = {
        { "7", "8", "9", "C" },
        { "4", "5", "6", "DEL" },
        { "1", "2", "3", "Inverser" },
        { "0", ".", "-", "Convertir" },
    };
    return keys[r][c];
}
static void conv_cur_rect(int x, int y, int w, int h, int *bx, int *by, int *bw, int *bh) {
    (void)h;
    *bx = x + w - 268; *by = y + 34; *bw = 78; *bh = 20;
}

/* date mode */
static int date_days_from_civil(int d, int m, int y) {
    if (m <= 2) { y--; m += 12; }
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static int date_valid(const char *s, int *d, int *m, int *y) {
    int n = 0; while (s[n]) n++;
    if (n != 8) return 0;
    *d = (s[0]-'0')*10 + (s[1]-'0');
    *m = (s[2]-'0')*10 + (s[3]-'0');
    *y = (s[4]-'0')*1000 + (s[5]-'0')*100 + (s[6]-'0')*10 + (s[7]-'0');
    if (*y < 1 || *y > 9999 || *m < 1 || *m > 12 || *d < 1) return 0;
    static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int md = mdays[*m-1];
    if (*m == 2) {
        int leap = (*y % 4 == 0 && *y % 100 != 0) || (*y % 400 == 0);
        if (leap) md = 29;
    }
    return *d <= md;
}
static void date_fmt(const char *s, char *out) {
    int n = 0; while (s[n] && n < 8) n++;
    if (n != 8) { out[0] = '?'; out[1] = '\0'; return; }
    int o = 0;
    out[o++] = s[0]; out[o++] = s[1]; out[o++] = '/';
    out[o++] = s[2]; out[o++] = s[3]; out[o++] = '/';
    for (int i = 4; i < 8; i++) out[o++] = s[i];
    out[o] = '\0';
}
static void date_compute(void) {
    int d1, m1, y1, d2, m2, y2;
    if (!date_valid(date_a, &d1, &m1, &y1) || !date_valid(date_b, &d2, &m2, &y2)) {
        date_result[0] = '?'; date_result[1] = '\0';
        serial_write("calc: date invalide\n");
        return;
    }
    int days = date_days_from_civil(d2, m2, y2) - date_days_from_civil(d1, m1, y1);
    if (days < 0) days = -days;
    char fa[12], fb[12]; date_fmt(date_a, fa); date_fmt(date_b, fb);
    serial_write("calc: date difference ");
    serial_write(fa); serial_write(" - "); serial_write(fb);
    serial_write(" = ");
    serial_write_dec((uint64_t)days);
    serial_write(" jours\n");
    int n = 0; char tmp[12]; int t = 0;
    if (days == 0) tmp[t++] = '0';
    while (days > 0 && t < 11) { tmp[t++] = (char)('0' + days % 10); days /= 10; }
    while (t > 0 && n < 60) date_result[n++] = tmp[--t];
    const char *suf = " jours"; for (int i = 0; suf[i] && n < 62; i++) date_result[n++] = suf[i];
    date_result[n] = '\0';
}
static void date_input(int ch) {
    char *f = date_focus ? date_b : date_a;
    int n = 0; while (f[n]) n++;
    if (ch >= '0' && ch <= '9') {
        if (n < 8) { f[n++] = (char)ch; f[n] = '\0'; }
        date_result[0] = '\0';
    } else if (ch == '\b' || ch == 127) {
        if (n > 0) f[--n] = '\0';
        date_result[0] = '\0';
    }
}
static void date_toggle(void) {
    if (date_mode) {
        date_mode = 0;
        serial_write("calc: mode standard\n");
    } else {
        date_mode = 1; conv = 0; prog = 0; graph = 0; hist_open = 0;
        date_result[0] = '\0';
        serial_write("calc: mode date\n");
        serial_write("calc: date champs Du/Au\n");
    }
}
static void conv_toggle(void) {
    if (conv) {
        conv = 0; sci = 0;
        serial_write("calc: mode standard\n");
    } else {
        conv = 1; sci = 0; prog = 0; graph = 0; hist_open = 0;
        conv_cat = 0; conv_defaults(); conv_clear();
        serial_write("calc: mode conversion\n");
    }
    calc_save();
}

static void prog_fmt(unsigned int v, int base, char *out, int cap) {
    static const char *dig = "0123456789ABCDEF";
    char tmp[40]; int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 39) { tmp[n++] = dig[v % (unsigned)base]; v /= (unsigned)base; }
    int o = 0;
    while (n > 0 && o < cap - 1) out[o++] = tmp[--n];
    out[o] = '\0';
}
static const char *prog_base_name(int b) {
    return b == 16 ? "HEX" : b == 10 ? "DEC" : b == 8 ? "OCT" : "BIN";
}
static const char *prog_op_name(int op) {
    return op == 1 ? "AND" : op == 2 ? "OR" : op == 3 ? "XOR" : op == 4 ? "SHL" : op == 5 ? "SHR" : "";
}
static void prog_log_value(const char *tag) {
    char hx[16], dc[16], oc[16], bn[40];
    prog_fmt(prog_val, 16, hx, sizeof hx);
    prog_fmt(prog_val, 10, dc, sizeof dc);
    prog_fmt(prog_val, 8, oc, sizeof oc);
    prog_fmt(prog_val, 2, bn, sizeof bn);
    serial_write("calc: programmeur "); serial_write(tag);
    serial_write(" dec="); serial_write(dc);
    serial_write(" hex="); serial_write(hx);
    serial_write(" oct="); serial_write(oc);
    serial_write(" bin="); serial_write(bn);
    serial_write("\n");
}
static void prog_toggle(void) {
    if (prog) {
        prog = 0; prog_base = 16; prog_val = prog_acc = 0; prog_op = 0; prog_fresh = 0;
        serial_write("calc: mode standard\n");
    } else {
        prog = 1; conv = 0; sci = 0; graph = 0; hist_open = 0;
        prog_base = 16; prog_val = prog_acc = 0; prog_op = 0; prog_fresh = 0;
        serial_write("calc: mode programmeur\n");
        prog_log_value("valeur");
    }
    calc_save();
}
static void graph_toggle(void)
{
    if (graph) {
        graph = 0;
        serial_write("calc: mode standard\n");
    } else {
        graph = 1; conv = 0; prog = 0; date_mode = 0; sci = 0; hist_open = 0;
        graph_fn[0] = '\0'; graph_fn_len = 0; graph_range = 10; graph_cn = 0;
        graph_px = 0; graph_py = 0; graph_table = 0;
        serial_write("calc: mode graphique\n");
        serial_write("calc: graph plage 10\n");
    }
    calc_save();
}
static void prog_set_base(int b) {
    if (b != 16 && b != 10 && b != 8 && b != 2) return;
    prog_base = b;
    serial_write("calc: programmeur base ");
    serial_write(prog_base_name(b));
    serial_write("\n");
}
static void prog_digit(int d) {
    if (d < 0 || d >= prog_base) return;
    if (prog_fresh) { prog_val = 0; prog_fresh = 0; }
    prog_val = prog_val * (unsigned)prog_base + (unsigned)d;
    prog_log_value("saisie");
}
static void prog_clear(void) {
    prog_val = 0; prog_acc = 0; prog_op = 0; prog_fresh = 0;
    serial_write("calc: programmeur cleare\n");
    prog_log_value("valeur");
}
static void prog_binary_op(int op) {
    prog_acc = prog_val;
    prog_op = op;
    prog_fresh = 1;
    serial_write("calc: programmeur operateur ");
    serial_write(prog_op_name(op));
    serial_write("\n");
}
static void prog_compute(void) {
    if (prog_op == 0) { prog_fresh = 1; return; }
    unsigned int a = prog_acc, b = prog_val, r = 0;
    int op = prog_op;
    if (op == 1) r = a & b;
    else if (op == 2) r = a | b;
    else if (op == 3) r = a ^ b;
    else if (op == 4) r = a << (b & 31u);
    else if (op == 5) r = a >> (b & 31u);
    prog_val = r;
    prog_op = 0; prog_fresh = 1;
    char hx[16], dc[16], oc[16], bn[40], dca[16], dcb[16];
    prog_fmt(r, 16, hx, sizeof hx);
    prog_fmt(r, 10, dc, sizeof dc);
    prog_fmt(r, 8, oc, sizeof oc);
    prog_fmt(r, 2, bn, sizeof bn);
    prog_fmt(a, 10, dca, sizeof dca);
    prog_fmt(b, 10, dcb, sizeof dcb);
    serial_write("calc: programmeur ");
    serial_write(prog_op_name(op));
    serial_write(" "); serial_write(dca);
    serial_write(" "); serial_write(dcb);
    serial_write(" = "); serial_write(dc);
    serial_write(" hex="); serial_write(hx);
    serial_write(" oct="); serial_write(oc);
    serial_write(" bin="); serial_write(bn);
    serial_write("\n");
}
static void prog_not(void) {
    unsigned int a = prog_val;
    prog_val = ~prog_val;
    prog_fresh = 1;
    char hx[16], dc[16], oc[16], bn[40], dca[16];
    prog_fmt(prog_val, 16, hx, sizeof hx);
    prog_fmt(prog_val, 10, dc, sizeof dc);
    prog_fmt(prog_val, 8, oc, sizeof oc);
    prog_fmt(prog_val, 2, bn, sizeof bn);
    prog_fmt(a, 10, dca, sizeof dca);
    serial_write("calc: programmeur NOT "); serial_write(dca);
    serial_write(" = "); serial_write(dc);
    serial_write(" hex="); serial_write(hx);
    serial_write(" oct="); serial_write(oc);
    serial_write(" bin="); serial_write(bn);
    serial_write("\n");
}
static void prog_btn_rect(int x, int y, int w, int h, int row, int col, int *bx, int *by, int *bw, int *bh) {
    int disp_h = h / 3, gap = 4;
    int top = y + disp_h + 6;
    int rh = (h - disp_h - 12 - 6 * 3) / 7;
    if (rh < 18) rh = 18;
    *bw = (w - 16 - 3 * gap) / 4;
    *bh = rh - 2;
    *bx = x + 8 + col * (*bw + gap);
    *by = top + row * (rh + gap);
}
static const char *prog_btn_label(int row, int col) {
    static const char *r0[4] = { "HEX", "DEC", "OCT", "BIN" };
    static const char *r1[4] = { "AND", "OR", "XOR", "NOT" };
    static const char *r2[4] = { "<<", ">>", "=", "CE" };
    static const char *r3[4] = { "7", "8", "9", "A" };
    static const char *r4[4] = { "4", "5", "6", "B" };
    static const char *r5[4] = { "1", "2", "3", "C" };
    static const char *r6[4] = { "0", "D", "E", "F" };
    if (row == 0) return r0[col];
    if (row == 1) return r1[col];
    if (row == 2) return r2[col];
    if (row == 3) return r3[col];
    if (row == 4) return r4[col];
    if (row == 5) return r5[col];
    return r6[col];
}

void calcwin_open(void){
    active=1; calc_changed=0; clear_all(); hist_open=0; hist_sel=-1; conv=0; prog=0;
    graph=0; graph_fn[0]='\0'; graph_fn_len=0; graph_range=10; graph_cn=0;
    graph_px=0; graph_py=0; graph_table=0;
    calc_load();
    serial_write("calc: ready\n");
}
int calcwin_active(void){ return active; }
void calcwin_close(void){
    if(!active) return;
    int changed = calc_changed;
    calc_changed = 0;
    calc_save();
    active=0;
    serial_write("calc: closed\n");
    if (changed) desktop_notify_calc_changed();
}

void calcwin_key(int ch){
    if(!active) return;
    if(ch=='q'||ch=='Q'||ch==17){ calcwin_close(); return; }
    calc_changed = 1;
    if(date_mode){
        if(ch >= '0' && ch <= '9'){ date_input(ch); return; }
        if(ch == '\b' || ch == 127){ date_input(ch); return; }
        if(ch == '\t' || ch == 't' || ch == 'T'){ date_focus = date_focus ? 0 : 1; serial_write(date_focus ? "calc: date champ Au\n" : "calc: date champ Du\n"); return; }
        if(ch == '\n' || ch == '='){ date_compute(); return; }
        if(ch == 'c' || ch == 'C' || ch == 27){ date_a[0]='\0'; date_b[0]='\0'; date_focus=0; date_result[0]='\0'; serial_write("calc: cleared\n"); return; }
        if(ch == 'd' || ch == 'D'){ date_toggle(); return; }
        return;
    }
    if(ch=='g'||ch=='G'){ graph_toggle(); return; }
    if(graph){
        if(ch=='\n'||ch=='\r'||ch=='='){ graph_plot(1); return; }
        if(ch=='\b'||ch==127){ if(graph_fn_len>0){ graph_fn_len--; graph_fn[graph_fn_len]='\0'; } return; }
        if(ch=='c'||ch=='C'||ch==27){ graph_fn[0]='\0'; graph_fn_len=0; graph_cn=0; serial_write("calc: cleared\n"); return; }
        if(ch=='z'||ch=='Z'){
            int idx=0;
            for(int i=0;i<4;i++) if(graph_ranges[i]==graph_range) idx=i;
            graph_range=graph_ranges[(idx+1)&3];
            serial_write("calc: graph plage "); serial_write_dec((uint64_t)graph_range); serial_write("\n");
            if(graph_fn[0]) graph_plot(1); else calc_save();
            return;
        }
        if(ch=='['){ graph_zoom(1); return; }
        if(ch==']'){ graph_zoom(-1); return; }
        if(ch=='v'||ch=='V'){ graph_table_toggle(); return; }
        if(ch==0x1E){ int d=graph_range/4; if(d<1)d=1; graph_pan(0, d); return; }
        if(ch==0x1F){ int d=graph_range/4; if(d<1)d=1; graph_pan(0, -d); return; }
        if(ch==0x1D){ int d=graph_range/4; if(d<1)d=1; graph_pan(d, 0); return; }
        if(ch==0x1C){ int d=graph_range/4; if(d<1)d=1; graph_pan(-d, 0); return; }
        if(ch=='a'||ch=='A'){ graph_tok("abs("); return; }
        if(ch=='n'||ch=='N'){ graph_tok("exp("); return; }
        if(ch=='p'||ch=='P'){ graph_tok("pi"); return; }
        if(ch=='e'||ch=='E'){ graph_tok("e"); return; }
        if(ch=='s'||ch=='S'){ graph_tok("sin("); return; }
        if(ch=='o'||ch=='O'){ graph_tok("cos("); return; }
        if(ch=='t'||ch=='T'){ graph_tok("tan("); return; }
        if(ch=='l'||ch=='L'){ graph_tok("ln("); return; }
        if(ch=='r'||ch=='R'){ graph_tok("sqrt("); return; }
        if(ch=='x'||ch=='X'||(ch>='0'&&ch<='9')||ch=='.'||ch=='+'||ch=='-'||ch=='*'||ch=='/'||ch=='^'||ch=='('||ch==')'||ch=='%'){
            graph_input_char((char)ch);
            return;
        }
        return;
    }
    if(ch=='d'||ch=='D'){ date_toggle(); return; }
    if(ch=='u'||ch=='U'){ conv_toggle(); return; }
    if(conv){
        if(ch=='v'||ch=='V'){ conv_set_cat(conv_cat == 3 ? 0 : 3); return; }
        if(ch>='0'&&ch<='9'){ conv_input_char((char)ch); return; }
        if(ch=='.'||ch=='-'){ conv_input_char((char)ch); return; }
        if(ch=='\b'){ conv_backspace(); return; }
        if(ch=='\n'||ch=='='){ conv_update(1); return; }
        if(ch=='c'||ch=='C'||ch==27){ conv_clear(); serial_write("calc: cleared\n"); return; }
        return;
    }
    if(prog){
        if(ch>='0'&&ch<='9'){ prog_digit(ch-'0'); return; }
        if(ch>='a'&&ch<='f'){ prog_digit(ch-'a'+10); return; }
        if(ch>='A'&&ch<='F'){ prog_digit(ch-'A'+10); return; }
        if(ch=='\n'||ch=='='){ prog_compute(); return; }
        if(ch=='~'){ prog_not(); return; }
        if(ch=='&'){ prog_binary_op(1); return; }
        if(ch=='|'){ prog_binary_op(2); return; }
        if(ch=='^'){ prog_binary_op(3); return; }
        if(ch=='<'){ prog_binary_op(4); return; }
        if(ch=='>'){ prog_binary_op(5); return; }
        if(ch=='c'||ch=='C'||ch==27){ prog_clear(); return; }
        if(ch=='\b'){ prog_val = 0; prog_log_value("valeur"); return; }
        return;
    }
    if(ch=='s'||ch=='S'){
        sci=!sci;
        calc_save();
        serial_write(sci?"calc: mode scientifique\n":"calc: mode standard\n");
        return;
    }
    if(ch=='h'||ch=='H'){
        hist_open=!hist_open;
        serial_write(hist_open?"calc: historique ouvert\n":"calc: historique ferme\n");
        return;
    }
    if(ch=='l'||ch=='L'){
        int hi = (hist_sel >= 0 && hist_sel < hist_n) ? hist_sel : 0;
        if (hist_n <= 0) { serial_write("calc: historique aucune selection\n"); return; }
        char tmp[256]; int ti = 0;
        while (hist[hi][ti] && hist[hi][ti] != '=' && ti < 254) { tmp[ti] = hist[hi][ti]; ti++; }
        while (ti > 0 && tmp[ti-1] == ' ') ti--;
        tmp[ti] = '\0';
        for (int i = 0; i <= ti; i++) expr[i] = tmp[i];
        expr_len = ti; disp[0] = '\0'; result_shown = 0; err = 0;
        serial_write("calc: historique expression ");
        serial_write(expr);
        serial_write("\n");
        calc_save();
        return;
    }
    if(ch=='c'||ch=='C'){ clear_all(); serial_write("calc: cleared\n"); return; }
    if(ch=='m'||ch=='M'){ mem_store(); return; }
    if(ch=='r'||ch=='R'){ mem_recall(); return; }
    if(ch=='n'||ch=='N'){ mem_clear(); return; }
    if(ch=='e'||ch=='E'){ handle_label("e"); return; }
    if(ch=='p'||ch=='P'){ handle_label("pi"); return; }
    if(ch>='0'&&ch<='9'){ char s[2]={ch,0}; handle_label(s); return; }
    if(ch=='.'){ handle_label("."); return; }
    if(ch=='+'||ch=='-'||ch=='*'||ch=='/'){ char s[2]={ch,0}; handle_label(s); return; }
    if(ch=='%'){ handle_label("%"); return; }
    if(ch=='^'){ handle_label("x^y"); return; }
    if(ch=='!'){ handle_label("n!"); return; }
    if(ch=='('||ch==')'){ char s[2]={ch,0}; handle_label(s); return; }
    if(ch=='\n'||ch=='='){ handle_label("="); return; }
    if(ch=='\b' || ch==127){ handle_label("DEL"); return; }
    if(ch==27){ clear_all(); serial_write("calc: cleared\n"); return; }
}

/* button geometry */
static void btn_rect(int wx,int wy,int ww,int wh,int r,int c,int *x,int *y,int *w,int *h){
    int pad=6; int top=wy+ (wh/3); /* display area top third */
    /* grid area */
    int gx=wx+pad, gy=top+pad;
    int gw=ww-2*pad, gh=wh - (wh/3) - 2*pad;
    if(hist_open){ gw=ww/2-2*pad; }
    int nr=nrows(), nc=ncols();
    int bw=gw/nc, bh=gh/nr;
    *x=gx+c*bw; *y=gy+r*bh; *w=bw-4; *h=bh-4;
}

static void graph_range_btn(int x, int y, int w, int h, int i, int *bx, int *by, int *bw, int *bh)
{
    (void)h;
    int rw = (w - 124) / 4;
    if (rw > 57) rw = 57;
    if (rw < 24) rw = 24;
    *bh = 32;
    *by = y + h - 44;
    *bw = rw;
    *bx = x + 4 + i * (rw + 2);
}
static void graph_table_btn(int x, int y, int w, int h, int *bx, int *by, int *bw, int *bh)
{
    *bw = 42;
    *bh = 32;
    *bx = x + w - 118;
    *by = y + h - 44;
}
static void graph_trace_btn(int x, int y, int w, int h, int *bx, int *by, int *bw, int *bh)
{
    *bw = 64;
    *bh = 32;
    *bx = x + w - 72;
    *by = y + h - 44;
}

void calcwin_click(int mx,int my,int wx,int wy,int ww,int wh){
    if(!active) return;
    calc_changed = 1;
    if(date_mode){
        int fx=wx+12, fy=wy+ (wh/3) + 16;
        if(mx>=fx && mx<fx+ww-24 && my>=fy && my<fy+46){
            date_focus = (my >= fy + 24) ? 1 : 0;
            serial_write(date_focus ? "calc: date champ Au\n" : "calc: date champ Du\n");
            return;
        }
        int bx=wx+8, by=wy+wh-40, bw=ww-16, bh=26;
        if(mx>=bx && mx<bx+bw && my>=by && my<by+bh){ date_compute(); return; }
        return;
    }
    if(graph){
        if(mx>=wx+8 && mx<wx+98 && my>=wy+8 && my<wy+30){ graph_toggle(); return; }
        for(int i=0;i<4;i++){
            int bx,by,bw,bh; graph_range_btn(wx,wy,ww,wh,i,&bx,&by,&bw,&bh);
            if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){
                graph_range=graph_ranges[i];
                serial_write("calc: graph plage "); serial_write_dec((uint64_t)graph_range); serial_write("\n");
                if(graph_fn[0]) graph_plot(1); else calc_save();
                return;
            }
        }
        int bx,by,bw,bh; graph_table_btn(wx,wy,ww,wh,&bx,&by,&bw,&bh);
        if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){ graph_table_toggle(); return; }
        graph_trace_btn(wx,wy,ww,wh,&bx,&by,&bw,&bh);
        if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){ graph_plot(1); return; }
        return;
    }
    /* date button in standard mode (left, second row) */
    if(!conv && !prog && mx>=wx+8 && mx<wx+84 && my>=wy+34 && my<wy+54){
        date_toggle(); return;
    }
    /* graphique button, between Date and Programmeur */
    if(!conv && !prog && mx>=wx+90 && mx<wx+170 && my>=wy+34 && my<wy+54){
        graph_toggle(); return;
    }
    /* conversion toggle button below the history button */
    int cvx=wx+ww-92, cvy=wy+34, cvw=84, cvh=20;
    if(mx>=cvx&&mx<cvx+cvw&&my>=cvy&&my<cvy+cvh){ conv_toggle(); return; }
    /* programmer mode toggle button, left of Conversion */
    int pgx=wx+ww-182;
    if(mx>=pgx&&mx<pgx+84&&my>=cvy&&my<cvy+cvh){ prog_toggle(); return; }
    /* history toggle button: top right of display */
    int hx=wx+ww-60, hy=wy+8, hw=52, hh=22;
    if(!conv && !prog && mx>=hx&&mx<hx+hw&&my>=hy&&my<hy+hh){
        hist_open=!hist_open;
        serial_write(hist_open ? "calc: historique ouvert\n" : "calc: historique ferme\n");
        return;
    }
    /* sci toggle */
    int sx=wx+8, sy=wy+8, sw=90, sh=22;
    if(mx>=sx&&mx<sx+sw&&my>=sy&&my<sy+sh){
        if (conv) { conv_toggle(); return; }
        if (prog) { prog_toggle(); return; }
        sci=!sci; calc_save(); serial_write(sci?"calc: mode scientifique\n":"calc: mode standard\n"); return;
    }
    if(conv){
        int cbx,cby,cbw,cbh; conv_cur_rect(wx,wy,ww,wh,&cbx,&cby,&cbw,&cbh);
        if(mx>=cbx&&mx<cbx+cbw&&my>=cby&&my<cby+cbh){ conv_set_cat(conv_cat == 3 ? 0 : 3); return; }
        for(int i=0;i<3;i++){
            int bx,by,bw,bh; conv_cat_rect(wx,wy,ww,wh,i,&bx,&by,&bw,&bh);
            if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){ conv_set_cat(i); return; }
        }
        int n=conv_ucount();
        for(int row=0;row<2;row++){
            for(int i=0;i<n;i++){
                int bx,by,bw,bh; conv_unit_rect(wx,wy,ww,wh,row,i,&bx,&by,&bw,&bh);
                if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){
                    if(row==0) conv_from=i; else conv_to=i;
                    serial_write("calc: conversion unite ");
                    serial_write(row==0?"source ":"cible ");
                    serial_write(conv_uname(i));
                    serial_write("\n");
                    conv_update(conv_len>0);
                    return;
                }
            }
        }
        for(int r=0;r<4;r++){
            for(int c=0;c<4;c++){
                int bx,by,bw,bh; conv_key_rect(wx,wy,ww,wh,r,c,&bx,&by,&bw,&bh);
                if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){
                    const char *lab=conv_key_label(r,c);
                    if(lab[0]>='0'&&lab[0]<='9'&&lab[1]=='\0') conv_input_char(lab[0]);
                    else if(lab[0]=='.'&&lab[1]=='\0') conv_input_char('.');
                    else if(lab[0]=='-'&&lab[1]=='\0') conv_input_char('-');
                    else if(lab[0]=='C'&&lab[1]=='\0'){ conv_clear(); serial_write("calc: cleared\n"); }
                    else if(lab[0]=='D'){ conv_backspace(); }
                    else if(lab[0]=='I'){ int t=conv_from; conv_from=conv_to; conv_to=t; serial_write("calc: conversion inverse\n"); conv_update(conv_len>0); }
                    else if(lab[0]=='C'&&lab[1]=='o'){ conv_update(1); }
                    return;
                }
            }
        }
        return;
    }
    if(prog){
        for(int r=0;r<7;r++){
            for(int c=0;c<4;c++){
                int bx,by,bw,bh;
                prog_btn_rect(wx,wy,ww,wh,r,c,&bx,&by,&bw,&bh);
                if(mx>=bx&&mx<bx+bw&&my>=by&&my<by+bh){
                    const char *lab=prog_btn_label(r,c);
                    if(r==0) prog_set_base(c==0?16:c==1?10:c==2?8:2);
                    else if(r==1){ if(c==0) prog_binary_op(1); else if(c==1) prog_binary_op(2); else if(c==2) prog_binary_op(3); else prog_not(); }
                    else if(r==2){ if(c==0) prog_binary_op(4); else if(c==1) prog_binary_op(5); else if(c==2) prog_compute(); else prog_clear(); }
                    else {
                        int d = 0;
                        if(lab[0]>='0'&&lab[0]<='9') d = lab[0]-'0';
                        else if(lab[0]>='A'&&lab[0]<='F') d = lab[0]-'A'+10;
                        prog_digit(d);
                    }
                    return;
                }
            }
        }
        return;
    }
    /* memory buttons: M+, M-, MR, MC */
    if(my>=sy&&my<sy+sh){
        if(mx>=wx+104&&mx<wx+148){ mem_store(); return; }
        if(mx>=wx+152&&mx<wx+196){ mem_sub(); return; }
        if(mx>=wx+200&&mx<wx+244){ mem_recall(); return; }
        if(mx>=wx+248&&mx<wx+292){ mem_clear(); return; }
    }
    /* history panel clicks */
    if(hist_open){
        int px=wx+ww/2, py=wy+ (wh/3);
        int maxrows=(wh - wh/3 - 24 - 40)/18;
        if(maxrows<1) maxrows=1;
        for(int i=0;i<hist_n && i<maxrows;i++){
            int ry=py+38+i*18;
            if(mx>=px+6 && mx<px+ww/2-6 && my>=ry-2 && my<ry+16){
                hist_sel=i;
                serial_write("calc: historique selection ");
                serial_write_dec((uint64_t)i);
                serial_write("\n");
                return;
            }
        }
        int bx=px+8, by=wy+wh-34, bw=ww/2-16, bh=26;
        if(mx>=bx && mx<bx+bw && my>=by && my<by+bh){
            if(hist_sel<0 || hist_sel>=hist_n){
                serial_write("calc: historique aucune selection\n");
                return;
            }
            char *eq=NULL;
            for(int _k=0; hist[hist_sel][_k]; _k++){ if(hist[hist_sel][_k]=='='){ eq=&hist[hist_sel][_k]; break; } }
            if(eq){
                eq+=2;
                int _i=0; while(eq[_i] && _i<255){ expr[_i]=eq[_i]; _i++; }
                expr[_i]='\0'; expr_len=_i; disp[0]='\0'; result_shown=0; err=0;
                serial_write("calc: historique reprise ");
                serial_write(expr);
                serial_write("\n");
                calc_save();
            }
            return;
        }
    }
    /* grid */
    int nr=nrows(), nc=ncols();
    for(int r=0;r<nr;r++){
        for(int c=0;c<nc;c++){
            int x,y,w,h; btn_rect(wx,wy,ww,wh,r,c,&x,&y,&w,&h);
            if(mx>=x&&mx<x+w&&my>=y&&my<y+h){
                handle_label(L(r,c));
                return;
            }
        }
    }
}

static int calc_is_op(const char *lab)
{
    if (!lab || !lab[0]) return 0;
    if (lab[0] == '*' || lab[0] == '/' || lab[0] == '-' || lab[0] == '+' ||
        lab[0] == '=' || lab[0] == '%') return 1;
    return strcmp(lab, "1/x") == 0 || strcmp(lab, "x2") == 0 ||
           strcmp(lab, "sqrt") == 0 || strcmp(lab, "+/-") == 0 ||
           strcmp(lab, "x^y") == 0 || strcmp(lab, "CE") == 0 ||
           strcmp(lab, "C") == 0 || strcmp(lab, "DEL") == 0;
}

static void calc_key(int bx, int by, int bw, int bh, const char *lab, int hot, int primary)
{
    if (!lab || !lab[0]) return;
    int r = 5;
    if (primary && !gfx_contrast_on()) {
        gfx_round_rect(bx, by, bw, bh, r, hot ? w11_accent_deep() : w11_accent());
        uint32_t ink = w11_is_dark() ? gfx_rgb(0x0A, 0x0A, 0x0A) : w11_white();
        int lw = gfx_text_ui_bold_width(lab);
        gfx_text_ui_bold(bx + (bw - lw) / 2, by + (bh - 14) / 2, lab, ink);
        return;
    }
    if (primary) {
        w11_box(bx, by, bw, bh, r, hot ? gfx_rgb(0xFF, 0xD7, 0x00) : gfx_rgb(0xFF, 0xC8, 0x00), gfx_rgb(0xFF, 0xD7, 0x00));
        int lw = gfx_text_ui_bold_width(lab);
        gfx_text_ui_bold(bx + (bw - lw) / 2, by + (bh - 14) / 2, lab, gfx_rgb(0, 0, 0));
        return;
    }
    int isdigit = (lab[0] >= '0' && lab[0] <= '9' && lab[1] == '\0') ||
                  (lab[0] == '.' && lab[1] == '\0') || strcmp(lab, "+/-") == 0;
    uint32_t fill = isdigit ? w11_card() : w11_layer();
    if (hot) fill = w11_hover();
    w11_box(bx, by, bw, bh, r, fill, w11_border());
    uint32_t ink = calc_is_op(lab) && !isdigit ? w11_ink() : w11_ink();
    int lw = gfx_text_ui_width(lab);
    gfx_text_ui(bx + (bw - lw) / 2, by + (bh - 14) / 2, lab, ink);
}

void calcwin_draw(int x,int y,int w,int h){
    if(!active) return;
    int mx = mouse_x(), my = mouse_y();
    int disp_h = h / 3;
    draw_w = w; draw_h = h;
    gfx_fill(x, y, w, h, w11_bg());

    if (date_mode) {
        w11_panel(x + 8, y + 8, w - 16, disp_h - 12, 8);
        w11_button(x + 14, y + 14, 82, 24, "Date", 0, 1, 1);
        gfx_text_ui(x + 14, y + 48, "Du :", w11_muted());
        gfx_text_ui(x + 14, y + 72, "Au :", w11_muted());
        char fa[12], fb[12]; date_fmt(date_a, fa); date_fmt(date_b, fb);
        if(!date_a[0]) { fa[0]='j'; fa[1]='j'; fa[2]='/'; fa[3]='m'; fa[4]='m'; fa[5]='/'; fa[6]='a'; fa[7]='a'; fa[8]='a'; fa[9]='a'; fa[10]='\0'; }
        if(!date_b[0]) { fb[0]='j'; fb[1]='j'; fb[2]='/'; fb[3]='m'; fb[4]='m'; fb[5]='/'; fb[6]='a'; fb[7]='a'; fb[8]='a'; fb[9]='a'; fb[10]='\0'; }
        int fx = x + 70, fy = y + 44;
        w11_box(fx, fy, w - 84, 22, 4, date_focus == 0 ? w11_field() : w11_card(), date_focus == 0 ? w11_accent() : w11_border_strong());
        gfx_text_ui(fx + 8, fy + 4, fa, w11_ink());
        w11_box(fx, fy + 26, w - 84, 22, 4, date_focus == 1 ? w11_field() : w11_card(), date_focus == 1 ? w11_accent() : w11_border_strong());
        gfx_text_ui(fx + 8, fy + 30, fb, w11_ink());
        if (date_result[0]) {
            int tw = gfx_text_ui_bold_width(date_result);
            gfx_text_ui_bold(x + w - 18 - tw, y + disp_h - 32, date_result, w11_ink());
        } else {
            gfx_text_ui(x + 18, y + disp_h - 32, "Difference entre deux dates", w11_muted());
        }
        int bx = x + 10, by = y + h - 44, bw = w - 20, bh = 32;
        w11_button(bx, by, bw, bh, "Calculer la difference", mx >= bx && mx < bx + bw && my >= by && my < by + bh, 1, 1);
        gfx_text_ui(x + 14, y + disp_h + 92, "Saisir jjmmaaaa, Tab: champ, Entree: calculer", w11_muted());
        return;
    }

    if (conv) {
        w11_panel(x + 8, y + 8, w - 16, disp_h - 12, 8);
        w11_button(x + 14, y + 14, 82, 24, "Standard", mx >= x + 8 && mx < x + 98 && my >= y + 8 && my < y + 30, 0, 1);
        w11_button(x + w - 184, y + 34, 84, 22, "Programmeur", 0, 0, 1);
        w11_button(x + w - 94, y + 34, 84, 22, "Conversion", 0, 1, 1);
        int cbx,cby,cbw,cbh; conv_cur_rect(x,y,w,h,&cbx,&cby,&cbw,&cbh);
        int selc = conv_cat == 3;
        w11_button(cbx, cby, cbw, cbh, "Devises", 0, selc, 1);
        char inl[72]; int n=0; const char *pre="Valeur : ";
        for(int i=0;pre[i];i++) inl[n++]=pre[i];
        const char *src=conv_len?conv_buf:"0";
        for(int i=0;src[i]&&n<56;i++) inl[n++]=src[i];
        inl[n++]=' ';
        const char *fu=conv_uname(conv_from);
        for(int i=0;fu[i]&&n<66;i++) inl[n++]=fu[i];
        inl[n]='\0';
        gfx_text_ui(x + 16, y + 42, inl, w11_muted());
        if (conv_out[0]) {
            char resl[64]; int rn=0; resl[rn++]='='; resl[rn++]=' ';
            for(int i=0;conv_out[i]&&rn<62;i++) resl[rn++]=conv_out[i];
            resl[rn]='\0';
            int tw = gfx_text_ui_bold_width(resl);
            gfx_text_ui_bold(x + w - 16 - tw, y + disp_h - 34, resl, w11_ink());
            if (conv_exact[0]) {
                char exl[84]; int en=0;
                const char *ep="Exact : ";
                for(int i=0;ep[i];i++) exl[en++]=ep[i];
                for(int i=0;conv_exact[i]&&en<70;i++) exl[en++]=conv_exact[i];
                exl[en++]=' ';
                const char *eu=conv_uname(conv_to);
                for(int i=0;eu[i]&&en<80;i++) exl[en++]=eu[i];
                exl[en]='\0';
                gfx_text_ui(x + 16, y + disp_h - 56, exl, w11_accent());
            }
        } else {
            const char *rh = "= ?";
            gfx_text_ui(x + w - 16 - gfx_text_ui_width(rh), y + disp_h - 34, rh, w11_muted());
        }
        static const char *cats[3] = { "Longueur", "Masse", "Temperature" };
        for (int i = 0; i < 3; i++) {
            int bx,by,bw,bh; conv_cat_rect(x,y,w,h,i,&bx,&by,&bw,&bh);
            int sel = conv_cat == i;
            int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
            if (sel) { gfx_round_rect(bx, by, bw, bh, 5, w11_accent()); }
            else w11_button(bx, by, bw, bh, cats[i], hot, 0, 1);
            int lw = gfx_text_ui_width(cats[i]);
            if (sel) gfx_text_ui(bx + (bw - lw) / 2, by + 7, cats[i], w11_is_dark() ? gfx_rgb(0,0,0) : w11_white());
        }
        gfx_text_ui(x + 12, y + disp_h + 48, "De", w11_muted());
        gfx_text_ui(x + 12, y + disp_h + 78, "Vers", w11_muted());
        int un = conv_ucount();
        for (int row = 0; row < 2; row++) {
            for (int i = 0; i < un; i++) {
                int bx,by,bw,bh; conv_unit_rect(x,y,w,h,row,i,&bx,&by,&bw,&bh);
                int sel = (row == 0 ? conv_from : conv_to) == i;
                int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
                const char *lab = conv_uname(i);
                if (sel) gfx_round_rect(bx, by, bw, bh, 5, w11_accent());
                else w11_button(bx, by, bw, bh, lab, hot, 0, 1);
                int lw = gfx_text_ui_width(lab);
                if (sel) gfx_text_ui(bx + (bw - lw) / 2, by + 6, lab, w11_is_dark() ? gfx_rgb(0,0,0) : w11_white());
            }
        }
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                int bx,by,bw,bh; conv_key_rect(x,y,w,h,r,c,&bx,&by,&bw,&bh);
                int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
                const char *lab = conv_key_label(r, c);
                calc_key(bx, by, bw, bh, lab, hot, strcmp(lab, "=") == 0);
            }
        }
        return;
    }

    if (prog) {
        w11_panel(x + 8, y + 8, w - 16, disp_h - 12, 8);
        w11_button(x + 14, y + 14, 82, 24, "Standard", mx >= x + 8 && mx < x + 98 && my >= y + 8 && my < y + 30, 0, 1);
        w11_button(x + w - 184, y + 34, 84, 22, "Programmeur", 0, 1, 1);
        w11_button(x + w - 94, y + 34, 84, 22, "Conversion", 0, 0, 1);
        char hx[16], dc[16], oc[16], bn[40], act[40];
        prog_fmt(prog_val,16,hx,sizeof hx);
        prog_fmt(prog_val,10,dc,sizeof dc);
        prog_fmt(prog_val,8,oc,sizeof oc);
        prog_fmt(prog_val,2,bn,sizeof bn);
        prog_fmt(prog_val,prog_base,act,sizeof act);
        gfx_text_ui(x + 16, y + 42, "Base :", w11_muted());
        gfx_text_ui(x + 62, y + 42, prog_base_name(prog_base), w11_accent());
        int aw2 = gfx_text_ui_bold_width(act);
        gfx_text_ui_bold(x + w - 18 - aw2, y + 56, act, w11_ink());
        char l1[96]; int n=0;
        const char *p1="HEX "; for(int i=0;p1[i];i++) l1[n++]=p1[i]; for(int i=0;hx[i]&&n<88;i++) l1[n++]=hx[i];
        const char *p2="  DEC "; for(int i=0;p2[i];i++) l1[n++]=p2[i]; for(int i=0;dc[i]&&n<88;i++) l1[n++]=dc[i];
        l1[n]='\0';
        gfx_text_ui(x + 16, y + disp_h - 48, l1, w11_muted());
        n=0; const char *p3="OCT "; for(int i=0;p3[i];i++) l1[n++]=p3[i]; for(int i=0;oc[i]&&n<40;i++) l1[n++]=oc[i];
        const char *p4="  BIN "; for(int i=0;p4[i];i++) l1[n++]=p4[i]; for(int i=0;bn[i]&&n<92;i++) l1[n++]=bn[i];
        l1[n]='\0';
        gfx_text_ui(x + 16, y + disp_h - 32, l1, w11_muted());
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 4; c++) {
                int bx,by,bw,bh;
                prog_btn_rect(x,y,w,h,r,c,&bx,&by,&bw,&bh);
                int sel = (r == 0 && ((c == 0 && prog_base == 16) || (c == 1 && prog_base == 10) || (c == 2 && prog_base == 8) || (c == 3 && prog_base == 2)));
                int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
                const char *lab = prog_btn_label(r, c);
                if (sel) {
                    gfx_round_rect(bx, by, bw, bh, 5, w11_accent());
                    int lw = gfx_text_ui_width(lab);
                    gfx_text_ui(bx + (bw - lw) / 2, by + (bh - 14) / 2, lab, w11_is_dark() ? gfx_rgb(0,0,0) : w11_white());
                } else {
                    calc_key(bx, by, bw, bh, lab, hot, (r == 2 && c == 2));
                }
            }
        }
        return;
    }

    if (graph) {
        int gw, gh; graph_geom(w, h, &gw, &gh);
        w11_panel(x + 8, y + 8, w - 16, 68, 8);
        int hot_std = mx >= x + 8 && mx < x + 98 && my >= y + 8 && my < y + 30;
        w11_button(x + 8, y + 8, 90, 22, "Standard", hot_std, 0, 1);
        gfx_text_ui_bold(x + 106, y + 13, "Graphique", w11_ink());
        {
            char rl[24]; int rn = 0;
            rl[rn++]='+'; rl[rn++]='/'; rl[rn++]='-';
            int rv = graph_range;
            char digs[8]; int dn = 0;
            if (rv == 0) digs[dn++] = '0';
            while (rv > 0 && dn < 7) { digs[dn++] = (char)('0' + rv % 10); rv /= 10; }
            while (dn > 0) rl[rn++] = digs[--dn];
            rl[rn] = '\0';
            gfx_text_ui(x + w - 16 - gfx_text_ui_width(rl), y + 13, rl, w11_muted());
        }
        w11_box(x + 16, y + 42, w - 32, 26, 5, w11_field(), w11_accent());
        {
            char fl[84]; int fn = 0;
            fl[fn++]='y'; fl[fn++]=' '; fl[fn++]='='; fl[fn++]=' ';
            for (int i = 0; graph_fn[i] && fn < 80; i++) fl[fn++] = graph_fn[i];
            if (!graph_fn[0]) fl[fn++] = '?';
            fl[fn] = '\0';
            gfx_text_ui(x + 24, y + 48, fl, graph_fn[0] ? w11_ink() : w11_muted());
        }
        int py = y + 78, ph = h - 78 - 48;
        w11_box(x + 8, py, w - 16, ph, 6, w11_card(), w11_border_strong());
        int gx0 = x + 20, gy0 = py + 12;
        int step = graph_range >= 40 ? 10 : graph_range >= 20 ? 5 : graph_range >= 10 ? 2 : 1;
        int xmin = graph_px - graph_range, xmax = graph_px + graph_range;
        int ymin = graph_py - graph_range, ymax = graph_py + graph_range;
        for (int v = xmin; v <= xmax; v++) {
            if (((v % step) + step) % step != 0) continue;
            int px = gx0 + (int)(((long long)(v - xmin) * (gw - 1)) / (2 * graph_range));
            gfx_fill(px, gy0, 1, gh, w11_border());
        }
        for (int v = ymin; v <= ymax; v++) {
            if (((v % step) + step) % step != 0) continue;
            int pyy = gy0 + (int)(((long long)(ymax - v) * gh) / (2 * graph_range));
            gfx_fill(gx0, pyy, gw, 1, w11_border());
        }
        int ax = gx0 + gw / 2, ay = gy0 + gh / 2;
        if (0 >= xmin && 0 <= xmax)
            ax = gx0 + (int)(((long long)(0 - xmin) * (gw - 1)) / (2 * graph_range));
        if (0 >= ymin && 0 <= ymax)
            ay = gy0 + (int)(((long long)(ymax - 0) * gh) / (2 * graph_range));
        if (0 >= xmin && 0 <= xmax)
            gfx_fill(ax, gy0, 1, gh, w11_border_strong());
        if (0 >= ymin && 0 <= ymax)
            gfx_fill(gx0, ay, gw, 1, w11_border_strong());
        if (graph_fn[0] && (graph_cn == 0 || graph_cw != gw || graph_ch != gh || graph_cr != graph_range || graph_cpx != graph_px || graph_cpy != graph_py || strcmp(graph_cf, graph_fn) != 0))
            graph_plot(0);
        if (graph_fn[0] && graph_cn > 1 && graph_cw == gw && graph_ch == gh && graph_cr == graph_range && graph_cpx == graph_px && graph_cpy == graph_py && strcmp(graph_cf, graph_fn) == 0) {
            for (int i = 0; i < graph_cn - 1; i++) {
                short y0 = graph_cy[i], y1 = graph_cy[i + 1];
                if (y0 < 0 && y1 < 0) continue;
                int px = gx0 + i * 2;
                if (y0 >= 0 && y1 >= 0) {
                    int top = y0 < y1 ? y0 : y1;
                    int bot = y0 < y1 ? y1 : y0;
                    int hh = bot - top + 2;
                    if (hh > gh) hh = gh;
                    gfx_fill(px, gy0 + top, 2, hh, w11_accent());
                } else {
                    int yy = y0 >= 0 ? y0 : y1;
                    gfx_fill(px, gy0 + yy, 2, 2, w11_accent());
                }
            }
        } else if (!graph_fn[0]) {
            const char *hint = "Saisir f(x) puis Entree pour tracer";
            gfx_text_ui(x + (w - gfx_text_ui_width(hint)) / 2, ay - 6, hint, w11_muted());
        }
        if (graph_table && graph_fn[0]) {
            int tw = 128, th = 9 * 16 + 26;
            int tx0 = gx0 + gw - tw - 6, ty0 = gy0 + 6;
            if (th < gh - 4 && gw > tw + 40) {
                w11_box(tx0, ty0, tw, th, 5, w11_card(), w11_border());
                gfx_text_ui_bold(tx0 + 8, ty0 + 6, "Table", w11_ink());
                for (int j = -2; j <= 2; j++) {
                    int xi = graph_px + (j * graph_range) / 2;
                    long long xv = (long long)xi * SCALE, yv = 0;
                    char row[48]; int rn = 0;
                    const char *p1 = "x=";
                    while (*p1) row[rn++] = *p1++;
                    int xa = xi < 0 ? -xi : xi;
                    if (xi < 0) row[rn++] = '-';
                    char d[8]; int dn = 0;
                    if (xa == 0) d[dn++] = '0';
                    while (xa > 0 && dn < 7) { d[dn++] = (char)('0' + xa % 10); xa /= 10; }
                    while (dn > 0) row[rn++] = d[--dn];
                    row[rn++] = ' '; row[rn++] = ' ';
                    const char *p2 = "y=";
                    while (*p2) row[rn++] = *p2++;
                    if (graph_parse(xv, &yv)) {
                        char yb[24]; format_fixed(yv, yb, (int)sizeof yb);
                        for (int q = 0; yb[q] && rn < 46; q++) row[rn++] = yb[q];
                    } else { row[rn++] = '-'; }
                    row[rn] = '\0';
                    gfx_text_ui(tx0 + 8, ty0 + 26 + (j + 2) * 16, row, w11_ink());
                }
            }
        }
        for (int i = 0; i < 4; i++) {
            int bx,by,bw,bh; graph_range_btn(x, y, w, h, i, &bx, &by, &bw, &bh);
            char lab[12]; int ln = 0;
            lab[ln++]='-'; int rv = graph_ranges[i];
            if (rv >= 10) { lab[ln++] = (char)('0' + rv / 10); lab[ln++] = '0'; } else lab[ln++] = (char)('0' + rv);
            lab[ln++]='/'; lab[ln++]='+';
            if (rv >= 10) { lab[ln++] = (char)('0' + rv / 10); lab[ln++] = '0'; } else lab[ln++] = (char)('0' + rv);
            lab[ln] = '\0';
            int sel = graph_range == graph_ranges[i];
            int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
            if (sel) {
                gfx_round_rect(bx, by, bw, bh, 5, w11_accent());
                int lw = gfx_text_ui_width(lab);
                gfx_text_ui(bx + (bw - lw) / 2, by + (bh - 14) / 2, lab, w11_is_dark() ? gfx_rgb(0,0,0) : w11_white());
            } else {
                w11_button(bx, by, bw, bh, lab, hot, 0, 1);
            }
        }
        {
            int bx,by,bw,bh; graph_table_btn(x, y, w, h, &bx, &by, &bw, &bh);
            int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
            calc_key(bx, by, bw, bh, "Table", hot, 0);
        }
        {
            int bx,by,bw,bh; graph_trace_btn(x, y, w, h, &bx, &by, &bw, &bh);
            int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
            calc_key(bx, by, bw, bh, "Tracer", hot, 1);
        }
        return;
    }

    /* Standard / scientific display card. */
    w11_panel(x + 8, y + 8, w - 16, disp_h - 10, 8);
    if (mem_set) {
        gfx_round_rect(x + 16, y + disp_h - 34, 20, 20, 5, w11_accent());
        gfx_text_ui_bold(x + 22, y + disp_h - 30, "M", w11_is_dark() ? gfx_rgb(0,0,0) : w11_white());
    }
    gfx_text_ui(x + 16, y + 44, expr, w11_muted());
    const char *show = err ? "Impossible de diviser par zero" : (disp[0] ? disp : (expr_len ? expr : "0"));
    int tw = gfx_text_ui_bold_width(show);
    if (tw > w - 32) tw = w - 32;
    gfx_text_ui_bold(x + w - 16 - tw, y + disp_h - 34, show, err ? w11_close() : w11_ink());

    /* Mode and memory pills on top of the display card. */
    w11_button(x + 8, y + 8, 90, 22, sci ? "Scientifique" : "Standard", 0, 1, 1);
    w11_button(x + 104, y + 8, 42, 22, "M+", mx >= x + 104 && mx < x + 146 && my >= y + 8 && my < y + 30, 0, 1);
    w11_button(x + 150, y + 8, 42, 22, "M-", mx >= x + 150 && mx < x + 194 && my >= y + 8 && my < y + 30, 0, 1);
    w11_button(x + 196, y + 8, 42, 22, "MR", mx >= x + 196 && mx < x + 240 && my >= y + 8 && my < y + 30, 0, 1);
    w11_button(x + 242, y + 8, 42, 22, "MC", mx >= x + 242 && mx < x + 286 && my >= y + 8 && my < y + 30, 0, 1);
    w11_button(x + w - 66, y + 8, 52, 22, "Hist", mx >= x + w - 60 && mx < x + w - 8 && my >= y + 8 && my < y + 30, 0, hist_open);
    w11_button(x + 8, y + 34, 76, 20, "Date", 0, 0, 1);
    w11_button(x + 90, y + 34, 80, 20, "Graphique", mx >= x + 90 && mx < x + 170 && my >= y + 34 && my < y + 54, 0, 1);
    w11_button(x + w - 182, y + 34, 84, 20, "Programmeur", 0, 0, 1);
    w11_button(x + w - 92, y + 34, 84, 20, "Conversion", 0, 0, 1);
    gfx_text_ui(x + 14, y + 62, "s: sci  g: graph  u: conv  d: date  c: effacer", w11_muted());

    /* Key grid: rounded tiles, operator column tinted, equals in accent. */
    int nr = nrows(), nc = ncols();
    for (int r = 0; r < nr; r++) {
        for (int c = 0; c < nc; c++) {
            int bx,by,bw,bh; btn_rect(x,y,w,h,r,c,&bx,&by,&bw,&bh);
            const char *lab = L(r, c);
            int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
            calc_key(bx, by, bw, bh, lab, hot, strcmp(lab, "=") == 0);
        }
    }

    /* History panel. */
    if (hist_open) {
        int px = x + w / 2, py = y + disp_h;
        gfx_fill(px, py, w / 2, h - disp_h, w11_layer());
        w11_panel(px + 6, py + 6, w / 2 - 12, h - disp_h - 12, 8);
        gfx_text_ui_bold(px + 14, py + 14, "Historique", w11_ink());
        gfx_text_ui(px + w / 2 - 82, py + 14, "L: expression", w11_accent());
        int maxrows = (h - disp_h - 24 - 40) / 18;
        if (maxrows < 1) maxrows = 1;
        if (hist_n == 0) gfx_text_ui(px + 14, py + 38, "Aucun calcul", w11_muted());
        for (int i = 0; i < hist_n && i < maxrows; i++) {
            int ry = py + 38 + i * 18;
            if (i == hist_sel) gfx_round_rect(px + 10, ry - 2, w / 2 - 20, 17, 4, w11_accent_soft());
            gfx_text_ui(px + 14, ry, hist[i], i == hist_sel ? w11_accent() : w11_ink());
        }
        int bx = px + 12, by = y + h - 40, bw = w / 2 - 24, bh = 28;
        int ok = hist_sel >= 0 && hist_sel < hist_n;
        w11_button(bx, by, bw, bh, "Reprendre", mx >= bx && mx < bx + bw && my >= by && my < by + bh, 1, ok);
    }
}
