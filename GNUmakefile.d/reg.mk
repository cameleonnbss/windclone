# Lot registre 0.1.956 : exemple HelloReg.exe.
PE_APPS += build/apps/HelloReg.exe
pe-examples: build/apps/HelloReg.exe
build/initrd.tar: build/apps/HelloReg.exe

build/apps/HelloReg.exe: tests/pe/hello_reg.c build/libkernel32.a build/libadvapi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_reg.c -o build/pe/hello_reg.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_reg.o build/libkernel32.a build/libadvapi32.a
