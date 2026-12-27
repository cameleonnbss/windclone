/* WindClone — readelf adapted from toybox 0.8.12 (0BSD).
 *
 * Source: toys/other/readelf.c
 *   Copyright 2019 The Android Open Source Project
 * and lib/elf.c (elf_arch_name, elf_print_flags)
 *   Copyright 2023 Rob Landley <rob@landley.net>
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: wcabi open/read instead of open/mmap, a
 * static 1 MiB image buffer, tb_printf/put helpers instead of stdio, manual
 * option scanning for the single long option --dyn-syms.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

static char rd_img[1024 * 1024];
static char *rd_elf;
static const char *rd_file;
static char *rd_x, *rd_p;             /* -x SECTION, -p SECTION */
static char *rd_shstrtab;
static unsigned long long rd_shoff, rd_phoff, rd_size, rd_shstrtabsz;
static int rd_bits, rd_endian, rd_shnum, rd_shentsize, rd_phentsize;
static int fl_A, fl_d, fl_h, fl_l, fl_n, fl_S, fl_s, fl_x, fl_p, fl_dynsyms;

struct sh {
    unsigned type, link, info;
    unsigned long long flags, addr, offset, size, addralign, entsize;
    char *name;
};

struct ph {
    unsigned type, flags;
    unsigned long long offset, vaddr, paddr, filesz, memsz, align;
};

static unsigned long long peek_num(const char *p, int len, int be)
{
    unsigned long long v = 0;
    for (int i = 0; i < len; i++) {
        unsigned char b = (unsigned char)p[be ? len - 1 - i : i];
        v |= ((unsigned long long)b) << (8 * i);
    }
    return v;
}

static long long elf_get(char **p, int len)
{
    if (*p + len - rd_elf > (long long)rd_size) {
        tb_error("%s: access off end", rd_file);
        wc_exit(1);
    }
    long long r = (long long)peek_num(*p, len, rd_endian == 2);
    *p += len;
    return r;
}

static unsigned long long elf_long(char **p)
{
    return (unsigned long long)elf_get(p, 4 * (rd_bits + 1));
}

static unsigned elf_int(char **p)
{
    return (unsigned)elf_get(p, 4);
}

static unsigned short elf_short(char **p)
{
    return (unsigned short)elf_get(p, 2);
}

static int fits(const char *what, int n, unsigned long long off, unsigned long long sz)
{
    if (off > rd_size || sz > rd_size || off > rd_size - sz) {
        if (n == -1)
            tb_printf("%s's offset %llu + size %llu > file size %llu\n", what,
                      off, sz, rd_size);
        else
            tb_printf("%s %d's offset %llu + size %llu > file size %llu\n", what,
                      n, off, sz, rd_size);
        return 0;
    }
    return 1;
}

static int get_sh(unsigned i, struct sh *s)
{
    char *shdr = rd_elf + rd_shoff + i * (unsigned)rd_shentsize;
    if (i >= (unsigned)rd_shnum ||
        shdr > rd_elf + rd_size - rd_shentsize) {
        tb_printf("No shdr %d\n", i);
        return 0;
    }
    unsigned name_offset = elf_int(&shdr);
    s->type = elf_int(&shdr);
    s->flags = elf_long(&shdr);
    s->addr = elf_long(&shdr);
    s->offset = elf_long(&shdr);
    s->size = elf_long(&shdr);
    s->link = elf_int(&shdr);
    s->info = elf_int(&shdr);
    s->addralign = elf_long(&shdr);
    s->entsize = elf_long(&shdr);

    if (s->type != 8 && !fits("section header", (int)i, s->offset, s->size))
        return 0;

    if (!rd_shstrtab)
        s->name = "?";
    else {
        s->name = rd_shstrtab + name_offset;
        if (name_offset > rd_shstrtabsz || s->name >= rd_elf + rd_size) {
            tb_printf("Bad name for sh %d\n", i);
            return 0;
        }
    }
    return 1;
}

static int find_section(const char *spec, struct sh *s)
{
    if (spec == NULL)
        return 0;
    const char *end = NULL;
    long long v = tb_strtoll(spec, &end, 0);
    if (end != spec && *end == '\0' && v >= 0 && v < rd_shnum)
        return get_sh((unsigned)v, s);
    for (unsigned i = 0; i < (unsigned)rd_shnum; i++)
        if (get_sh(i, s) && tb_streq(s->name, spec))
            return 1;
    tb_error("%s: no section '%s'", rd_file, spec);
    return 0;
}

static int get_ph(int i, struct ph *ph)
{
    char *phdr = rd_elf + rd_phoff + (unsigned long long)i * (unsigned)rd_phentsize;
    if (phdr > rd_elf + rd_size - rd_phentsize) {
        tb_printf("Bad phdr %d\n", i);
        return 0;
    }
    ph->type = elf_int(&phdr);
    if (rd_bits) {
        ph->flags = elf_int(&phdr);
        ph->offset = elf_long(&phdr);
        ph->vaddr = elf_long(&phdr);
        ph->paddr = elf_long(&phdr);
        ph->filesz = elf_long(&phdr);
        ph->memsz = elf_long(&phdr);
        ph->align = elf_long(&phdr);
    } else {
        ph->offset = elf_int(&phdr);
        ph->vaddr = elf_int(&phdr);
        ph->paddr = elf_int(&phdr);
        ph->filesz = elf_int(&phdr);
        ph->memsz = elf_int(&phdr);
        ph->flags = elf_int(&phdr);
        ph->align = elf_int(&phdr);
    }
    if (!fits("program header", i, ph->offset, ph->filesz))
        return 0;
    return 1;
}

#define MAP(...) __VA_ARGS__
#define DECODER(name, values) \
    static char *name(int type) { \
        static char unknown[20]; \
        struct { int v; const char *s; } a[] = values; \
        for (unsigned i = 0; i < sizeof(a) / sizeof(a[0]); i++) \
            if (type == a[i].v) return (char *)a[i].s; \
        tb_snprintf(unknown, (int)sizeof unknown, "0x%x", type); \
        return unknown; \
    }

DECODER(dt_type, MAP({{0,"x(NULL)"},{1,"N(NEEDED)"},{2,"b(PLTRELSZ)"},
  {3,"x(PLTGOT)"},{4,"x(HASH)"},{5,"x(STRTAB)"},{6,"x(SYMTAB)"},{7,"x(RELA)"},
  {8,"b(RELASZ)"},{9,"b(RELAENT)"},{10,"b(STRSZ)"},{11,"b(SYMENT)"},
  {12,"x(INIT)"},{13,"x(FINI)"},{14,"S(SONAME)"},{15,"R(RPATH)"},
  {16,"x(SYMBOLIC)"},{17,"x(REL)"},{18,"b(RELSZ)"},{19,"b(RELENT)"},
  {20,"P(PLTREL)"},{21,"x(DEBUG)"},{22,"x(TEXTREL)"},{23,"x(JMPREL)"},
  {24,"d(BIND_NOW)"},{25,"x(INIT_ARRAY)"},{26,"x(FINI_ARRAY)"},
  {27,"b(INIT_ARRAYSZ)"},{28,"b(FINI_ARRAYSZ)"},{29,"R(RUNPATH)"},
  {30,"f(FLAGS)"},{32,"x(PREINIT_ARRAY)"},{33,"x(PREINIT_ARRAYSZ)"},
  {35,"b(RELRSZ)"},{36,"x(RELR)"},{37,"b(RELRENT)"},
  {0x6000000f,"x(ANDROID_REL)"},{0x60000010,"b(ANDROID_RELSZ)"},
  {0x60000011,"x(ANDROID_RELA)"},{0x60000012,"b(ANDROID_RELASZ)"},
  {0x6fffe000,"x(ANDROID_RELR)"},{0x6fffe001,"b(ANDROID_RELRSZ)"},
  {0x6fffe003,"b(ANDROID_RELRENT)"},{0x6ffffef5,"x(GNU_HASH)"},
  {0x6ffffef6,"x(TLSDESC_PLT)"},{0x6ffffef7,"x(TLSDESC_GOT)"},
  {0x6ffffff0,"x(VERSYM)"},{0x6ffffff9,"d(RELACOUNT)"},
  {0x6ffffffa,"d(RELCOUNT)"},{0x6ffffffb,"F(FLAGS_1)"},
  {0x6ffffffc," (VERDEF)"},{0x6ffffffd,"d(VERDEFNUM)"},
  {0x6ffffffe,"x(VERNEED)"},{0x6fffffff,"d(VERNEEDNUM)"}}))

DECODER(et_type, MAP({{0,"NONE (None)"},{1,"REL (Relocatable file)"},
  {2,"EXEC (Executable file)"},{3,"DYN (Shared object file)"},
  {4,"CORE (Core file)"}}))

DECODER(nt_type_core, MAP({{1,"NT_PRSTATUS"},{2,"NT_FPREGSET"},
  {3,"NT_PRPSINFO"},{5,"NT_PLATFORM"},{6,"NT_AUXV"},
  {0x46494c45,"NT_FILE"},{0x53494749,"NT_SIGINFO"}}))

DECODER(nt_type_linux, MAP({{0x200,"NT_386_TLS"},{0x202,"NT_X86_XSTATE"},
  {0x400,"NT_ARM_VFP"},{0x401,"NT_ARM_TLS"},{0x405,"NT_ARM_SVE"}}))

DECODER(os_abi, MAP({{0,"UNIX - System V"}}))

DECODER(ph_type, MAP({{0,"NULL"},{1,"LOAD"},{2,"DYNAMIC"},{3,"INTERP"},
  {4,"NOTE"},{5,"SHLIB"},{6,"PHDR"},{7,"TLS"},{0x6474e550,"GNU_EH_FRAME"},
  {0x6474e551,"GNU_STACK"},{0x6474e552,"GNU_RELRO"},{0x70000001,"EXIDX"}}))

DECODER(sh_type, MAP({{0,"NULL"},{1,"PROGBITS"},{2,"SYMTAB"},{3,"STRTAB"},
  {4,"RELA"},{5,"HASH"},{6,"DYNAMIC"},{7,"NOTE"},{8,"NOBITS"},{9,"REL"},
  {10,"SHLIB"},{11,"DYNSYM"},{14,"INIT_ARRAY"},{15,"FINI_ARRAY"},
  {16,"PREINIT_ARRAY"},{17,"GROUP"},{18,"SYMTAB_SHNDX"},{19,"RELR"},
  {0x60000001,"ANDROID_REL"},{0x60000002,"ANDROID_RELA"},
  {0x6fffff00,"ANDROID_RELR"},{0x6ffffff6,"GNU_HASH"},
  {0x6ffffffd,"VERDEF"},{0x6ffffffe,"VERNEED"},
  {0x6fffffff,"VERSYM"},{0x70000001,"ARM_EXIDX"},
  {0x70000003,"ATTRIBUTES"}}))

DECODER(stb_type, MAP({{0,"LOCAL"},{1,"GLOBAL"},{2,"WEAK"}}))
DECODER(stt_type, MAP({{0,"NOTYPE"},{1,"OBJECT"},{2,"FUNC"},{3,"SECTION"},
  {4,"FILE"},{5,"COMMON"},{6,"TLS"},{10,"GNU_IFUNC"}}))
DECODER(stv_type, MAP({{0,"DEFAULT"},{1,"INTERNAL"},{2,"HIDDEN"},
  {3,"PROTECTED"}}))
DECODER(riscv_attr_tag, MAP({{4,"stack_align"},{5,"arch"},
  {6,"unaligned_access"},{8,"priv_spec"},{10,"priv_spec_minor"},
  {12,"priv_spec_revision"},{14,"atomic_abi"},{16,"x3_reg_usage"}}))

static char *elf_arch_name(int type)
{
    static const struct { int val; const char *name; } types[] = {
        {0x9026, "alpha"}, {93, "arc"}, {195, "arcv2"}, {40, "arm"},
        {183, "arm64"}, {0x18ad, "avr32"}, {247, "bpf"}, {106, "blackfin"},
        {140, "c6x"}, {23, "cell"}, {76, "cris"}, {252, "csky"},
        {0x5441, "frv"}, {46, "h8300"}, {164, "hexagon"}, {50, "ia64"},
        {258, "loongarch"}, {88, "m32r"}, {0x9041, "m32r"}, {4, "m68k"},
        {174, "metag"}, {189, "microblaze"}, {0xbaab, "microblaze-old"},
        {8, "mips"}, {10, "mips-old"}, {89, "mn10300"}, {0xbeef, "mn10300-old"},
        {113, "nios2"}, {92, "openrisc"}, {0x8472, "openrisc-old"},
        {15, "parisc"}, {20, "ppc"}, {21, "ppc64"}, {243, "riscv"},
        {22, "s390"}, {0xa390, "s390-old"}, {135, "score"}, {42, "sh"},
        {2, "sparc"}, {18, "sparc8+"}, {43, "sparc9"}, {188, "tile"},
        {191, "tilegx"}, {3, "386"}, {6, "486"}, {62, "x86-64"},
        {94, "xtensa"}, {0xabc7, "xtensa-old"},
    };
    static char unknown[32];
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        if (type == types[i].val)
            return (char *)types[i].name;
    tb_snprintf(unknown, (int)sizeof unknown, "unknown arch %d", type);
    return unknown;
}

static void elf_print_flags(int arch, int flags)
{
    if (arch == 40) {
        tb_printf(", EABI%u", (flags >> 24) & 0xf);
        if (flags & 0x200) tb_printf(", soft float");
        else if (flags & 0x400) tb_printf(", hard float");
    } else if (arch == 243) {
        static const char *fl[] = { "soft", "single", "double", "quad" };
        if (flags & 1) tb_printf(", C");
        if (flags & 8) tb_printf(", E");
        if (flags & 0x10) tb_printf(", TSO");
        tb_printf(", %s float", fl[(flags & 0x6) / 2]);
    }
}

static void show_symbols(struct sh *table, struct sh *strtab)
{
    char *symtab = rd_elf + table->offset;
    int numsym = (int)(table->size / (rd_bits ? 24 : 16));
    if (!numsym)
        return;
    tb_putc('\n');
    tb_printf("Symbol table '%s' contains %d entries:\n"
              "   Num:    %*s  Size Type    Bind   Vis      Ndx Name\n",
              table->name, numsym, 5 + 8 * rd_bits, "Value");
    for (int i = 0; i < numsym; i++) {
        unsigned st_name = elf_int(&symtab), st_value, st_shndx, st_info, st_other;
        unsigned long long st_size;
        char *name, buf[16], *ndx;
        if (rd_bits) {
            st_info = (unsigned char)*symtab++;
            st_other = (unsigned char)*symtab++;
            st_shndx = elf_short(&symtab);
            st_value = (unsigned)elf_long(&symtab);
            st_size = elf_long(&symtab);
        } else {
            st_value = elf_int(&symtab);
            st_size = elf_int(&symtab);
            st_info = (unsigned char)*symtab++;
            st_other = (unsigned char)*symtab++;
            st_shndx = elf_short(&symtab);
        }
        name = rd_elf + strtab->offset + st_name;
        if (name >= rd_elf + rd_size)
            name = "???";
        if (!st_shndx)
            ndx = "UND";
        else if (st_shndx == 0xfff1)
            ndx = "ABS";
        else {
            tb_snprintf(buf, (int)sizeof buf, "%d", st_shndx);
            ndx = buf;
        }
        tb_printf("%6d: %0*x %5llu %-7s %-6s %-9s%3s %s\n", i, 8 * (rd_bits + 1),
                  st_value, st_size, stt_type((int)(st_info & 0xf)),
                  stb_type((int)(st_info >> 4)), stv_type((int)(st_other & 3)),
                  ndx, name);
    }
}

static int notematch(int namesz, char **p, const char *expected)
{
    if (namesz != (int)wc_strlen(expected) + 1 || !tb_streq(*p, expected))
        return 0;
    *p += namesz;
    return 1;
}

static unsigned long long uleb(char **ptr, char *end)
{
    unsigned long long result = 0;
    int shift = 0;
    do {
        if (*ptr >= end) {
            tb_error("EOF in uleb128");
            wc_exit(1);
        }
        unsigned char b = (unsigned char)**ptr;
        *ptr = *ptr + 1;
        result |= (unsigned long long)(b & 0x7f) << shift;
        shift += 7;
        if (shift > 56) {
            tb_error("uleb128 too long");
            wc_exit(1);
        }
        if (!(b & 0x80))
            break;
    } while (1);
    return result;
}

static void show_attributes(unsigned long long offset, unsigned long long size)
{
    char *attr = rd_elf + offset, *end = rd_elf + offset + size;
    if (offset == size || *attr++ != 'A') {
        tb_error("%s: bad attributes @%lu", rd_file, (unsigned long)offset);
        return;
    }
    elf_int(&attr);
    int found = 0;
    for (int i = 0; i < 32 && attr + i < end; i++)
        if (attr[i] == '\0') {
            found = 1;
            break;
        }
    if (!found) {
        tb_error("%s: bad vendor name", rd_file);
        return;
    }
    tb_printf("\nAttribute Section: %s\n", attr);
    attr += wc_strlen(attr) + 1;
    unsigned long long tag = uleb(&attr, end);
    unsigned len = elf_int(&attr);
    (void)len;
    if (tag == 1) {
        tb_printf("File Attributes\n");
        while (attr < end) {
            tag = uleb(&attr, end);
            tb_printf("  Tag_RISCV_%s: ", riscv_attr_tag((int)tag));
            if (!(tag & 1))
                tb_printf("%lld\n", uleb(&attr, end));
            else {
                tb_printf("%s\n", attr);
                attr += wc_strlen(attr) + 1;
            }
        }
    } else {
        tb_error("%s: unknown attributes tag=%llx", rd_file, tag);
    }
}

static void show_notes(unsigned long long offset, unsigned long long size)
{
    char *note = rd_elf + offset, *end = rd_elf + offset + size;
    if (!fits("note", -1, offset, size))
        return;
    tb_printf("  %-20s%11s\tDescription\n", "Owner", "Data size");
    while (note < end) {
        char *p = note;
        unsigned namesz = elf_int(&p), descsz = elf_int(&p), type = elf_int(&p);
        unsigned j = 0;
        if (namesz > size || descsz > size) {
            tb_error("%s: bad note @%lu", rd_file, (unsigned long)offset);
            return;
        }
        tb_printf("  %-20.*s 0x%08x\t", (int)namesz, p, descsz);
        if (notematch((int)namesz, &p, "GNU")) {
            if (type == 1) {
                tb_printf("NT_GNU_ABI_TAG\tOS: %s, ABI: %u.%u.%u",
                          !elf_int(&p) ? "Linux" : "?", elf_int(&p),
                          elf_int(&p), elf_int(&p));
                j = 1;
            } else if (type == 3) {
                tb_printf("NT_GNU_BUILD_ID\t");
                for (; j < descsz; j++)
                    tb_printf("%02x", (unsigned char)*p++);
            } else if (type == 4) {
                tb_printf("NT_GNU_GOLD_VERSION\t%.*s", (int)descsz, p);
                j = 1;
            } else if (type == 5) {
                tb_printf("NT_GNU_PROPERTY_TYPE_0\n    Properties:");
                while ((long)descsz - (long)j > 0) {
                    int pr_type = (int)elf_int(&p);
                    int pr_size = (int)elf_int(&p);
                    j += 8;
                    if (p > end) {
                        tb_error("%s: bad property @%lu", rd_file, (unsigned long)offset);
                        return;
                    }
                    if (pr_size != 4) {
                        for (int k = 0; k < pr_size; k++)
                            tb_printf("%02x", (unsigned char)*p++);
                        tb_putc('\n');
                        j += (unsigned)pr_size;
                    } else {
                        int pr_data = (int)elf_int(&p);
                        elf_int(&p);
                        j += 8;
                        if (pr_type == (int)0xc0000000) {
                            tb_printf("\tarm64 features:");
                            if (pr_data & 1) tb_printf(" bti");
                            if (pr_data & 2) tb_printf(" pac");
                            tb_putc('\n');
                        } else if (pr_type == (int)0xc0000002) {
                            tb_printf("\tx86 feature:");
                            if (pr_data & 1) tb_printf(" ibt");
                            if (pr_data & 2) tb_printf(" shstk");
                            tb_putc('\n');
                        } else if (pr_type == (int)0xc0008002) {
                            int bit = 1;
                            while (!(pr_data & bit) && bit && bit < 0x40000000)
                                bit <<= 1;
                            tb_printf("\tx86 isa needed: x86-64v%d", bit == 1 ? 1 : 1);
                        } else {
                            tb_printf("\tother (%#x): %#x", pr_type, pr_data);
                            tb_putc('\n');
                        }
                    }
                }
            } else
                p -= 4;
        } else if (notematch((int)namesz, &p, "Android")) {
            if (type == 1) {
                tb_printf("NT_VERSION\tAPI level %u", elf_int(&p));
                j = 1;
                if (descsz >= 132)
                    tb_printf(", NDK %.64s (%.64s)", p, p + 64);
            } else if (type == 5) {
                tb_printf("NT_PAD_SEGMENT\tpad_segment=%u", elf_int(&p));
                j = 1;
            } else
                p -= 8;
        } else if (notematch((int)namesz, &p, "CORE")) {
            char *desc = nt_type_core((int)type);
            if (*desc != '0') {
                tb_printf("%s", desc);
                j = 1;
            }
        } else if (notematch((int)namesz, &p, "LINUX")) {
            char *desc = nt_type_linux((int)type);
            if (*desc != '0') {
                tb_printf("%s", desc);
                j = 1;
            }
        }
        if (!j) {
            tb_printf("0x%x\t", type);
            for (; j < descsz; j++)
                tb_printf("%c%02x", j ? ' ' : '\t', (unsigned char)*p++);
        }
        tb_putc('\n');
        note += 3 * 4 + ((namesz + 3) & ~3u) + ((descsz + 3) & ~3u);
    }
}

static void scan_elf(void)
{
    struct sh dynamic, dynstr, dynsym, shstr, strtab, symtab, s;
    struct ph ph;
    tb_memset(&dynamic, 0, sizeof dynamic);
    tb_memset(&dynstr, 0, sizeof dynstr);
    tb_memset(&dynsym, 0, sizeof dynsym);
    tb_memset(&shstr, 0, sizeof shstr);
    tb_memset(&strtab, 0, sizeof strtab);
    tb_memset(&symtab, 0, sizeof symtab);
    char *hdr = rd_elf;
    int type, machine, version, entry, flags, ehsize, phnum, shstrndx, w;

    if (rd_size < 45 || tb_memcmp(hdr, "\177ELF", 4) != 0) {
        tb_error("%s: not ELF", rd_file);
        return;
    }
    rd_bits = (signed char)hdr[4] - 1;
    rd_endian = (unsigned char)hdr[5];
    if (rd_bits < 0 || rd_bits > 1 || rd_endian < 1 || rd_endian > 2 || hdr[6] != 1) {
        tb_error("%s: bad ELF", rd_file);
        return;
    }
    hdr += 16;
    type = elf_short(&hdr);
    machine = elf_short(&hdr);
    version = (int)elf_int(&hdr);
    entry = (int)elf_long(&hdr);
    rd_phoff = elf_long(&hdr);
    rd_shoff = elf_long(&hdr);
    flags = (int)elf_int(&hdr);
    ehsize = elf_short(&hdr);
    rd_phentsize = elf_short(&hdr);
    phnum = elf_short(&hdr);
    rd_shentsize = elf_short(&hdr);
    rd_shnum = elf_short(&hdr);
    shstrndx = elf_short(&hdr);

    if (fl_h) {
        tb_printf("ELF Header:\n");
        tb_printf("  Magic:   ");
        for (int i = 0; i < 16; i++)
            tb_printf("%02x%c", (unsigned char)rd_elf[i], i == 15 ? '\n' : ' ');
        tb_printf("  Class:                             ELF%d\n", rd_bits ? 64 : 32);
        tb_printf("  Data:                              2's complement, %s endian\n",
                  rd_endian == 2 ? "big" : "little");
        tb_printf("  Version:                           1 (current)\n");
        tb_printf("  OS/ABI:                            %s\n", os_abi((unsigned char)rd_elf[7]));
        tb_printf("  ABI Version:                       %d\n", (signed char)rd_elf[8]);
        tb_printf("  Type:                              %s\n", et_type(type));
        tb_printf("  Machine:                           %s\n", elf_arch_name(machine));
        tb_printf("  Version:                           0x%x\n", version);
        tb_printf("  Entry point address:               0x%x\n", entry);
        tb_printf("  Start of program headers:          %llu (bytes into file)\n", rd_phoff);
        tb_printf("  Start of section headers:          %llu (bytes into file)\n", rd_shoff);
        tb_printf("  Flags:                             0x%x", flags);
        elf_print_flags(machine, flags);
        tb_putc('\n');
        tb_printf("  Size of this header:               %d (bytes)\n", ehsize);
        tb_printf("  Size of program headers:           %d (bytes)\n", rd_phentsize);
        tb_printf("  Number of program headers:         %d\n", phnum);
        tb_printf("  Size of section headers:           %d (bytes)\n", rd_shentsize);
        tb_printf("  Number of section headers:         %d\n", rd_shnum);
        tb_printf("  Section header string table index: %d\n", shstrndx);
    }
    if (rd_phoff > rd_size) { tb_error("%s: bad phoff", rd_file); return; }
    if (rd_shoff > rd_size) { tb_error("%s: bad shoff", rd_file); return; }

    rd_shstrtab = 0;
    rd_shstrtabsz = 0;
    if (shstrndx) {
        if (!get_sh((unsigned)shstrndx, &shstr) || shstr.type != 3) {
            tb_error("%s: bad shstrndx", rd_file);
            return;
        }
        rd_shstrtab = rd_elf + shstr.offset;
        rd_shstrtabsz = shstr.size;
    }

    w = 8 << rd_bits;
    if (fl_S) {
        if (!rd_shnum)
            tb_printf("\nThere are no sections in this file.\n");
        else {
            if (!fl_h)
                tb_printf("There are %d section headers, starting at offset %#llx:\n",
                          rd_shnum, rd_shoff);
            tb_printf("\nSection Headers:\n"
                      "  [Nr] %-17s %-15s %-*s %-6s %-6s ES Flg Lk Inf Al\n",
                      "Name", "Type", w, "Address", "Off", "Size");
        }
    }
    for (int i = 0; i < rd_shnum; i++) {
        if (!get_sh((unsigned)i, &s))
            continue;
        if (s.type == 2) symtab = s;
        else if (s.type == 6) dynamic = s;
        else if (s.type == 11) dynsym = s;
        else if (s.type == 3) {
            if (tb_streq(s.name, ".strtab")) strtab = s;
            else if (tb_streq(s.name, ".dynstr")) dynstr = s;
        }
        if (fl_S) {
            char sh_flags[12];
            int p = 0;
            for (int j = 0; j < 12; j++)
                if (s.flags & (1ULL << j))
                    sh_flags[p++] = "WAXxMSILOGTC"[j];
            sh_flags[p] = '\0';
            tb_printf("  [%2d] %-17s %-15s %0*llx %06llx %06llx %02llx %3s %2d %2d %2lld\n",
                      i, s.name, sh_type((int)s.type), w, s.addr, s.offset,
                      s.size, s.entsize, sh_flags, (int)s.link, (int)s.info,
                      (long long)s.addralign);
        }
    }
    if (fl_S && rd_shnum)
        tb_printf("Key:\n  (W)rite, (A)lloc, e(X)ecute, (M)erge, (S)trings, (I)nfo\n"
                  "  (L)ink order, (O)S, (G)roup, (T)LS, (C)ompressed, x=unknown\n");

    if (fl_l) {
        tb_putc('\n');
        if (!phnum)
            tb_printf("There are no program headers in this file.\n");
        else {
            if (!fl_h)
                tb_printf("Elf file type is %s\nEntry point %#x\n"
                          "There are %d program headers, starting at offset %lld\n\n",
                          et_type(type), entry, phnum, (long long)rd_phoff);
            tb_printf("Program Headers:\n"
                      "  %-14s %-8s %-*s   %-*s   %-7s %-7s Flg Align\n", "Type",
                      "Offset", w, "VirtAddr", w, "PhysAddr", "FileSiz", "MemSiz");
            for (int i = 0; i < phnum; i++) {
                if (!get_ph(i, &ph))
                    continue;
                tb_printf("  %-14s 0x%06llx 0x%0*llx 0x%0*llx 0x%05llx 0x%05llx %c%c%c %#llx\n",
                          ph_type((int)ph.type), ph.offset, w, ph.vaddr, w,
                          ph.paddr, ph.filesz, ph.memsz,
                          (ph.flags & 4) ? 'R' : ' ', (ph.flags & 2) ? 'W' : ' ',
                          (ph.flags & 1) ? 'E' : ' ', ph.align);
                if (ph.type == 3 && ph.filesz < rd_size &&
                    ph.offset < rd_size && ph.filesz - 1 < rd_size - ph.offset) {
                    tb_printf("      [Requesting program interpreter: %*s]\n",
                              (int)ph.filesz - 1, rd_elf + ph.offset);
                }
            }
            tb_printf("\n Section to Segment mapping:\n  Segment Sections...\n");
            for (int i = 0; i < phnum; i++) {
                if (!get_ph(i, &ph))
                    continue;
                tb_printf("   %02d     ", i);
                for (int j = 0; j < rd_shnum; j++) {
                    if (!get_sh((unsigned)j, &s))
                        continue;
                    if (!*s.name)
                        continue;
                    if (s.offset >= ph.offset && s.offset + s.size <= ph.offset + ph.filesz)
                        tb_printf("%s ", s.name);
                }
                tb_putc('\n');
            }
        }
    }

    if (fl_d) {
        char *dyn = rd_elf + dynamic.offset, *end = dyn + dynamic.size;
        tb_putc('\n');
        if (!dynamic.size)
            tb_printf("There is no dynamic section in this file.\n");
        else if (!dynamic.entsize)
            tb_printf("Bad dynamic entry size 0!\n");
        else {
            tb_printf("Dynamic section at offset 0x%llx contains %lld entries:\n"
                      "  %-*s %-20s %s\n", dynamic.offset,
                      (long long)(dynamic.size / dynamic.entsize), w + 2, "Tag",
                      "Type", "Name/Value");
            while (dyn < end) {
                unsigned long long tag = elf_long(&dyn), val = elf_long(&dyn);
                char *dtype = dt_type((int)tag);
                tb_printf(" 0x%0*llx %-20s ", w, tag, dtype + (*dtype != '0'));
                if (*dtype == 'd')
                    tb_printf("%lld\n", (long long)val);
                else if (*dtype == 'b')
                    tb_printf("%lld (bytes)\n", (long long)val);
                else if (*dtype == 's')
                    tb_printf("%s\n", rd_elf + dynstr.offset + val);
                else if (*dtype == 'f' || *dtype == 'F') {
                    typedef struct { int bit; const char *s; } dfbit;
                    static const dfbit df_names[] = {
                        {0, "ORIGIN"}, {1, "SYMBOLIC"}, {2, "TEXTREL"},
                        {3, "BIND_NOW"}, {4, "STATIC_TLS"}, {-1, NULL}
                    };
                    static const dfbit df_1_names[] = {
                        {0, "NOW"}, {1, "GLOBAL"}, {2, "GROUP"}, {3, "NODELETE"},
                        {5, "INITFIRST"}, {27, "PIE"}, {-1, NULL}
                    };
                    const dfbit *names = *dtype == 'f' ? df_names : df_1_names;
                    if (*dtype == 'F')
                        tb_printf("Flags: ");
                    for (int j = 0; names[j].s; j++) {
                        unsigned long long mask = 1ULL << names[j].bit;
                        if (val & mask) {
                            tb_printf("%s%s", names[j].s, (val & ~mask) ? " " : "");
                            val &= ~mask;
                        }
                    }
                    if (val)
                        tb_printf("0x%llx", val);
                    tb_putc('\n');
                } else if (*dtype == 'N' || *dtype == 'R' || *dtype == 'S') {
                    char *str = rd_elf + dynstr.offset + val;
                    if (dynstr.offset > rd_size || val > rd_size ||
                        dynstr.offset > rd_size - val)
                        str = "???";
                    tb_printf("%s: [%s]\n", *dtype == 'N' ? "Shared library" :
                              (*dtype == 'R' ? "Library runpath" : "Library soname"),
                              str);
                } else if (*dtype == 'P') {
                    char *t = dt_type((int)val);
                    int j = (int)wc_strlen(t);
                    if (*t != '0') {
                        t += 2;
                        j -= 3;
                    }
                    tb_printf("%*.*s\n", j, j, t);
                } else
                    tb_printf("0x%llx\n", val);
            }
        }
    }

    if (fl_dynsyms)
        show_symbols(&dynsym, &dynstr);
    if (fl_s)
        show_symbols(&symtab, &strtab);

    if (fl_n) {
        int found = 0;
        for (int i = 0; i < rd_shnum; i++) {
            if (!get_sh((unsigned)i, &s))
                continue;
            if (s.type == 7) {
                tb_printf("\nDisplaying notes found in: %s\n", s.name);
                show_notes(s.offset, s.size);
                found = 1;
            }
        }
        for (int i = 0; !found && i < phnum; i++) {
            if (!get_ph(i, &ph))
                continue;
            if (ph.type == 4) {
                tb_printf("\nDisplaying notes found at file offset 0x%llx "
                          "with length 0x%llx:\n", ph.offset, ph.filesz);
                show_notes(ph.offset, ph.filesz);
            }
        }
    }

    if (fl_A && machine == 243) {
        for (int i = 0; i < rd_shnum; i++) {
            if (!get_sh((unsigned)i, &s))
                continue;
            if (s.type == 0x70000003)
                show_attributes(s.offset, s.size);
        }
    }

    if (find_section(rd_x, &s)) {
        char *p = rd_elf + s.offset;
        long long offset = 0;
        tb_printf("\nHex dump of section '%s':\n", s.name);
        while (offset < (long long)s.size) {
            int space = 2 * 16 + 16 / 4;
            tb_printf("  0x%08lx ", (unsigned long)offset);
            int i;
            for (i = 0; i < 16 && offset < (long long)s.size; offset++, i++) {
                tb_printf("%02x%s", (unsigned char)*p++,
                          " " + !!(i % 4 == 3));
                space -= 2 + !!(i % 4 == 3);
            }
            tb_printf("%*s", space, "");
            for (p -= i; i; i--, p++)
                tb_putc((*p >= ' ' && *p <= '~') ? (unsigned char)*p : '.');
            tb_putc('\n');
        }
        tb_putc('\n');
    }

    if (find_section(rd_p, &s)) {
        char *begin = rd_elf + s.offset, *end = begin + s.size, *p = begin;
        int any = 0;
        tb_printf("\nString dump of section '%s':\n", s.name);
        for (; p < end; p++) {
            if (*p >= 32 && *p <= 126) {
                tb_printf("  [%6lx]  ", (unsigned long)(p - begin));
                while (p < end && *p >= 32 && *p <= 126)
                    tb_putc((unsigned char)*p++);
                tb_putc('\n');
                any = 1;
            }
        }
        if (!any)
            tb_printf("  No strings found in this section.\n");
        tb_putc('\n');
    }
}

int tb_readelf(int argc, char **argv)
{
    static char *files[64];
    int nfiles = 0;
    for (int ai = 1; ai < argc; ai++) {
        const char *a = argv[ai];
        if (tb_streq(a, "--dyn-syms")) {
            fl_dynsyms = 1;
            continue;
        }
        if (tb_streq(a, "--")) {
            for (ai++; ai < argc; ai++)
                if (nfiles < 64)
                    files[nfiles++] = argv[ai];
            break;
        }
        if (a[0] != '-' || a[1] == '\0') {
            if (nfiles < 64)
                files[nfiles++] = argv[ai];
            continue;
        }
        for (int k = 1; a[k] != '\0'; k++) {
            char c = a[k];
            switch (c) {
            case 'A': fl_A = 1; break;
            case 'a': fl_A = fl_d = fl_h = fl_l = fl_n = fl_S = fl_s = 1; break;
            case 'd': fl_d = 1; break;
            case 'e': fl_h = fl_l = fl_S = 1; break;
            case 'h': fl_h = 1; break;
            case 'l': fl_l = 1; break;
            case 'n': fl_n = 1; break;
            case 'S': fl_S = 1; break;
            case 's': fl_s = 1; fl_dynsyms = 1; break;
            case 'p':
            case 'x': {
                const char *val;
                if (a[k + 1] != '\0') {
                    val = &a[k + 1];
                    k = (int)wc_strlen(a) - 1;
                } else if (ai + 1 < argc) {
                    val = argv[++ai];
                } else {
                    tb_error("option -%c needs a section", c);
                    return 1;
                }
                if (c == 'p') { rd_p = (char *)val; fl_p = 1; }
                else { rd_x = (char *)val; fl_x = 1; }
                break;
            }
            default:
                tb_error("unknown option -%c", c);
                return 1;
            }
        }
    }
    if (!(fl_A || fl_d || fl_h || fl_l || fl_n || fl_S || fl_s || fl_dynsyms ||
          fl_x || fl_p)) {
        tb_error("needs a flag: -h -l -S -d -s -n -A -x SECTION -p SECTION -a -e");
        return 1;
    }
    int rc = 0;
    for (int fi = 0; fi < nfiles; fi++) {
        rd_file = files[fi];
        long fd = wc_open(rd_file);
        if (fd < 0) {
            tb_error("%s: %s", rd_file, tb_errstr(fd));
            rc = 1;
            continue;
        }
        struct wc_stat st;
        if (wc_stat(rd_file, &st) < 0) {
            tb_error("%s: cannot stat", rd_file);
            wc_close(fd);
            rc = 1;
            continue;
        }
        if ((st.mode & WC_S_IFDIR) || st.type == WC_ENTRY_DIR) {
            tb_error("%s: not a regular file", rd_file);
            wc_close(fd);
            rc = 1;
            continue;
        }
        if (st.size == 0) {
            tb_error("%s: empty", rd_file);
            wc_close(fd);
            rc = 1;
            continue;
        }
        if (st.size > sizeof rd_img) {
            tb_error("%s: file too large (max %u bytes)", rd_file,
                     (unsigned)(sizeof rd_img));
            wc_close(fd);
            rc = 1;
            continue;
        }
        rd_size = st.size;
        long got = (long)tb_read_all(fd, rd_img, (unsigned long)st.size);
        wc_close(fd);
        if (got < (long)st.size) {
            tb_error("%s: short read", rd_file);
            rc = 1;
            continue;
        }
        rd_elf = rd_img;
        if (nfiles > 1)
            tb_printf("\nFile: %s\n", rd_file);
        scan_elf();
    }
    return rc;
}
