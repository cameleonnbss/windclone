# Lot GDI texte et dessin 0.1.957 : exemple HelloDraw.exe.
PE_APPS += build/apps/HelloDraw.exe
pe-examples: build/apps/HelloDraw.exe
build/initrd.tar: build/apps/HelloDraw.exe

build/apps/HelloDraw.exe: tests/pe/hello_draw.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_draw.c -o build/pe/hello_draw.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_draw.o build/libkernel32.a build/libuser32.a build/libgdi32.a
