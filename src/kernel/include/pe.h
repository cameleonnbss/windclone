/* WindClone — read a PE header, and say what the file is.
 *
 * A Windows .exe starts with an MS-DOS stub (the "This program cannot be run
 * in DOS mode" one) whose last useful field is a 32-bit offset (`e_lfanew`)
 * to a second header that starts with "PE\0\0". That header names the CPU, the
 * kind of program (console or GUI), where the code starts, how big the image
 * is, and - through an import table that lives in a section, not in the
 * header - which DLLs and which functions the program expects Windows to
 * provide.
 *
 * This file reads all of that and nothing else. It does not map sections, it
 * does not resolve imports, and it cannot run the program: a PE loader needs a
 * Windows-shaped kernel underneath it (see docs/system/WINDOWS-VM-PLAN.md). What it
 * can do honestly is answer `file hello.exe`, the same first question a person
 * asks before trying to run a binary they downloaded. Inspection before
 * execution is the order the roadmap chose on purpose.
 *
 * Every read is bounds-checked against the buffer the caller handed in. A
 * truncated file, a wrong `e_lfanew`, an optional-header magic this parser
 * does not know - each returns an answer instead of walking off the buffer,
 * because the bytes come from a file and a file can be wrong.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PE_H
#define WINDCLONE_PE_H

#include <stdint.h>

#define PE_MAX_IMPORTS 3      /* DLLs whose functions the report names      */
#define PE_MAX_FUNCS   3      /* functions named per DLL                    */
#define PE_NAME_MAX    20     /* "KERNEL32.dll" fits with room to spare     */

/* One imported library, with up to PE_MAX_FUNCS names for the report. The
 * counts in struct pe_info are the real totals; this array is only the part
 * short enough to print on a 56-column line. */
struct pe_import {
    char     dll[PE_NAME_MAX];
    char     func[PE_MAX_FUNCS][PE_NAME_MAX];
    unsigned funcs;           /* names copied into func[]                   */
};

struct pe_info {
    unsigned pe64;            /* 1 for PE32+ (magic 0x20b), 0 for PE32      */
    unsigned machine;         /* COFF Machine field                         */
    unsigned sections;        /* COFF NumberOfSections                      */
    unsigned subsystem;       /* 2 = GUI, 3 = console, ...                  */
    uint32_t entry;           /* AddressOfEntryPoint, an RVA                */
    uint32_t image_size;      /* SizeOfImage in bytes                       */
    uint64_t image_base;      /* preferred load address                     */
    unsigned import_dlls;     /* descriptors in the import table            */
    unsigned import_funcs;    /* thunks (named or ordinal) in all of them   */
    unsigned listed;          /* imports[] entries filled, <= PE_MAX_IMPORTS*/
    struct pe_import imports[PE_MAX_IMPORTS];
};

/* 1 = a PE this parser read; 0 = not an MZ file at all; -1 = it starts with
 * MZ but the PE header is missing or malformed. The caller decides how to
 * word the -1 case; this file will not guess at what the bytes meant. */
int pe_parse(const uint8_t *data, unsigned len, struct pe_info *out);

/* Map a PE32+'s sections into an in-memory image and return the number of
 * sections mapped, or -1 if the file is not a valid PE32+. No imports,
 * relocations or execution are performed. */
int pe_map_sections(const uint8_t *data, unsigned len);

/* Human names for the two numeric fields a report should not print raw.
 * NULL means "no name this table knows"; the caller prints the number. */
const char *pe_machine_name(unsigned machine);
const char *pe_subsystem_name(unsigned subsystem);

/* Version resource d'un fichier PE (lot 0.1.964). Le bloc brut RT_VERSION
 * est rendu dans un tampon kmalloc (a liberer avec kfree) ; les chaines
 * d'identification sont extraites de StringFileInfo. */
struct pe_app_version {
    int found;             /* 1 si une ressource RT_VERSION existe          */
    char product[80];
    char version[32];
    char publisher[80];
    char description[96];
};
int pe_file_version_resource(const char *path, uint8_t **data_out,
                             uint32_t *size_out);
int pe_read_app_version(const char *path, struct pe_app_version *out);
/* Interroge un bloc VS_VERSIONINFO deja charge. Rend 1 et un decalage dans
 * le bloc, la longueur (octets ou caracteres UTF-16) et le type (1 = chaine
 * UTF-16). */
int pe_version_block_query(const uint8_t *block, uint32_t size,
                           const char *subblock, uint32_t *off_out,
                           uint32_t *len_out, int *is_string);

#endif
