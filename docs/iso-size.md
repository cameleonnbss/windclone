# ISO size

The ISO is written by `tools/build/build-iso.sh` with xorriso. Its size is always a
multiple of 2048 bytes (one CD sector), because ISO 9660 stores every file on a
sector boundary. A small change to the kernel or the initrd that adds a few
hundred bytes therefore does not change the byte size of the image: the new
content still fits in the sectors that were already there, and the trailing
padding is removed (`-no-pad`).

The identical size of v0.1.91..v0.1.94 (9 699 328 bytes) was not a sign that
the new code was missing: `xorriso -indev ... -find / -exec lsdl` shows
`/boot/kernel.elf` growing between builds. The size only moves when the content
crosses a 2048-byte boundary, which is normal for a sector-based image.
"