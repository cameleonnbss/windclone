# Lot user32 0.1.950 : exemple HelloUser32.exe.
PE_APPS += build/apps/HelloUser32.exe
pe-examples: build/apps/HelloUser32.exe
build/initrd.tar: build/apps/HelloUser32.exe

build/apps/HelloUser32.exe: tests/pe/hello_user32.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_user32.c -o build/pe/hello_user32.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_user32.o build/libkernel32.a build/libuser32.a build/libgdi32.a
