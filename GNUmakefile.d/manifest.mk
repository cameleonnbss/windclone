# Lot manifeste PE 0.1.951 : exemples valide et invalide.
PE_APPS += build/apps/HelloManifest.exe build/apps/HelloManifestBad.exe
pe-examples: build/apps/HelloManifest.exe build/apps/HelloManifestBad.exe
build/initrd.tar: build/apps/HelloManifest.exe build/apps/HelloManifestBad.exe

build/apps/HelloManifest.exe: tests/pe/hello_manifest.c tests/pe/hello_manifest.rc tests/pe/hello_manifest.xml build/libkernel32.a build/libuser32.a build/libcomctl32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_manifest.c -o build/pe/hello_manifest.o
	$(MINGW_RC) -I tests/pe tests/pe/hello_manifest.rc -O coff -o build/pe/hello_manifest.res
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_manifest.o build/pe/hello_manifest.res build/libkernel32.a build/libuser32.a build/libcomctl32.a

build/apps/HelloManifestBad.exe: tests/pe/hello_manifest_bad.c tests/pe/hello_manifest_bad.rc tests/pe/hello_manifest_bad.xml build/libkernel32.a build/libuser32.a build/libcomctl32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_manifest_bad.c -o build/pe/hello_manifest_bad.o
	$(MINGW_RC) -I tests/pe tests/pe/hello_manifest_bad.rc -O coff -o build/pe/hello_manifest_bad.res
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_manifest_bad.o build/pe/hello_manifest_bad.res build/libkernel32.a build/libuser32.a build/libcomctl32.a
