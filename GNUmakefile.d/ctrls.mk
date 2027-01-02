# Lot controles Win32 communs 0.1.960 : exemple HelloCtrls.exe.
PE_APPS += build/apps/HelloCtrls.exe
pe-examples: build/apps/HelloCtrls.exe
build/initrd.tar: build/apps/HelloCtrls.exe

build/apps/HelloCtrls.exe: tests/pe/hello_ctrls.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_ctrls.c -o build/pe/hello_ctrls.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_ctrls.o build/libkernel32.a build/libuser32.a build/libgdi32.a
