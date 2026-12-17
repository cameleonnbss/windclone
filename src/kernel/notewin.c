/* WindClone — Bloc-notes: a graphical notepad window. */
#include <stdint.h>
#include <stddef.h>
#include "notewin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "disk.h"
#include "fat.h"
#include "timer.h"

#define BUF_MAX 4096
#define LINE_MAX 256

static int active = 0;
static char buf[BUF_MAX];
static int buf_len = 0;
static int caret = 0;
static int scroll = 0;
static int dirty = 0;
static char filename[128];
static int has_file = 0;
static int wrap = 1;
static int vstart[512];
static int vlen[512];
static int vcount = 0;
static int vcols = 40;
static unsigned caret_show_until = 0;
static int find_match = -1;
static int esc_state = 0;
static int esc_mod = 0;

/* dialogs */
enum { DLG_NONE, DLG_OPEN, DLG_SAVEAS, DLG_CLOSE, DLG_FIND, DLG_REPLACE };
static int dlg = DLG_NONE;
static char dlg_path[128];
static int dlg_len = 0;
static char dlg_dir[128];
static char dlg_entry_name[16][64];
static char dlg_entry_full[16][128];
static int dlg_entry_dir[16];
static int dlg_count = 0;
static char find_text[64];
static int find_len = 0;
static char repl_text[64];
static int repl_len = 0;
static int find_focus = 0; /* 0=find,1=replace */

static void reset_doc(void){
    buf_len=0; buf[0]='\0'; caret=0; scroll=0; dirty=0;
}

static void rebuild_vlines(int w){
    vcols = (w - 8) / 8;
    if(vcols < 4) vcols = 4;
    if(!wrap) vcols = 100000;
    vcount = 0;
    int i = 0;
    while(i <= buf_len && vcount < 511){
        vstart[vcount] = i;
        int end = i;
        int col = 0;
        while(end < buf_len && buf[end] != '\n' && col < vcols){
            end++; col++;
        }
        if(end < buf_len && buf[end] != '\n' && !wrap){
            /* shouldn't happen */
        }
        if(end == i && i < buf_len && buf[i] == '\n'){
            /* empty visual line before newline */
        }
        vlen[vcount] = end - vstart[vcount];
        vcount++;
        if(end < buf_len && buf[end] == '\n') end++;
        if(end == vstart[vcount-1]){
            /* force progress */
            i++;
            if(i > buf_len) break;
        } else {
            i = end;
        }
        if(i > buf_len) break;
    }
    if(vcount == 0){ vstart[0]=0; vlen[0]=0; vcount=1; }
}

static void set_filename(const char *p){
    int i=0; while(p[i]&&i<127){filename[i]=p[i];i++;} filename[i]='\0'; has_file=1;
}

static void ensure_visible(int winh){
    int lines_per_page = (winh - 32)/14;
    if(lines_per_page<1) lines_per_page=1;
    if(vcount==0) rebuild_vlines(600);
    int cl = 0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) cl=k;
    if(cl < scroll) scroll = cl;
    if(cl >= scroll + lines_per_page) scroll = cl - lines_per_page + 1;
    if(scroll<0) scroll=0;
    if(scroll > vcount-1) scroll = vcount-1;
    if(scroll<0) scroll=0;
}

static void insert_char(char c){
    if(buf_len+1>=BUF_MAX) return;
    for(int i=buf_len;i>caret;i--) buf[i]=buf[i-1];
    buf[caret++]=c; buf_len++; buf[buf_len]='\0'; dirty=1;
}

static void backspace(void){
    if(caret>0){ caret--; for(int i=caret;i<buf_len;i++) buf[i]=buf[i+1]; buf_len--; buf[buf_len]='\0'; dirty=1; }
}

static void delete_char(void){
    if(caret<buf_len){ for(int i=caret;i<buf_len;i++) buf[i]=buf[i+1]; buf_len--; buf[buf_len]='\0'; dirty=1; }
}

static void move_left(void){ if(caret>0) caret--; }
static void move_right(void){ if(caret<buf_len) caret++; }
static void move_up(void){
    if(vcount==0) rebuild_vlines(600);
    int idx=0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) idx=k;
    if(idx<=0) return;
    int col = caret - vstart[idx];
    int plen = vlen[idx-1];
    if(col>plen) col=plen;
    caret = vstart[idx-1] + col;
    if(caret>buf_len) caret=buf_len;
}
static void move_down(void){
    if(vcount==0) rebuild_vlines(600);
    int idx=0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) idx=k;
    if(idx>=vcount-1) return;
    int col = caret - vstart[idx];
    int nlen = vlen[idx+1];
    if(col>nlen) col=nlen;
    caret = vstart[idx+1] + col;
    if(caret>buf_len) caret=buf_len;
}
static void move_home(void){ while(caret>0 && buf[caret-1]!='\n') caret--; }
static void move_end(void){ while(caret<buf_len && buf[caret]!='\n') caret++; }

/* file dialog */
static void dlg_add_entry(const char *name, const char *full, int isdir){
    if(dlg_count>=16) return;
    int j=0; while(name[j] && j<63){ dlg_entry_name[dlg_count][j]=name[j]; j++; }
    dlg_entry_name[dlg_count][j]='\0';
    j=0; while(full[j] && j<127){ dlg_entry_full[dlg_count][j]=full[j]; j++; }
    dlg_entry_full[dlg_count][j]='\0';
    dlg_entry_dir[dlg_count]=isdir;
    dlg_count++;
}

static void dlg_join(char *out, int cap, const char *dir, const char *name){
    int n=0;
    for(int i=0; dir[i] && n<cap-1; i++) out[n++]=dir[i];
    if(n>0 && out[n-1]!='/' && out[n-1]!=':' && n<cap-1) out[n++]='/';
    if(n>0 && out[n-1]==':' && n<cap-1) out[n++]='/'; // "D:" + name -> "D:/name"
    for(int i=0; name[i] && n<cap-1; i++) out[n++]=name[i];
    out[n]='\0';
}

static void dlg_refresh(void){
    dlg_count=0;
    for(int i=0;i<16;i++){ dlg_entry_name[i][0]='\0'; dlg_entry_full[i][0]='\0'; dlg_entry_dir[i]=0; }
    int plen=0; while(dlg_dir[plen]) plen++;
    /* strip trailing slash, except a root slash */
    while(plen>1 && dlg_dir[plen-1]=='/'){ dlg_dir[--plen]='\0'; }

    char letter; const char *rest;
    int fat_fi = -1;
    if(volume_is_drive_path(dlg_dir, &letter, &rest) && letter != 'C'){
        fat_fi = fat_by_letter(letter);
    }
    if(fat_fi >= 0){
        char rel[160]; int rl=0;
        while(*rest=='/' || *rest=='\\') rest++;
        while(*rest && rl<159){ rel[rl++]=(*rest=='\\')?'/':*rest; rest++; }
        rel[rl]='\0';
        /* parent entry */
        char parent[128];
        if(rel[0]){
            int cut=-1; for(int i=0; rel[i]; i++) if(rel[i]=='/') cut=i;
            parent[0]=letter; parent[1]=':'; parent[2]='\0';
            if(cut>0){ parent[2]='/'; int o=3; for(int i=0;i<cut && o<126;i++) parent[o++]=rel[i]; parent[o]='\0'; }
        } else {
            parent[0]='/'; parent[1]='\0';
        }
        dlg_add_entry("..", parent, 1);
        struct fat_entry ents[16];
        int fn = fat_list_dir(fat_fi, rel, ents, 16);
        for(int i=0; i<fn && dlg_count<16; i++){
            char full[128];
            int o=0; full[o++]=letter; full[o++]=':';
            if(rel[0]){ full[o++]='/'; for(int k=0; rel[k] && o<100; k++) full[o++]=rel[k]; }
            full[o++]='/'; // we place slash before name below
            /* rebuild cleanly: drive: + /rel + /name */
            o=2;
            if(rel[0]){ full[o++]='/'; for(int k=0; rel[k] && o<110; k++) full[o++]=rel[k]; }
            full[o++]='/'; for(int k=0; ents[i].name[k] && o<126; k++) full[o++]=ents[i].name[k];
            full[o]='\0';
            dlg_add_entry(ents[i].name, full, ents[i].is_dir);
        }
    } else {
        char prefix[160]; int pi=0;
        for(int i=0;dlg_dir[i]&&pi<158;i++) prefix[pi++]=dlg_dir[i];
        prefix[pi++]='/'; prefix[pi]='\0';
        int plenp=pi;
        struct wc_dirent de;
        for(uint64_t i=0; vfs_dirent(i,&de)==0 && dlg_count<16; i++){
            if(de.namelen <= (uint64_t)plenp) continue;
            int ok=1;
            for(int j=0;j<plenp;j++) if(de.name[j]!=prefix[j]){ok=0;break;}
            if(!ok) continue;
            const char *r = de.name + plenp;
            int nested=0;
            for(const char *p=r; *p; p++) if(*p=='/'){nested=1;break;}
            if(nested) continue;
            if(*r=='\0') continue;
            dlg_add_entry(r, de.name, (de.flags & WC_ENTRY_DIR) ? 1 : 0);
        }
        if(dlg_dir[0]=='\0' || (dlg_dir[0]=='/' && dlg_dir[1]=='\0')) dlg_count=0;
    }

    /* Mounted drives/volumes are always reachable from the dialog. */
    int nv = volume_count();
    for(int i=0; i<nv && dlg_count<16; i++){
        struct wc_volume_info v;
        if(volume_get(i,&v)!=0) continue;
        char name[64]; int n=0;
        name[n++]=v.letter; name[n++]=':'; name[n++]=' ';
        for(int k=0; v.label[k] && n<24; k++) name[n++]=v.label[k];
        if(v.fstype[0]){ name[n++]=' '; for(int k=0; v.fstype[k] && n<62; k++) name[n++]=v.fstype[k]; }
        name[n]='\0';
        char full[8]; full[0]=v.letter; full[1]=':'; full[2]=(v.kind==0)?'/':'\0'; full[3]='\0';
        dlg_add_entry(name, full, 1);
    }
}

static void do_new(void){ reset_doc(); has_file=0; filename[0]='\0'; }
static void do_open_path(const char *p){
    /* read file via vfs */
    int fd = vfs_open(p);
    if(fd<0) return;
    char tmp[BUF_MAX]; int n=0;
    int r;
    while((r=vfs_read(fd, tmp+n, BUF_MAX-1-n))>0 && n<BUF_MAX-1) n+=r;
    vfs_close(fd);
    tmp[n]='\0';
    reset_doc();
    int i=0; while(tmp[i]&&i<BUF_MAX-1){ buf[i]=tmp[i]; i++; } buf[i]='\0'; buf_len=i; caret=0; dirty=0;
    set_filename(p); has_file=1;
    serial_write("wm: notewin opened ");
    serial_write(p);
    serial_write(" ");
    serial_write_dec((uint64_t)n);
    serial_write(" bytes\n");
}

static void do_save(void){
    const char *p = has_file ? filename : "/tmp/sans_titre.txt";
    if(!has_file){ set_filename(p); }
    int fd = vfs_open_flags(p, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    /* A file taken from the read-only boot archive cannot be overwritten:
     * fall back to a writable copy under /tmp so the edit is not lost. */
    char tmpname[128];
    if (fd < 0) {
        const char *base = p;
        const char *slash = p;
        while (*slash) { if (*slash == '/') base = slash + 1; slash++; }
        int n = 0;
        const char *pre = "tmp/";
        while (*pre && n + 1 < (int)sizeof tmpname) tmpname[n++] = *pre++;
        while (*base && n + 1 < (int)sizeof tmpname) tmpname[n++] = *base++;
        tmpname[n] = '\0';
        fd = vfs_open_flags(tmpname, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd >= 0) {
            set_filename(tmpname);
            p = filename;
        }
    }
    if(fd>=0){
        vfs_write(fd, buf, buf_len);
        vfs_close(fd);
        dirty=0;
        serial_write("wm: notewin saved ");
        serial_write(p);
        serial_write("\n");
        if(!has_file) set_filename(p);
    }
}

void notewin_open(const char *path){
    active=1;
    reset_doc();
    if(path){ do_open_path(path); }
}

int notewin_active(void){ return active; }
void notewin_close(void){ active=0; }
int notewin_request_close(void){ if(dirty){ dlg=DLG_CLOSE; return 1; } active=0; return 0; }

/* find */
static int find_next(int from){
    if(find_len==0) return -1;
    for(int i=from;i+find_len<=buf_len;i++){
        int ok=1;
        for(int j=0;j<find_len;j++) if(buf[i+j]!=find_text[j]){ok=0;break;}
        if(ok) return i;
    }
    return -1;
}

static void do_find(void){
    int pos = find_next(caret);
    if(pos>=0){ caret=pos; find_match=pos; }
    else find_match=-1;
}

static void do_replace_one(void){
    if(find_len==0) return;
    int pos = find_next(caret);
    if(pos<0) return;
    /* replace */
    int delta = repl_len - find_len;
    if(buf_len + delta >= BUF_MAX) return;
    /* shift */
    if(delta>0){
        for(int i=buf_len;i>=pos+find_len;i--) buf[i+delta]=buf[i];
    } else if(delta<0){
        for(int i=pos+find_len;i<=buf_len;i++) buf[i+delta]=buf[i];
    }
    for(int j=0;j<repl_len;j++) buf[pos+j]=repl_text[j];
    buf_len += delta; buf[buf_len]='\0';
    caret = pos + repl_len;
    dirty=1;
}

static void do_replace_all(void){
    int pos=0;
    while((pos=find_next(pos))>=0){
        /* replace at pos */
        int delta = repl_len - find_len;
        if(buf_len+delta>=BUF_MAX) break;
        if(delta>0) for(int i=buf_len;i>=pos+find_len;i--) buf[i+delta]=buf[i];
        else if(delta<0) for(int i=pos+find_len;i<=buf_len;i++) buf[i+delta]=buf[i];
        for(int j=0;j<repl_len;j++) buf[pos+j]=repl_text[j];
        buf_len+=delta; buf[buf_len]='\0';
        pos += repl_len>0?repl_len:1;
        dirty=1;
    }
    caret=0;
}

void notewin_key(int ch){
    if(!active) return;
    caret_show_until = (unsigned)timer_ticks() + 500;
    /* escape sequences for arrows/home/end */
    if(esc_state==1){
        if(ch=='['){ esc_state=2; esc_mod=0; return; }
        esc_state=0;
        if(ch==27){ if(dlg==DLG_NONE){ } return; }
    } else if(esc_state==2){
        if(ch>='0'&&ch<='9'){ esc_mod=esc_mod*10+(ch-'0'); return; }
        if(ch==';'){ return; }
        esc_state=0;
        if(ch=='A') move_up();
        else if(ch=='B') move_down();
        else if(ch=='C') move_right();
        else if(ch=='D') move_left();
        else if(ch=='H') move_home();
        else if(ch=='F') move_end();
        return;
    }
    if(ch==27){ esc_state=1; return; }
    if(dlg==DLG_CLOSE){
        if(ch=='y'||ch=='Y'||ch=='\n'){ /* save */ if(has_file) do_save(); dlg=DLG_NONE; notewin_close(); return; }
        if(ch=='n'||ch=='N'){ dlg=DLG_NONE; notewin_close(); return; }
        if(ch==27){ dlg=DLG_NONE; return; }
        return;
    }
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        if(ch==27){ dlg=DLG_NONE; return; }
        if(ch=='\n' || (ch==19 && dlg==DLG_SAVEAS)){
            if(dlg_path[0]=='\0'){ if(ch==19) return; dlg=DLG_NONE; return; }
            char target[128];
            int absolute = (dlg_path[0]=='/' || dlg_path[0]=='\\' || dlg_path[1]==':');
            if(absolute){ int i=0; while(dlg_path[i] && i<127){ target[i]=dlg_path[i]; i++; } target[i]='\0'; }
            else dlg_join(target, (int)sizeof target, dlg_dir, dlg_path);
            if((target[0]=='C' || target[0]=='c') && target[1]==':'){
                dlg_dir[0]='/'; dlg_dir[1]='\0'; dlg_path[0]='\0'; dlg_len=0; dlg_refresh(); return;
            }
            if(vfs_isdir(target)==1){
                int i=0; while(target[i] && i<127){ dlg_dir[i]=target[i]; i++; } dlg_dir[i]='\0';
                dlg_path[0]='\0'; dlg_len=0; dlg_refresh(); return;
            }
            if(dlg==DLG_OPEN) do_open_path(target);
            else { set_filename(target); do_save(); }
            dlg=DLG_NONE;
            return;
        }
        if(ch=='\b'){ if(dlg_len>0){dlg_len--;dlg_path[dlg_len]='\0';} return; }
        if(ch>=32&&ch<127 && dlg_len<127){ dlg_path[dlg_len++]=ch; dlg_path[dlg_len]='\0'; }
        return;
    }
    if(dlg==DLG_FIND||dlg==DLG_REPLACE){
        if(ch==27){ dlg=DLG_NONE; return; }
        if(ch=='\n'){ if(dlg==DLG_FIND) do_find(); else do_replace_one(); dlg=DLG_NONE; return; }
        if((ch=='a'||ch=='A') && dlg==DLG_REPLACE){ do_replace_all(); dlg=DLG_NONE; return; }
        /* simple: route to find field */
        if(find_focus==0){
            if(ch=='\b'){ if(find_len>0){find_len--;find_text[find_len]='\0';} }
            else if(ch>=32&&ch<127 && find_len<63){ find_text[find_len++]=ch; find_text[find_len]='\0'; }
        } else {
            if(ch=='\b'){ if(repl_len>0){repl_len--;repl_text[repl_len]='\0';} }
            else if(ch>=32&&ch<127 && repl_len<63){ repl_text[repl_len++]=ch; repl_text[repl_len]='\0'; }
        }
        if(ch=='\t') find_focus = find_focus?0:1;
        return;
    }
    /* Ctrl shortcuts */
    if(ch==1){ /* Ctrl+A */ caret=0; /* select all not impl; move to start */ return; }
    if(ch==14){ /* Ctrl+N new */ do_new(); return; }
    if(ch==15){ /* Ctrl+O open */ dlg=DLG_OPEN; dlg_path[0]='\0'; dlg_len=0; dlg_dir[0]='/'; dlg_dir[1]='t'; dlg_dir[2]='m'; dlg_dir[3]='p'; dlg_dir[4]='\0'; dlg_refresh(); return; }
    if(ch==19){ /* Ctrl+S save */ if(!has_file){ dlg=DLG_SAVEAS; dlg_path[0]='\0'; dlg_len=0; } else do_save(); return; }
    if(ch==25){ /* Ctrl+Y save as */ dlg=DLG_SAVEAS; dlg_path[0]='\0'; dlg_len=0;
        if (has_file) { int k=0; while(filename[k] && k<127){ dlg_path[k]=filename[k]; k++; } dlg_path[k]='\0'; dlg_len=k; }
        dlg_dir[0]='/'; dlg_dir[1]='t'; dlg_dir[2]='m'; dlg_dir[3]='p'; dlg_dir[4]='\0'; dlg_refresh(); return; }
    if(ch==6){ /* Ctrl+F find */ dlg=DLG_FIND; find_focus=0; return; }
    if(ch==8){ /* Ctrl+H replace */ dlg=DLG_REPLACE; find_focus=0; return; }
    if(ch==17){ /* Ctrl+Q quit */ if(dirty) dlg=DLG_CLOSE; else notewin_close(); return; }
    /* arrows via escape handled in desktop? We receive raw ch; desktop routes raw keys. 
       We'll handle common: 1=home? Already. Use direct chars for arrows not available; skip. */
    if(ch=='\b'){ backspace(); return; }
    if(ch==127){ delete_char(); return; }
    if(ch=='\n'){ insert_char('\n'); return; }
    if(ch=='\t'){ insert_char(' '); insert_char(' '); insert_char(' '); insert_char(' '); return; }
    if(ch>=32 && ch<127){ insert_char((char)ch); return; }
}

void notewin_click(int mx,int my,int wx,int wy,int ww,int wh){
    (void)ww;(void)wh;
    if(!active) return;
    /* menu bar buttons at top: y in [wy, wy+24) */
    if(my >= wy && my < wy+24){
        /* button regions */
        int bx=wx+4;
        const char* labels[] = {"Nouveau","Ouvrir","Enregistrer","Rechercher","Remplacer","Retour","Fermer"};
        /* simple: click position maps to button by width */
        int x=bx;
        for(int i=0;i<7;i++){
            int lw = gfx_text_ui_width(labels[i])+12;
            if(mx>=x && mx<x+lw){ 
                if(i==0) do_new();
                else if(i==1){ dlg=DLG_OPEN; dlg_path[0]='\0'; dlg_len=0; dlg_dir[0]='/'; dlg_dir[1]='t'; dlg_dir[2]='m'; dlg_dir[3]='p'; dlg_dir[4]='\0'; dlg_refresh(); }
                else if(i==2){ if(!has_file){ dlg=DLG_SAVEAS; dlg_path[0]='\0'; dlg_len=0; dlg_dir[0]='/'; dlg_dir[1]='t'; dlg_dir[2]='m'; dlg_dir[3]='p'; dlg_dir[4]='\0'; dlg_refresh(); } else do_save(); }
                else if(i==3){ dlg=DLG_FIND; find_focus=0; }
                else if(i==4){ dlg=DLG_REPLACE; find_focus=0; }
                else if(i==5){ wrap=!wrap; }
                else if(i==6){ if(dirty) dlg=DLG_CLOSE; else notewin_close(); }
                return;
            }
            x+=lw+4;
        }
        return;
    }
    /* dialog list clicks */
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        int dx=wx+10, dy=wy+30, dw=ww-20;
        int ly=dy+56;
        for(int i=0;i<dlg_count;i++){
            int ry=ly+i*14;
            if(mx>=dx+8 && mx<dx+dw-8 && my>=ry && my<ry+14){
                /* build full path */
                int j=0; while(dlg_entry_full[i][j]&&j<127){dlg_path[j]=dlg_entry_full[i][j];j++;} dlg_path[j]='\0'; dlg_len=j;
                if(dlg_entry_dir[i]){
                    /* enter folder or drive/volume */
                    const char *t = dlg_entry_full[i];
                    if((t[0]=='C' || t[0]=='c') && t[1]==':'){ dlg_dir[0]='/'; dlg_dir[1]='\0'; }
                    else { int _k=0; while(t[_k] && _k<127){ dlg_dir[_k]=t[_k]; _k++; } dlg_dir[_k]='\0'; }
                    dlg_path[0]='\0'; dlg_len=0;
                    dlg_refresh();
                }
                return;
            }
        }
        return;
    }

    /* text area click -> place caret */
    rebuild_vlines(ww-8);
    int line_h=14;
    int y0 = wy+28;
    int clicked_vline = (my - y0)/line_h + scroll;
    if(clicked_vline<0) clicked_vline=0;
    if(clicked_vline >= vcount) clicked_vline = vcount-1;
    /* column by measured width */
    int col = 0;
    int cx = wx+6;
    while(col < vlen[clicked_vline]){
        char ch = buf[vstart[clicked_vline]+col];
        char s[2]={ch,0};
        int cw = gfx_text_ui_width(s);
        if(mx < cx + cw/2) break;
        cx += cw; col++;
    }
    caret = vstart[clicked_vline] + col;
    if(caret > buf_len) caret = buf_len;
    caret_show_until = (unsigned)timer_ticks() + 500;
}

void notewin_draw(int x,int y,int w,int h){
    if(!active) return;
    gfx_fill(x,y,w,h,gfx_rgb(0xF5,0xF5,0xF5));
    /* title bar handled by window manager; draw menu bar */
    int by=y+2;
    gfx_fill(x,by,w,22,gfx_rgb(0xEE,0xEE,0xEE));
    const char* labels[] = {"Nouveau","Ouvrir","Enregistrer","Rechercher","Remplacer","Retour","Fermer"};
    int bx=x+4;
    for(int i=0;i<7;i++){
        int lw=gfx_text_ui_width(labels[i])+8;
        gfx_fill(bx,by+2,lw,18,gfx_rgb(0xDD,0xDD,0xDD));
        gfx_text_ui(bx+4,by+4,labels[i],gfx_rgb(0,0,0));
        bx+=lw+4;
    }
    /* text area */
    int tx=x+4, ty=y+28, tw=w-8, th=h-32;
    gfx_fill(tx,ty,tw,th,gfx_rgb(0xFF,0xFF,0xFF));
    gfx_frame(tx,ty,tw,th,gfx_rgb(0xC0,0xC0,0xC0));
    int line_h=14;
    int lines_per_page = th/line_h;
    rebuild_vlines(tw-4);
    ensure_visible(th);
    int yy=ty+2;
    int drawn=0;
    int show_caret = (timer_ticks() < caret_show_until) || ((timer_ticks()/40)%2==0);
    for(int vi=scroll; vi<vcount && drawn<lines_per_page; vi++){
        int start=vstart[vi];
        int len=vlen[vi];
        int xx=tx+2;
        for(int k=0;k<len;k++){
            int idx=start+k;
            char c=buf[idx];
            /* highlight find match */
            int ismatch = (find_match>=0 && idx>=find_match && idx<find_match+find_len);
            char s[2]={c>=32?c:' ',0};
            int cw = gfx_text_ui_width(s);
            if(ismatch){ gfx_fill(xx,yy,cw,line_h,gfx_rgb(0xFF,0xEB,0x3B)); }
            if(c>=32) gfx_text_ui(xx,yy,s,gfx_rgb(0,0,0));
            xx+=cw;
        }
        /* caret */
        /* caret visual line */
        int caret_vi=0; for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) caret_vi=k;
        if(show_caret && caret>=start && caret<=start+len && vi==caret_vi){
            /* compute x position of caret */
            int cx=tx+2;
            for(int k=0;k<caret-start;k++){
                char c=buf[start+k];
                char s[2]={c>=32?c:' ',0};
                cx += gfx_text_ui_width(s);
            }
            gfx_fill(cx,yy,2,line_h,gfx_rgb(0,0,0));
        }
        yy+=line_h; drawn++;
    }
    (void)0;
    /* dialogs */
    if(dlg==DLG_CLOSE){
        int dx=x+w/4, dy=y+h/3, dw=w/2, dh=80;
        gfx_fill(dx,dy,dw,dh,gfx_rgb(0xEE,0xEE,0xEE));
        gfx_frame(dx,dy,dw,dh,gfx_rgb(0,0,0));
        gfx_text_ui(dx+8,dy+8,"Enregistrer les modifications ?",gfx_rgb(0,0,0));
        gfx_text_ui(dx+8,dy+32,"Y: Enregistrer  N: Ne pas  Esc: Annuler",gfx_rgb(0,0,0));
    }
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        int dx=x+10, dy=y+30, dw=w-20, dh=h-40;
        gfx_fill(dx,dy,dw,dh,gfx_rgb(0xEE,0xEE,0xEE));
        gfx_frame(dx,dy,dw,dh,gfx_rgb(0,0,0));
        gfx_text_ui(dx+8,dy+8, dlg==DLG_OPEN?"Ouvrir":"Enregistrer sous", gfx_rgb(0,0,0));
        gfx_text_ui(dx+120,dy+8,dlg_dir,gfx_rgb(0x55,0x55,0x55));
        /* path field */
        gfx_fill(dx+8,dy+30,dw-16,20,gfx_rgb(0xFF,0xFF,0xFF));
        gfx_frame(dx+8,dy+30,dw-16,20,gfx_rgb(0,0,0));
        gfx_text_ui(dx+12,dy+32,dlg_path,gfx_rgb(0,0,0));
        /* file list */
        int ly=dy+56;
        for(int i=0;i<dlg_count && i<12;i++){
            char label[80]; int li=0;
            if(dlg_entry_dir[i]){ label[li++]='['; }
            for(int k=0;dlg_entry_name[i][k]&&li<78;k++) label[li++]=dlg_entry_name[i][k];
            if(dlg_entry_dir[i]){ label[li++]=']'; }
            label[li]='\0';
            gfx_text_ui(dx+8,ly+i*14,label,gfx_rgb(0,0,0));
        }
        gfx_text_ui(dx+8,dy+dh-20,"Entree: valider  Esc: annuler",gfx_rgb(0,0,0));
    }
    if(dlg==DLG_FIND||dlg==DLG_REPLACE){
        int dx=x+10, dy=y+30, dw=w-20, dh=120;
        gfx_fill(dx,dy,dw,dh,gfx_rgb(0xEE,0xEE,0xEE));
        gfx_frame(dx,dy,dw,dh,gfx_rgb(0,0,0));
        gfx_text_ui(dx+8,dy+8, dlg==DLG_FIND?"Rechercher":"Remplacer", gfx_rgb(0,0,0));
        gfx_text_ui(dx+8,dy+28,"Chercher:",gfx_rgb(0,0,0));
        gfx_fill(dx+80,dy+26,dw-90,18,gfx_rgb(0xFF,0xFF,0xFF));
        gfx_text_ui(dx+84,dy+28,find_text,gfx_rgb(0,0,0));
        if(dlg==DLG_REPLACE){
            gfx_text_ui(dx+8,dy+50,"Remplacer:",gfx_rgb(0,0,0));
            gfx_fill(dx+80,dy+48,dw-90,18,gfx_rgb(0xFF,0xFF,0xFF));
            gfx_text_ui(dx+84,dy+50,repl_text,gfx_rgb(0,0,0));
        }
        gfx_text_ui(dx+8,dy+dh-20,"Entree: OK  Tab: champ  Esc: annuler",gfx_rgb(0,0,0));
    }
}
