/* WindClone — the PE reader. See pe.h for what this is and is not.
 *
 * The two headers are read in the order the format lays them out: the MS-DOS
 * header gives the offset of the PE header, the COFF header gives the section
 * count and the optional header's size, and the optional header gives the
 * fields a report needs. The import table is not in any header - it is data
 * inside a section - so every RVA it names is translated through the section
 * table before a byte is read. That translation is the one place a PE parser
 * usually gets away with assuming "RVA == file offset"; here the specimen
 * deliberately puts the imports in a section whose file offset differs from
 * its RVA, so the translation is exercised rather than trusted.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "pe.h"

/* Bounds-checked little-endian readers. `off + width` is computed in unsigned
 * arithmetic after the width check, so a huge `off` cannot wrap into a read
 * that looks in bounds. */
static int rd16(const uint8_t *d, unsigned n, unsigned off, unsigned *v)
{
    if (off > n || n - off < 2)
        return 0;
    *v = (unsigned)d[off] | ((unsigned)d[off + 1] << 8);
    return 1;
}

static int rd32(const uint8_t *d, unsigned n, unsigned off, uint32_t *v)
{
    if (off > n || n - off < 4)
        return 0;
    *v = (uint32_t)d[off] | ((uint32_t)d[off + 1] << 8) |
         ((uint32_t)d[off + 2] << 16) | ((uint32_t)d[off + 3] << 24);
    return 1;
}

static int rd64(const uint8_t *d, unsigned n, unsigned off, uint64_t *v)
{
    uint32_t lo, hi;

    if (!rd32(d, n, off, &lo) || !rd32(d, n, off + 4, &hi))
        return 0;
    *v = (uint64_t)lo | ((uint64_t)hi << 32);
    return 1;
}

/* Copy a NUL-terminated ASCII name out of the file into a fixed buffer. A name
 * longer than the buffer is truncated, because a report that refused to name a
 * long DLL would be less useful than one that shows the first 19 characters. */
static void copy_name(const uint8_t *d, unsigned n, unsigned off, char *out,
                      unsigned cap)
{
    unsigned i = 0;

    while (i + 1 < cap && off + i < n && d[off + i] != 0) {
        out[i] = (char)d[off + i];
        i++;
    }
    out[i] = '\0';
}

/* The one mapping that makes the import table readable: an RVA is relative to
 * the image, a file offset is relative to the start of the file. Everything in
 * the headers is at the same offset in both, and everything in a section moves
 * by (PointerToRawData - VirtualAddress). A section's raw size, not its virtual
 * size, is what the file actually contains, so a byte beyond it is not in the
 * file to be read. */
static int rva_to_off(const uint8_t *d, unsigned n, unsigned sec_off,
                      unsigned nsec, unsigned headers, uint32_t rva,
                      unsigned *out)
{
    uint64_t r = rva;

    if (r < headers) {
        if (r >= n)
            return 0;
        *out = (unsigned)r;
        return 1;
    }

    for (unsigned i = 0; i < nsec; i++) {
        unsigned base = sec_off + i * 40;
        uint32_t vsize, va, rawsize, rawptr;
        uint64_t span;

        if (!rd32(d, n, base + 8, &vsize) || !rd32(d, n, base + 12, &va) ||
            !rd32(d, n, base + 16, &rawsize) || !rd32(d, n, base + 20, &rawptr))
            return 0;
        span = vsize > rawsize ? vsize : rawsize;
        if (r < va || r >= (uint64_t)va + span)
            continue;
        if (r - va >= rawsize)
            return 0;                    /* in .bss: no bytes in the file */
        if ((uint64_t)rawptr + (r - va) >= n)
            return 0;
        *out = (unsigned)((uint64_t)rawptr + (r - va));
        return 1;
    }
    return 0;
}

const char *pe_machine_name(unsigned machine)
{
    switch (machine) {
    case 0x014c: return "i386";
    case 0x8664: return "AMD64";
    case 0x01c4: return "ARMNT";
    case 0xaa64: return "ARM64";
    case 0x0200: return "IA64";
    default:     return NULL;
    }
}

const char *pe_subsystem_name(unsigned subsystem)
{
    switch (subsystem) {
    case 1:  return "native";
    case 2:  return "GUI";
    case 3:  return "console";
    case 9:  return "Windows CE";
    case 10: return "EFI";
    default: return NULL;
    }
}

/* Read the import table. The descriptors are a NUL-terminated array of 20-byte
 * records; each names a DLL and a thunk array whose entries are either a
 * name-RVA or an ordinal (the top bit set). The tables are capped, not trusted:
 * a corrupt file can claim a descriptor that points anywhere, and every access
 * still goes through rva_to_off(). */
static void read_imports(const uint8_t *d, unsigned n, unsigned sec_off,
                         unsigned nsec, unsigned headers, uint32_t imp_rva,
                         uint32_t imp_size, int pe64, struct pe_info *pi)
{
    unsigned max_desc = 8;
    unsigned desc_off, step = pe64 ? 8u : 4u;
    uint64_t flag = pe64 ? 0x8000000000000000ULL : 0x80000000ULL;

    if (imp_size != 0) {
        unsigned by_size = imp_size / 20;
        if (by_size < max_desc)
            max_desc = by_size;
    }
    if (max_desc == 0 || !rva_to_off(d, n, sec_off, nsec, headers, imp_rva,
                                     &desc_off))
        return;

    for (unsigned i = 0; i < max_desc; i++) {
        unsigned at = desc_off + i * 20;
        uint32_t oft, name_rva, first;
        uint32_t thunk_rva;
        unsigned thunk_off, name_off;
        struct pe_import *imp = NULL;

        if (at > n || n - at < 20)
            break;
        if (!rd32(d, n, at, &oft) || !rd32(d, n, at + 12, &name_rva) ||
            !rd32(d, n, at + 16, &first))
            break;
        if (oft == 0 && name_rva == 0 && first == 0)
            break;                       /* the NUL terminator               */

        thunk_rva = oft != 0 ? oft : first;
        pi->import_dlls++;
        if (pi->listed < PE_MAX_IMPORTS) {
            imp = &pi->imports[pi->listed];
            imp->funcs = 0;
            imp->dll[0] = '\0';
            if (name_rva != 0 && rva_to_off(d, n, sec_off, nsec, headers,
                                            name_rva, &name_off))
                copy_name(d, n, name_off, imp->dll, PE_NAME_MAX);
            if (imp->dll[0] == '\0') {
                const char *unk = "(unnamed)";
                unsigned k = 0;
                for (; unk[k] != '\0' && k + 1 < PE_NAME_MAX; k++)
                    imp->dll[k] = unk[k];
                imp->dll[k] = '\0';
            }
            pi->listed++;
        }

        if (thunk_rva == 0 ||
            !rva_to_off(d, n, sec_off, nsec, headers, thunk_rva, &thunk_off))
            continue;

        for (unsigned k = 0; k < 512; k++) {
            unsigned at2 = thunk_off + k * (unsigned)step;
            uint64_t val;

            if (at2 > n || n - at2 < step)
                break;
            if (step == 8) {
                if (!rd64(d, n, at2, &val))
                    break;
            } else {
                uint32_t v32;
                if (!rd32(d, n, at2, &v32))
                    break;
                val = v32;
            }
            if (val == 0)
                break;                   /* end of this DLL's thunks         */
            pi->import_funcs++;

            if ((val & flag) != 0)
                continue;                /* ordinal: no name in the file     */
            {
                uint32_t fn_rva = (uint32_t)(val & 0x7FFFFFFFULL);
                unsigned fn_off;

                if (imp != NULL && imp->funcs < PE_MAX_FUNCS &&
                    rva_to_off(d, n, sec_off, nsec, headers, fn_rva, &fn_off) &&
                    fn_off <= n && n - fn_off >= 3) {
                    /* IMAGE_IMPORT_BY_NAME: a 2-byte hint, then the name. */
                    copy_name(d, n, fn_off + 2, imp->func[imp->funcs],
                              PE_NAME_MAX);
                    if (imp->func[imp->funcs][0] != '\0')
                        imp->funcs++;
                }
            }
        }
    }
}

int pe_parse(const uint8_t *d, unsigned n, struct pe_info *out)
{
    uint32_t lfanew, entry, image_size;
    unsigned machine, sections, optsize, magic, subsys, headers;
    unsigned opt, sec_off;
    int pe64;

    if (d == NULL || out == NULL || n < 64)
        return 0;
    if (d[0] != 'M' || d[1] != 'Z')
        return 0;                        /* not a DOS-shaped file at all     */

    if (!rd32(d, n, 0x3C, &lfanew))
        return -1;
    if (lfanew < 64 || lfanew + 24 > n)
        return -1;
    if (d[lfanew] != 'P' || d[lfanew + 1] != 'E' ||
        d[lfanew + 2] != 0 || d[lfanew + 3] != 0)
        return -1;

    if (!rd16(d, n, lfanew + 4, &machine) ||
        !rd16(d, n, lfanew + 6, &sections) ||
        !rd16(d, n, lfanew + 20, &optsize))
        return -1;
    if (sections == 0 || sections > 96)
        return -1;

    opt = lfanew + 24;
    if (optsize < 2 || opt > n || n - opt < optsize)
        return -1;
    if (!rd16(d, n, opt, &magic))
        return -1;
    if (magic != 0x10B && magic != 0x20B)
        return -1;

    pe64 = (magic == 0x20B);
    if (optsize < (unsigned)(pe64 ? 112 : 96))
        return -1;

    if (!rd32(d, n, opt + 16, &entry) ||
        !rd32(d, n, opt + 56, &image_size) ||
        !rd16(d, n, opt + 68, &subsys) ||
        !rd32(d, n, opt + 60, &headers))
        return -1;

    sec_off = opt + optsize;
    if (sec_off > n || (uint64_t)sections * 40 > n - sec_off)
        return -1;

    out->pe64 = (unsigned)pe64;
    out->machine = machine;
    out->sections = sections;
    out->subsystem = subsys;
    out->entry = entry;
    out->image_size = image_size;
    out->image_base = 0;
    out->import_dlls = 0;
    out->import_funcs = 0;
    out->listed = 0;

    if (pe64) {
        if (!rd64(d, n, opt + 24, &out->image_base))
            return -1;
    } else {
        uint32_t base32;
        if (!rd32(d, n, opt + 28, &base32))
            return -1;
        out->image_base = base32;
    }

    /* Data directory entry 1 is the import table. A file may legitimately have
     * fewer than two entries (a driver with no imports, for instance), in which
     * case there is nothing to walk and zero is the honest count. */
    {
        uint32_t nrva = 0, imp_rva = 0, imp_size = 0;

        if (!rd32(d, n, opt + (pe64 ? 108u : 92u), &nrva))
            return -1;
        if (nrva >= 2) {
            unsigned dd = opt + (pe64 ? 112u : 96u);
            if (!rd32(d, n, dd + 8, &imp_rva) ||
                !rd32(d, n, dd + 12, &imp_size))
                return -1;
        }
        if (imp_rva != 0)
            read_imports(d, n, sec_off, sections, headers, imp_rva, imp_size,
                         pe64, out);
    }
    return 1;
}

#include "string.h"

int pe_map_sections(const uint8_t *data, unsigned len)
{
    if (len < 0x40 || data[0] != 'M' || data[1] != 'Z')
        return -1;
    unsigned e_lfanew = (unsigned)data[0x3C] | ((unsigned)data[0x3D] << 8) |
                        ((unsigned)data[0x3E] << 16) | ((unsigned)data[0x3F] << 24);
    if (e_lfanew + 24 > len)
        return -1;
    if (data[e_lfanew] != 'P' || data[e_lfanew + 1] != 'E' ||
        data[e_lfanew + 2] != 0 || data[e_lfanew + 3] != 0)
        return -1;

    unsigned num_sections = (unsigned)data[e_lfanew + 6] |
                            ((unsigned)data[e_lfanew + 7] << 8);
    unsigned size_opt = (unsigned)data[e_lfanew + 20] |
                        ((unsigned)data[e_lfanew + 21] << 8);
    unsigned opt_off = e_lfanew + 24;
    if (size_opt < 112 || opt_off + size_opt > len)
        return -1;
    /* PE32+ magic. */
    if (data[opt_off] != 0x0B || data[opt_off + 1] != 0x02)
        return -1;

    unsigned image_size = (unsigned)data[opt_off + 56] |
                          ((unsigned)data[opt_off + 57] << 8) |
                          ((unsigned)data[opt_off + 58] << 16) |
                          ((unsigned)data[opt_off + 59] << 24);
    if (image_size == 0 || image_size > (128 * 1024))
        return -1;

    static uint8_t image[128 * 1024];
    memset(image, 0, image_size);

    unsigned sec_off = opt_off + size_opt;
    unsigned mapped = 0;
    for (unsigned i = 0; i < num_sections; i++) {
        unsigned sh = sec_off + i * 40;
        if (sh + 40 > len)
            return -1;
        unsigned virt_size = (unsigned)data[sh + 8] | ((unsigned)data[sh + 9] << 8) |
                             ((unsigned)data[sh + 10] << 16) | ((unsigned)data[sh + 11] << 24);
        unsigned virt_addr = (unsigned)data[sh + 12] | ((unsigned)data[sh + 13] << 8) |
                             ((unsigned)data[sh + 14] << 16) | ((unsigned)data[sh + 15] << 24);
        unsigned raw_size = (unsigned)data[sh + 16] | ((unsigned)data[sh + 17] << 8) |
                            ((unsigned)data[sh + 18] << 16) | ((unsigned)data[sh + 19] << 24);
        unsigned raw_ptr = (unsigned)data[sh + 20] | ((unsigned)data[sh + 21] << 8) |
                           ((unsigned)data[sh + 22] << 16) | ((unsigned)data[sh + 23] << 24);

        unsigned copy = raw_size;
        if (virt_size > 0 && virt_size < copy)
            copy = virt_size;
        if (copy > 0) {
            if (raw_ptr + copy > len)
                return -1;
            if (virt_addr + copy > image_size)
                return -1;
            memcpy(image + virt_addr, data + raw_ptr, copy);
        }
        mapped++;
    }
    (void)image;
    return (int)mapped;
}
