# WindClone : point d'entree make (lot jeux et compatibilite .exe 0.1.913).
# Le Makefile historique est inclus tel quel ; cette surcouche ajoute la
# compilation de la ressource RT_DIALOG et son lien dans HelloCompat.exe.
# SPDX-License-Identifier: MIT
include Makefile

build/apps/HelloCompat.exe: tests/pe/hello_compat.rc build/libucrt.a
	$(MINGW_RC) -i tests/pe/hello_compat.rc -o build/pe/hello_compat_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_compat.c -o build/pe/hello_compat.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_compat.o build/pe/hello_compat_rc.o build/libkernel32.a build/libuser32.a build/libgdi32.a build/libucrt.a build/libwin32.a
