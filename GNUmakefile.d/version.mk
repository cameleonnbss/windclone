# Lot version PE 0.1.964 : exemple HelloVersion.exe (version.dll + RT_VERSION).
PE_APPS += build/apps/HelloVersion.exe
pe-examples: build/apps/HelloVersion.exe
build/initrd.tar: build/apps/HelloVersion.exe

build/apps/HelloVersion.exe: tests/pe/hello_version.c tests/pe/hello_version.rc build/libkernel32.a build/libversion.a
	@mkdir -p build/apps build/pe
	$(MINGW_RC) -i tests/pe/hello_version.rc -o build/pe/hello_version_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_version.c -o build/pe/hello_version.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_version.o build/pe/hello_version_rc.o build/libkernel32.a build/libversion.a
