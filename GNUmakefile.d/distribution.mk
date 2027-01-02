# Lot distribution 0.1.960 : page Systeme generee au build (settings.c reste
# intact dans le depot) et manifeste stable a cote de l'ISO.
DIST_FILES := windclone-version.txt windclone.iso.sha256 windclone-dist.txt

build/ui/desktop/settings_dist.c: src/kernel/ui/desktop/settings.c tools/build/patch-settings-dist.py
	@mkdir -p build/ui/desktop
	python3 tools/build/patch-settings-dist.py src/kernel/ui/desktop/settings.c $@

build/ui/desktop/settings.o: build/ui/desktop/settings_dist.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

iso: $(DIST_FILES)
dist: $(DIST_FILES)

$(DIST_FILES): windclone.iso tools/build/mkdist.py
	python3 tools/build/mkdist.py windclone.iso
