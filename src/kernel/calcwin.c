/* WindClone — Calculatrice: a real graphical calculator window. */
#include <stdint.h>
#include <stddef.h>
#include "calcwin.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "state.h"

#define SCALE (1LL << 24)      /* binary fixed point: multiply/divide need no libgcc */
#define PI    52707179LL
#define E_CONST 45605201LL
#define LN10  38630967LL
#define LN2   11629080LL

static int active = 0;
static int sci = 0;
static int hist_open = 0;
static int hist_sel = -1;
static int result_shown = 0;   /* display holds a result: a digit starts fresh */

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
        {"=","","",""},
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

static long long parse_primary(void){
    while(*pp==' ') pp++;
    if(*pp=='('){ pp++; long long v=parse_expr(); while(*pp==' ')pp++; if(*pp==')') pp++; return v; }
    /* functions */
    if(strncmp(pp,"sin",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_sin(to_rad(a)); } }
    if(strncmp(pp,"cos",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_cos(to_rad(a)); } }
    if(strncmp(pp,"tan",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; long long rad=to_rad(a); long long c=t_cos(rad); if(c>-100 && c<100){perr=1;return 0;} return fdiv(t_sin(rad),c); } }
    if(strncmp(pp,"log",3)==0){ pp+=3; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; /* log10 */                 return fdiv(t_ln(a),LN10); } }
    if(strncmp(pp,"ln",2)==0){ pp+=2; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; return t_ln(a); } }
    if(strncmp(pp,"sqrt",4)==0){ pp+=4; while(*pp==' ')pp++; if(*pp=='('){pp++; long long a=parse_expr(); if(*pp==')')pp++; if(a<0){perr=1;return 0;}                 long long r=0; for(long long b=1LL<<31;b;b>>=1) if((__int128)(r|b)*(r|b)<=(__int128)a*SCALE) r|=b; return r; } }
    if(strncmp(pp,"pi",2)==0){ pp+=2; return PI; }
    if(*pp=='e'){ pp++; return E_CONST; }
    if(*pp=='\xb1') { pp++; /* handled as unary? */ }
    return parse_number();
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

static int eval_value(const char *s, long long *out)
{
    if (!s || !s[0]) return 0;
    int saved_err = perr;
    const char *saved_pp = pp;
    perr = 0;
    pp = s;
    long long r = parse_expr();
    int ok = (!perr && *pp == '\0');
    perr = saved_err;
    pp = saved_pp;
    if (ok && out) *out = r;
    return ok;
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
        if (expr_len == 0) { append("sqrt(0)"); return; }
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
    calc_save();
}

void calcwin_open(void){
    active=1; clear_all(); hist_open=0; hist_sel=-1;
    calc_load();
    serial_write("calc: ready\n");
}
int calcwin_active(void){ return active; }
void calcwin_close(void){
    if(!active) return;
    calc_save();
    active=0;
    serial_write("calc: closed\n");
}

void calcwin_key(int ch){
    if(!active) return;
    if(ch=='q'||ch=='Q'||ch==17){ calcwin_close(); return; }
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
    if(ch=='('||ch==')'){ char s[2]={ch,0}; handle_label(s); return; }
    if(ch=='\n'||ch=='='){ handle_label("="); return; }
    if(ch=='\b'){ handle_label("DEL"); return; }
    if(ch==27){ clear_all(); serial_write("calc: cleared\n"); return; }
}

/* button geometry */
static void btn_rect(int wx,int wy,int ww,int wh,int r,int c,int *x,int *y,int *w,int *h){
    int pad=6; int top=wy+ (wh/3); /* display area top third */
    /* grid area */
    int gx=wx+pad, gy=top+pad;
    int gw=ww-2*pad, gh=wh-top-2*pad;
    if(hist_open){ gw=ww/2-2*pad; }
    int nr=nrows(), nc=ncols();
    int bw=gw/nc, bh=gh/nr;
    *x=gx+c*bw; *y=gy+r*bh; *w=bw-4; *h=bh-4;
}

void calcwin_click(int mx,int my,int wx,int wy,int ww,int wh){
    if(!active) return;
    /* history toggle button: top right of display */
    int hx=wx+ww-60, hy=wy+8, hw=52, hh=22;
    if(mx>=hx&&mx<hx+hw&&my>=hy&&my<hy+hh){ hist_open=!hist_open; return; }
    /* sci toggle */
    int sx=wx+8, sy=wy+8, sw=90, sh=22;
    if(mx>=sx&&mx<sx+sw&&my>=sy&&my<sy+sh){ sci=!sci; calc_save(); serial_write(sci?"calc: mode scientifique\n":"calc: mode standard\n"); return; }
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
            int ry=py+24+i*18;
            if(mx>=px+6 && mx<px+ww/2-6 && my>=ry && my<ry+16){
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

void calcwin_draw(int x,int y,int w,int h){
    if(!active) return;
    /* background */
    gfx_fill(x,y,w,h,gfx_rgb(0xF3,0xF3,0xF3));
    /* display area */
    int disp_h = h/3;
    gfx_fill(x+6,y+6,w-12,disp_h-12,gfx_rgb(0xFF,0xFF,0xFF));
    gfx_frame(x+6,y+6,w-12,disp_h-12,gfx_rgb(0xD0,0xD0,0xD0));
    /* expression (small, top) */
    gfx_text_ui(x+12,y+10,expr,gfx_rgb(0x55,0x55,0x55));
    /* result (large, bottom right) */
    const char *show = err ? "Impossible de diviser par zero" : (disp[0]?disp:(expr_len?expr:"0"));
    int tw = gfx_text_ui_width(show);
    gfx_text_ui(x+w-12-tw, y+disp_h-28, show, gfx_rgb(0x00,0x00,0x00));
    /* toggles */
    gfx_fill(x+8,y+8,90,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+8,y+8,90,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+14,y+14, sci?"Scientifique":"Standard", gfx_rgb(0,0,0));
    gfx_fill(x+w-60,y+8,52,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+w-60,y+8,52,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+w-54,y+14,"Hist", gfx_rgb(0,0,0));
    gfx_fill(x+104,y+8,44,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+104,y+8,44,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+110,y+14,"M+", gfx_rgb(0,0,0));
    gfx_fill(x+152,y+8,44,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+152,y+8,44,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+158,y+14,"M-", gfx_rgb(0,0,0));
    gfx_fill(x+200,y+8,44,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+200,y+8,44,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+206,y+14,"MR", gfx_rgb(0,0,0));
    gfx_fill(x+248,y+8,44,22,gfx_rgb(0xE0,0xE0,0xE0));
    gfx_frame(x+248,y+8,44,22,gfx_rgb(0xC0,0xC0,0xC0));
    gfx_text_ui(x+254,y+14,"MC", gfx_rgb(0,0,0));
    gfx_text_ui(x+14,y+40,"Clavier : 0-9 . + - * / ^ ( )  Entree =", gfx_rgb(0x88,0x88,0x88));
    gfx_text_ui(x+14,y+54,"s: Standard/Scientifique  m/r/n: M+/MR/MC  c: effacer  q: fermer", gfx_rgb(0x88,0x88,0x88));
    /* grid */
    int nr=nrows(), nc=ncols();
    for(int r=0;r<nr;r++){
        for(int c=0;c<nc;c++){
            int bx,by,bw,bh; btn_rect(x,y,w,h,r,c,&bx,&by,&bw,&bh);
            gfx_fill(bx,by,bw,bh,gfx_rgb(0xFF,0xFF,0xFF));
            gfx_frame(bx,by,bw,bh,gfx_rgb(0xC0,0xC0,0xC0));
            const char *lab=L(r,c);
            int lw=gfx_text_ui_width(lab);
            gfx_text_ui(bx+(bw-lw)/2, by+(bh-12)/2, lab, gfx_rgb(0,0,0));
        }
    }
    /* history panel */
    if(hist_open){
        int px=x+w/2, py=y+disp_h;
        gfx_fill(px,py,w/2,h-disp_h,gfx_rgb(0xFA,0xFA,0xFA));
        gfx_frame(px,py,w/2,h-disp_h,gfx_rgb(0xD0,0xD0,0xD0));
        gfx_text_ui(px+6,py+6,"Historique",gfx_rgb(0,0,0));
        int maxrows=(h - disp_h - 24 - 40)/18;
        if(maxrows<1) maxrows=1;
        if(hist_n==0) gfx_text_ui(px+6,py+24,"Aucun calcul",gfx_rgb(0x77,0x77,0x77));
        for(int i=0;i<hist_n && i<maxrows;i++){
            int ry=py+24+i*18;
            if(i==hist_sel) gfx_fill(px+4,ry-2,w/2-8,16,gfx_rgb(0xCC,0xE4,0xF7));
            gfx_text_ui(px+6,ry,hist[i],gfx_rgb(0x33,0x33,0x33));
        }
        int bx=px+8, by=y+h-34, bw=w/2-16, bh=26;
        gfx_fill(bx,by,bw,bh, hist_sel>=0 && hist_sel<hist_n ? gfx_rgb(0x00,0x78,0xD4) : gfx_rgb(0xD8,0xD8,0xD8));
        gfx_frame(bx,by,bw,bh,gfx_rgb(0xB0,0xB0,0xB0));
        const char *rl="Reprendre";
        gfx_text_ui(bx+(bw-gfx_text_ui_width(rl))/2,by+7,rl,
                    hist_sel>=0 && hist_sel<hist_n ? gfx_rgb(0xFF,0xFF,0xFF) : gfx_rgb(0x77,0x77,0x77));
    }
}
