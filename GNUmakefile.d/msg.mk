# Lot messages de fenetre 0.1.955 : exemple HelloMsg.exe et correctif de pile
# de la barre des taches applique a la compilation.
PE_APPS += build/apps/HelloMsg.exe
pe-examples: build/apps/HelloMsg.exe
build/initrd.tar: build/apps/HelloMsg.exe

build/apps/HelloMsg.exe: tests/pe/hello_msg.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_msg.c -o build/pe/hello_msg.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_msg.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# La barre des taches garde ses tableaux de groupes en stockage statique :
# desktop.c n'est pas modifie dans le depot, la copie est generee au build.
build/ui/desktop/desktop_msg.c: src/kernel/ui/desktop/desktop.c tools/build/patch-desktop-msg.py
	@mkdir -p build/ui/desktop
	python3 tools/build/patch-desktop-msg.py src/kernel/ui/desktop/desktop.c $@

build/ui/desktop/desktop.o: build/ui/desktop/desktop_msg.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
