/* WindClone — link script for the /bin/hog memory-limit test.
 *
 * Normal programs live below the user stack window (0xFFC000..0x1000000) and
 * the loader's 12 MiB ceiling fits in that gap only barely. hog exists to
 * overshoot the per-process page budget, so it is placed at 32 MiB — still
 * inside the user window and clear of the stack — where a 13 MiB .bss reaches
 * the loader's page cap instead of tripping the stack-collision fence.
 *
 * SPDX-License-Identifier: MIT
 */
ENTRY(_start)

SECTIONS
{
    . = 0x2000000;

    .text : ALIGN(4096) {
        *(.text.start)
        *(.text)
        *(.text.*)
    }

    .rodata : ALIGN(4096) {
        *(.rodata)
        *(.rodata.*)
    }

    .data : ALIGN(4096) {
        *(.data)
        *(.data.*)
    }

    .bss : ALIGN(4096) {
        __bss_start = .;
        *(.bss)
        *(.bss.*)
        *(COMMON)
        . = ALIGN(8);
        _end = .;
    }

    /DISCARD/ : {
        *(.comment)
        *(.note.gnu.property)
        *(.eh_frame)
        *(.eh_frame_hdr)
        *(.gcc_except_table)
        *(.debug_*)
    }
}
