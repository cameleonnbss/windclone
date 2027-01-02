# Lot presse-papiers 0.1.952 : exemple HelloClip.exe.
PE_APPS += build/apps/HelloClip.exe
pe-examples: build/apps/HelloClip.exe
build/initrd.tar: build/apps/HelloClip.exe

build/apps/HelloClip.exe: tests/pe/hello_clip.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_clip.c -o build/pe/hello_clip.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_clip.o build/libkernel32.a build/libuser32.a build/libgdi32.a
