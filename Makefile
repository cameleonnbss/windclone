# WindClone — build system
#
# The ISO build targets Linux/WSL/Docker (gcc + nasm + xorriso + qemu).
# On Windows, run `wsl` or use tools/build/fetch-limine.ps1 + WSL make.
#
#   make            -> windclone.iso (bootable on BIOS + UEFI machines)
#   make initrd     -> build/initrd.tar (the tar module packed from rootfs/)
#   make user       -> the userland ELF programs that go into it
#   make run        -> boot the ISO in QEMU (with serial console)
#   make mbr        -> educational 512-byte MBR image (build/mbr.bin)
#   make run-mbr    -> boot the MBR image in QEMU
#   make clean      -> remove build artifacts
#
# SPDX-License-Identifier: MIT

CC      ?= gcc
CXX     ?= g++
RUSTC   ?= rustc
NASM    ?= nasm
XORRISO ?= xorriso
QEMU    ?= qemu-system-x86_64

# Kernel source directories (Linux-style layout). lib/media/helix_mp3 holds
# amalgamated codec sources included by the files beside it, never compiled
# on their own, so lib/media is listed but not lib/media/helix_mp3.
KERNEL_DIRS := init arch/x86 mm sched kernel compat/win32 fs drivers net ipc crypto lib lib/media rust ui/desktop ui/apps ui/games
# Applications Windows 11 declarees explicitement dans ce Makefile (en plus
# des sources decouvertes dans KERNEL_DIRS).
KERNEL_W11_APPS := src/kernel/ui/apps/charmap.c
KERNEL_SRC := $(filter-out $(KERNEL_W11_APPS),$(foreach d,$(KERNEL_DIRS),$(wildcard src/kernel/$(d)/*.c))) $(KERNEL_W11_APPS)
KERNEL_OBJ := $(patsubst src/kernel/%.c,build/%.o,$(KERNEL_SRC)) build/wc_text.o build/smp_trampoline_blob.o
KERNEL_ASM := $(filter-out src/kernel/arch/x86/smp_trampoline.asm,$(foreach d,$(KERNEL_DIRS),$(wildcard src/kernel/$(d)/*.asm)))
KERNEL_ASM_OBJ := $(patsubst src/kernel/%.asm,build/%.asm.o,$(KERNEL_ASM))
KERNEL_CXX_OBJ := build/explorer_nat.o build/explorer_filter.o build/explorer_detail.o build/notewin_layout.o build/taskmgr_model.o build/taskmgr_model_c.o build/wincraft_ui.o build/htmlui.o build/htmlui_kernel.o

# DOOM (v0.1.534): the vendored doomgeneric engine (vendor/doom, GPL-2.0) built
# freestanding for the kernel. Its libc needs (stdio on the initrd, malloc,
# printf) come from src/kernel/ui/games/doom_libc.c; warnings are off for the vendor
# code, which was not written for -Werror or -mno-sse.
DOOM_SRC := $(wildcard vendor/doom/*.c)
DOOM_OBJ := $(patsubst vendor/doom/%.c,build/doom_%.o,$(DOOM_SRC))
DOOM_CFLAGS := -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie -no-pie \
               -mno-red-zone -mcmodel=kernel \
               -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
               -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
               -DNORMALUNIX -DLINUX -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
               -DFEATURE_SOUND -DWINDCLONE_SOUND \
               -nostdinc -Ivendor/doom/wclib -Ivendor/doom \
               -I$(shell $(CC) -print-file-name=include)

# initrd: the bootloader loads this tar as a module; rebuild when any
# file under rootfs/ changes.
ROOTFS_FILES := $(shell find rootfs -type f 2>/dev/null)
INITRD       := build/initrd.tar

# Userland programs: real ELF64 executables, linked at USER_BASE by
# linkers/user.ld and mapped segment by segment by src/kernel/fs/binfmt_elf.c.
# The rule below is a pattern, so adding a command is two edits, not four:
# a src/user/<name>.c and its name here.
USER_BINS := build/js build/jvm build/md2html build/cxxstl build/hello build/motd build/ls build/cat build/echo build/tick build/spin build/exit build/waiter build/bell build/reaper build/vanish build/whoami build/id build/su build/login build/orphan build/nest build/hold build/save build/keys build/note build/view build/copy build/fc build/find build/sort build/certutil build/where build/date build/time build/pkg build/service build/chkconfig build/browser build/unzip build/imgview build/vidplay build/vptest build/fault build/deep build/cowtest build/procstress build/cycle30 build/calc build/audiotest build/badptr build/hog build/udptest build/procinfo build/cpuhog build/mtworker build/mblock build/killme build/sigcheck build/sigign build/expr build/asmbench build/wakebench build/schedbench build/sh build/cp build/mv build/install build/rm build/trash build/mkdir build/rmdir build/touch build/grep build/head build/tail build/wc build/uname build/env build/which build/tee build/sed build/ps build/kill build/ln build/readlink build/stat build/chmod build/chown build/umask build/posixdemo build/sleep build/sigtest build/polltest build/mmaptest build/systest build/pietest build/texttest build/tlstest build/libtest build/interptest build/dltest build/vertest build/awk build/less build/more build/vi build/nano build/edit build/tar build/gzip build/gunzip build/make build/crond build/crontab build/syslogd build/logger build/logrotate build/journalctl build/locale build/localedef build/df build/du build/mpy build/top build/dmesg build/mount build/umount build/lsblk build/blkid build/fdisk build/mknod build/mkfs.vfat build/fsck.vfat build/apt build/winget build/at build/atq build/atrm build/atd build/useradd build/userdel build/passwd build/sudo build/groups build/groupadd build/groupdel build/usermod build/getent build/getty build/pstree build/pgrep build/pkill build/renice build/ifconfig build/ip build/route build/ping build/dns build/wget build/netfail build/netbench build/unixsocktest build/inetd build/httpd build/telnetd build/ss build/netstat build/nettest build/ftpd build/ftp build/memvictim build/memattack
USER_HDRS := $(wildcard src/user/*.h) src/kernel/include/wcabi.h

# Optional Rust component: built only when rustc and the bare-metal target
# core library are installed, skipped otherwise so the C/asm build never
# depends on a Rust toolchain being installed. Checking the target library
# here (like tools/build/build-rust.sh does) matters: a distro rustc alone skips
# the build, and without this check the missing build/rusthello would make
# initrd and the ISO look out of date on every make invocation.
RUSTC_BIN := $(shell command -v rustc 2>/dev/null || (test -x /tmp/rust/cargo/bin/rustc && echo /tmp/rust/cargo/bin/rustc))
RUSTC_TARGET_LIBDIR := $(shell if [ -n "$(RUSTC_BIN)" ]; then t=$$($(if $(filter /tmp/rust/%,$(RUSTC_BIN)),RUSTUP_HOME=/tmp/rust/rustup CARGO_HOME=/tmp/rust/cargo,) "$(RUSTC_BIN)" --print target-libdir --target x86_64-unknown-none 2>/dev/null); ls "$$t"/libcore-*.rlib >/dev/null 2>&1 && echo yes; fi)
ifneq ($(RUSTC_TARGET_LIBDIR),)
USER_BINS += build/rusthello
endif

# Duktape (vendored, MIT) is the one userland object compiled with SSE2: its C
# API passes doubles in XMM registers and the engine uses SSE2 arithmetic. The
# kernel enables SSE at boot and switches FXSAVE state per process.
DUKCFLAGS := -std=gnu11 -O2 -Wall -Wextra \
             -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare \
             -Wno-unused-but-set-variable -Wno-format-truncation \
             -ffreestanding -fno-pic -fno-pie -mno-red-zone \
             -msse2 -mfpmath=sse \
             -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
             -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
             -Ivendor/duktape -Isrc/kernel/include -Isrc/user -MMD -MP

# -mno-sse... : keep gcc from emitting SSE/AVX. At boot time CR4/XMM state
# is not guaranteed, and -O2 happily vectorises loops (movdqa etc.) which
# faults before we even have an IDT -> triple fault. Same flags Linux uses.
CFLAGS  := -std=gnu11 -O2 -Wall -Wextra -Werror \
           -ffreestanding -fno-pic -fno-pie -no-pie \
           -mno-red-zone -mcmodel=kernel \
           -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
           -fno-stack-protector -fno-asynchronous-unwind-tables \
           -fno-omit-frame-pointer \
           -fno-builtin -Ivendor -Isrc -Isrc/kernel/include -Isrc/kernel/lib/media \
           -MMD -MP
LDFLAGS := -T linkers/kernel.ld -nostdlib -static -no-pie \
           -z max-page-size=0x1000 -Wl,--build-id=none

# Userland is compiled like the kernel - no libc, and the same no-SSE rule, so
# that a fault in ring 3 cannot be gcc vectorising a loop on an FPU state we
# never initialised. It is NOT compiled like the kernel in one respect: no
# -mcmodel=kernel. A program lives at 0x400000, in the lower half, where the
# small code model is correct and the kernel model would not even link.
UCFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror \
           -ffreestanding -fno-pic -fno-pie \
           -mno-red-zone \
           -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
           -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
           -Isrc/kernel/include -Isrc/user -Isrc \
           -MMD -MP
# noexecstack is spelled without a hyphen: `noexec-stack` is silently
# "ignored", which is how a build can look tidy and still emit an executable
# stack segment.
#
# -Wl,-s drops the symbol and string tables. Nothing in this system reads them
# at runtime - the loader walks program headers only - and the initrd lives in
# RAM, so an unstripped program costs 12 KiB of memory for bytes no page will
# ever hold.
ULDFLAGS := -T linkers/user.ld -nostdlib -static -no-pie \
            -z max-page-size=0x1000 -z noexecstack \
            -Wl,--build-id=none -Wl,-s

# C++ userland components (v0.1.479): real objects, RAII and C++ exceptions.
# The program itself is compiled like the C programs (freestanding, no libc,
# no libstdc++), but exceptions need unwind tables, so this rule keeps
# .eh_frame/.gcc_except_table (see linkers/user.ld) and links the compiler's
# C++ support library + unwinder. src/user/cxx/runtime.cpp supplies the glue
# libsupc++ expects from a hosted C library (new/delete, __cxa_* hooks, ...).
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror \
            -ffreestanding -fno-pic -fno-pie \
            -mno-red-zone \
            -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
            -fno-stack-protector -fno-rtti -fexceptions \
            -fasynchronous-unwind-tables -fno-builtin -fno-threadsafe-statics \
            -fno-use-cxa-atexit \
            -Isrc/kernel/include -Isrc/user -Isrc -MMD -MP
CXX_SUPCXX := $(shell $(CXX) -print-file-name=libsupc++.a)
CXX_EH     := $(shell $(CXX) -print-file-name=libgcc_eh.a)
CXX_LIBGCC := $(shell $(CXX) -print-file-name=libgcc.a)

.PHONY: all kernel iso usb initrd run mbr run-mbr clean fetch-limine user check-icons verify-iso test-cxx test-rust test-python test-pe test-pe-modules test-net pe-examples readme-captures

all: iso

# The shell's icons are real files: every WC_ICON_* a source mentions must be
# in the generated table with pixels at every size, must not be a placeholder
# (a flat colour square), must not be a copy of another icon, and must have a
# call site. tools/tests/local-test.sh runs this first, before QEMU is even started.
check-icons:
	python3 tools/ci/check-icons.py

check-captures:
	python3 tools/ci/check-captures.py

# ---- kernel ---------------------------------------------------------

build/%.o: src/kernel/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# UCRT math (lot 0.1.662): seul objet noyau compile avec SSE (les fonctions
# math de jq). win32_math.c sauvegarde/restaure XMM autour de chaque appel.
build/compat/win32/win32_math.o: src/kernel/compat/win32/win32_math.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie -no-pie -mno-red-zone -mcmodel=kernel -msse2 -mfpmath=sse -fno-stack-protector -fno-asynchronous-unwind-tables -fno-omit-frame-pointer -fno-builtin -Ivendor -Isrc -Isrc/kernel/include -Isrc/kernel/lib/media -MMD -MP -c $< -o $@

# 64-bit assembly (interrupt stubs) linked into the kernel ELF
build/%.asm.o: src/kernel/%.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 -o $@ $<

# Trampoline AP (0.1.910): blob binaire plat embarque dans le noyau.
build/smp_trampoline.bin: src/kernel/arch/x86/smp_trampoline.asm
	@mkdir -p build
	$(NASM) -f bin -o $@ $<

build/smp_trampoline_blob.o: build/smp_trampoline.bin
	@mkdir -p build
	cd build && objcopy -I binary -O elf64-x86-64 -B i386:x86-64 smp_trampoline.bin smp_trampoline_blob.o

# Rust kernel module (v0.1.480): src/kernel/rust/wc_text.rs is no_std safe-code UTF-8
# validation shared with Notepad. rustc emits one relocatable object with no
# SSE, kernel code model and abort panics; src/kernel/rust/rust_text.c wraps it
# with a C ABI and the panic/self-test glue. `make test-rust` runs the same
# source under the hosted test harness.
RUSTC_FLAGS ?= --edition=2021 -C opt-level=2 -C panic=abort \
               -C debug-assertions=off -C overflow-checks=off \
               -C relocation-model=static -C code-model=kernel \
               -C target-feature=-sse,-sse2,-avx

build/wc_text.o: src/kernel/rust/wc_text.rs src/kernel/rust/wc_clock.rs src/kernel/rust/wc_keys.rs src/kernel/rust/wc_sched.rs src/kernel/rust/wc_update.rs src/kernel/rust/wc_json.rs src/kernel/rust/wc_css.rs src/kernel/rust/wc_slice.rs
	@mkdir -p build
	$(RUSTC) --crate-name wc_text --crate-type=lib --emit=obj -o $@ \
	    $(RUSTC_FLAGS) $<

# C++ kernel component (v0.1.489): Explorer's natural-order comparator. Same
# freestanding constraints as the C kernel (no SSE, kernel code model) plus
# -fno-exceptions/-fno-rtti so no libstdc++ runtime is needed.
KERNEL_CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror \
                  -ffreestanding -fno-pic -fno-pie -no-pie -mno-red-zone \
                  -mcmodel=kernel -mno-sse -mno-sse2 -mno-avx -mno-mmx \
                  -mno-80387 -msoft-float -fno-stack-protector \
                  -fno-asynchronous-unwind-tables -fno-builtin \
                  -fno-exceptions -fno-rtti -fno-threadsafe-statics \
                  -fno-use-cxa-atexit -Isrc/kernel/include -Isrc/user -Isrc -MMD -MP

build/explorer_nat.o: src/kernel/ui/desktop/explorer_nat.cpp src/kernel/include/explorer_nat.hpp src/kernel/include/explorer_nat.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# Explorer search/filter engine (v0.1.500): query tokens/wildcards/exclusions
# and type/date/size filters, shared between kernel and host tests.
build/explorer_filter.o: src/kernel/ui/desktop/explorer_filter.cpp src/kernel/include/explorer_filter.hpp src/kernel/include/explorer_filter.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# Explorer detail view (v0.1.503): column model, header hit test and sorting,
# shared between the kernel and the hosted C++ test.
build/explorer_detail.o: src/kernel/ui/desktop/explorer_detail.cpp src/kernel/include/explorer_detail.hpp src/kernel/include/explorer_detail.h src/kernel/include/explorer_nat.hpp
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# Notepad layout engine (v0.1.507): Fluent ribbon measurement/hit zones,
# Font/Format dropdowns, tab strip, editor line height / wrap / caret column.
build/notewin_layout.o: src/kernel/ui/apps/notewin_layout.cpp src/kernel/include/notewin_layout.hpp src/kernel/include/notewin_layout.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# Task Manager model (v0.1.519): column sort, refresh/keep-pid and CPU math.
build/taskmgr_model.o: src/kernel/ui/desktop/taskmgr_model.cpp src/kernel/include/taskmgr_model.hpp src/kernel/include/taskmgr_model.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

build/taskmgr_model_c.o: src/kernel/ui/desktop/taskmgr_model_c.cpp src/kernel/include/taskmgr_model.hpp src/kernel/include/taskmgr_model.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# WinCraft interface (v0.1.514): C++17 menus/inventory/HUD, no exceptions.
build/ui/wincraft.o: src/kernel/ui/games/wincraft_draw.inc src/kernel/ui/games/wctex_data.h src/kernel/ui/games/wcsfx_data.h src/kernel/ui/games/wcmob_data.h src/kernel/ui/games/wcenv_data.h src/kernel/ui/games/wcsel_data.h src/kernel/ui/games/wcpano_data.h src/kernel/ui/games/wclogo_data.h

build/wincraft_ui.o: src/kernel/ui/games/wincraft_ui.cpp src/kernel/include/wincraft_logic.hpp src/kernel/include/wincraft_items.h src/kernel/include/wincraft.h src/kernel/include/wcfont.h src/kernel/ui/games/wchud_data.h src/kernel/ui/games/wcgui_data.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

# HTML/CSS interface layout engine (v0.1.642): login, Settings, widgets, help.
build/htmlui.o: src/kernel/ui/desktop/htmlui.cpp src/kernel/include/htmlui.hpp
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

build/htmlui_kernel.o: src/kernel/ui/desktop/htmlui_kernel.cpp src/kernel/include/htmlui.hpp src/kernel/include/htmlui.h
	@mkdir -p build
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

build/doom_%.o: vendor/doom/%.c
	@mkdir -p build
	$(CC) $(DOOM_CFLAGS) -c $< -o $@

# Modules .wcm : ELF64 relogeables compiles en -mcmodel=large pour vivre dans
# le tas du noyau, charges au demarrage par src/kernel/kernel/module.c.
MODCFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror \
             -ffreestanding -fno-pic -fno-pie -mno-red-zone -mcmodel=large \
             -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
             -fno-stack-protector -fno-asynchronous-unwind-tables \
             -fno-omit-frame-pointer -fno-builtin \
             -Ivendor -Isrc -Isrc/kernel/include -Isrc/kernel/lib/media -MMD -MP

build/mouse.wcm: src/modules/mouse.c src/kernel/include/module.h src/kernel/include/mouse.h
	@mkdir -p build
	$(CC) $(MODCFLAGS) -c $< -o $@

build/wctest.wcm: src/modules/wctest.c src/kernel/include/module.h src/kernel/include/serial.h
	@mkdir -p build
	$(CC) $(MODCFLAGS) -c $< -o $@

# Elf malformes pour l'auto-test du chargeur (commande shell modtest).
BAD_WCM := build/bad_header.wcm build/bad_sections.wcm build/bad_reloc.wcm build/bad_sym.wcm build/bad_meta.wcm
$(BAD_WCM): build/wctest.wcm tools/build/mkwcm-bad.py
	python3 tools/build/mkwcm-bad.py build/wctest.wcm $(BAD_WCM)

# BearSSL (v0.1.641, MIT, vendor/bearssl/): TLS 1.2 client + X.509 minimal.
# Built freestanding with the kernel flags; OS entropy/time hooks disabled and
# fed from the kernel (wc_rand_bytes, rtc_unix_now). Warnings are off for
# vendor code not written for -Werror.
BEARSSL_SRC := $(wildcard vendor/bearssl/src/*/*.c)
BEARSSL_OBJ := $(patsubst vendor/bearssl/src/%.c,build/bearssl_%.o,$(BEARSSL_SRC))
# Disable AES-NI/PCLMUL and SSE2: their target attributes and intrinsics
# emit XMM instructions even with -mno-sse, and the kernel has no XMM state.
BEARSSL_CFLAGS := -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie -no-pie \
                  -mno-red-zone -mcmodel=kernel \
                  -DBR_AES_X86NI=0 -DBR_SSE2=0 \
                  -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
                  -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
                  -fno-omit-frame-pointer \
                  -DBR_USE_UNIX_TIME=0 -DBR_USE_URANDOM=0 -DBR_USE_GETENTROPY=0 \
                  -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 \
                  -Ivendor/bearssl/shim -Ivendor/bearssl/inc -Ivendor/bearssl/src \
                  -Isrc/kernel/include -Isrc -MMD -MP
build/bearssl_%.o: vendor/bearssl/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(BEARSSL_CFLAGS) -c $< -o $@
build/net/tls.o build/net/bearssl_port.o: CFLAGS += -Ivendor/bearssl/inc -Ivendor/bearssl/shim
build/net/bearssl_roots.o: CFLAGS += -Ivendor/bearssl/inc -Ivendor/bearssl/shim
build/net/bearssl_roots.o: src/kernel/net/bearssl_roots.c src/kernel/net/bearssl_roots.h src/kernel/fs/root_store.c tools/assets/mkbearssl_roots.py
	@mkdir -p build/net
	$(CC) $(BEARSSL_CFLAGS) -c $< -o $@

build/kernel.elf: $(KERNEL_OBJ) $(KERNEL_CXX_OBJ) $(KERNEL_ASM_OBJ) $(DOOM_OBJ) $(BEARSSL_OBJ) linkers/kernel.ld
	$(CC) $(LDFLAGS) -o $@ $(KERNEL_OBJ) $(KERNEL_CXX_OBJ) $(KERNEL_ASM_OBJ) $(DOOM_OBJ) $(BEARSSL_OBJ) -lgcc

kernel: build/kernel.elf

# ---- initrd (tar module, parsed in place by src/kernel/fs/initrd.c) -----

# Each program is two steps: an object, then a link against the userland
# script. -nostdlib means what it says - there is no crt1.o and no libgcc, so
# a reference to memcpy() fails the build instead of faulting at runtime.
build/hello.o: src/user/hello.asm
	@mkdir -p build
	$(NASM) -f elf64 -o $@ $<

# Every C program: compile, then link against the userland script. An explicit
# rule (hello.o above) always beats a pattern rule, which is why the assembled
# program can keep its nasm step while sharing the link step below.
#
# The headers are listed as prerequisites on purpose: wcabi.h is the contract
# between kernel and program, so editing it has to rebuild userland, and a
# stale build/ls.o carrying the old struct layout is exactly the kind of bug a
# clean CI would not be able to reproduce.
build/%.o: src/browser/%.c
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

build/%.o: src/user/%.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

# /bin/more shares the streaming pager of /bin/less.
build/more: build/less
	@cp build/less $@

# Freestanding Rust component: src/rust/rusthello.rs -> build/rusthello.
build/rusthello: src/rust/rusthello.rs tools/build/build-rust.sh linkers/user.ld
	@mkdir -p build
	./tools/build/build-rust.sh src/rust/rusthello.rs $@

build/duktape.o: vendor/duktape/duktape.c vendor/duktape/duktape.h vendor/duktape/duk_config.h
	@mkdir -p build
	$(CC) $(DUKCFLAGS) -c $< -o $@

# /bin/js (v0.1.643): Duktape runner for tool scripts outside the browser.
build/js.o: src/user/js.c src/browser/js/duk_port.h vendor/duktape/duktape.h $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -Ivendor/duktape -Isrc/browser/js -c $< -o $@

build/js: build/js.o build/duktape.o build/duk_port.o build/duk_asm.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/js.o build/duktape.o build/duk_port.o build/duk_asm.o

build/browser_js.o: src/browser/js/browser_js.c src/browser/js/browser_js.h src/browser/js/duk_port.h src/browser/js/js_prelude.h src/browser/render/gfxfont.h $(USER_HDRS)
	@mkdir -p build
	$(CC) $(DUKCFLAGS) -c $< -o $@

build/duk_port.o: src/browser/js/duk_port.c src/browser/js/duk_port.h $(USER_HDRS)
	@mkdir -p build
	$(CC) $(DUKCFLAGS) -c $< -o $@

build/duk_asm.o: src/browser/js/duk_asm.asm
	@mkdir -p build
	$(NASM) -f elf64 -o $@ $<

build/%: build/%.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ $<

# Linux-style names for the FAT formatter/checker (0.1.840).
build/mkfs.vfat: build/mkfs_vfat
	@cp build/mkfs_vfat build/mkfs.vfat
build/fsck.vfat: build/fsck_vfat
	@cp build/fsck_vfat build/fsck.vfat

# ET_DYN/PIE test (v0.1.508): a real PIE with two R_X86_64_RELATIVE relocations.
build/pietest.o: src/user/pietest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIE -c $< -o $@

build/pietest: build/pietest.o
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--no-dynamic-linker \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

# ET_DYN/PIE static TLS test (v0.1.513): PT_TLS + __thread in -fPIE code.
build/tlstest.o: src/user/tlstest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIE -c $< -o $@

build/tlstest: build/tlstest.o
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--no-dynamic-linker \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

# Shared library loaded by the kernel at startup (v0.1.514).
build/libwc.o: src/user/libwc.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/libwc.so: build/libwc.o
	$(CC) -nostdlib -shared -Wl,-soname,libwc.so -Wl,--hash-style=sysv \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

build/libtest.o: src/user/libtest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/libtest: build/libtest.o build/libwc.so
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--no-dynamic-linker \
	    -Wl,--hash-style=sysv -Wl,--allow-shlib-undefined \
	    -Wl,--build-id=none -Wl,-s -o $@ $< \
	    -Lbuild -lwc

# Program interpreter (v0.1.517) and a GNU-hash shared library.
build/ld-wc.so: src/user/ldwc.S
	@mkdir -p build
	$(CC) -nostdlib -shared -Wl,-soname,ld-wc.so -Wl,-e,_start \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

build/libgnu.o: src/user/libgnu.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/libgnu.so: build/libgnu.o
	$(CC) -nostdlib -shared -Wl,-soname,libgnu.so -Wl,--hash-style=gnu \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

build/interptest.o: src/user/interptest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/interptest: build/interptest.o build/libgnu.so build/ld-wc.so
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--dynamic-linker=/lib/ld-wc.so \
	    -Wl,--hash-style=gnu -Wl,--allow-shlib-undefined \
	    -Wl,--build-id=none -Wl,-s -o $@ $< \
	    -Lbuild -lgnu

build/dltest.o: src/user/dltest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/dltest: build/dltest.o
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--no-dynamic-linker \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

# Versioned library and lazy-binding test (v0.1.519).
build/libver.o: src/user/libver.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -c $< -o $@

build/libver.so: build/libver.o src/user/libver.map
	$(CC) -nostdlib -shared -Wl,-soname,libver.so -Wl,--hash-style=gnu \
	    -Wl,--version-script=src/user/libver.map \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

build/vertest.o: src/user/vertest.c $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -fPIC -fcf-protection=none -c $< -o $@

build/vertest: build/vertest.o build/libver.so
	$(CC) -nostdlib -pie -Wl,-e,_start -Wl,--no-dynamic-linker \
	    -Wl,-z,lazy -Wl,--hash-style=gnu -Wl,--allow-shlib-undefined \
	    -Wl,--build-id=none -Wl,-s -o $@ $< \
	    -Lbuild -lver

# First C++ program: /bin/expr (v0.1.479).
build/cxx_runtime.o: src/user/cxx/runtime.cpp src/user/cxx/runtime.hpp $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/expr.o: src/user/expr.cpp src/user/cxx/runtime.hpp src/user/cxx/expr_core.hpp $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/expr: build/expr.o build/cxx_runtime.o linkers/user.ld
	$(CXX) $(ULDFLAGS) -o $@ build/expr.o build/cxx_runtime.o \
	    $(CXX_SUPCXX) $(CXX_EH) $(CXX_LIBGCC)

# /bin/java (v0.1.645): machine Java libre en C++ (classfile + jar, userland).
build/jvm.o: src/user/jvm.cpp src/user/inflate.h src/user/cxx/runtime.hpp $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/jvm: build/jvm.o build/cxx_runtime.o linkers/user.ld
	$(CXX) $(ULDFLAGS) -o $@ build/jvm.o build/cxx_runtime.o \
	    $(CXX_SUPCXX) $(CXX_EH) $(CXX_LIBGCC)

# /bin/md2html (v0.1.829): convertisseur Markdown -> HTML en C++ freestanding.
build/md2html.o: src/user/md2html.cpp src/user/cxx/md_core.hpp src/user/cxx/runtime.hpp $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/md2html: build/md2html.o build/cxx_runtime.o linkers/user.ld
	$(CXX) $(ULDFLAGS) -o $@ build/md2html.o build/cxx_runtime.o \
	    $(CXX_SUPCXX) $(CXX_EH) $(CXX_LIBGCC)

# /bin/cxxstl (v0.1.869): STL subset + real exceptions in ring 3.
build/cxxstl.o: src/user/cxxstl.cpp src/user/cxx/stl.hpp src/user/cxx/exception.hpp src/user/cxx/runtime.hpp $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/cxxstl: build/cxxstl.o build/cxx_runtime.o linkers/user.ld
	$(CXX) $(ULDFLAGS) -o $@ build/cxxstl.o build/cxx_runtime.o \
	    $(CXX_SUPCXX) $(CXX_EH) $(CXX_LIBGCC)

# MicroPython (vendored, MIT) for ring-3 Python scripts: /bin/mpy. The
# port's Makefile builds the py/ core with the same no-libc/no-SSE rules as
# the other userland programs and links it against linkers/user.ld.
MPY_DIR := vendor/micropython
MPY_PORT := $(MPY_DIR)/ports/windclone
MPY_DEPS := $(wildcard $(MPY_DIR)/py/*) $(wildcard $(MPY_PORT)/*.[ch]) \
            $(wildcard $(MPY_PORT)/*.h) $(wildcard $(MPY_PORT)/shim/*.h) \
            $(MPY_PORT)/Makefile linkers/user.ld src/kernel/include/wcabi.h

build/mpy: $(MPY_DEPS)
	@mkdir -p build/mpy-build
	+$(MAKE) -C $(MPY_PORT) -s BUILD=$(CURDIR)/build/mpy-build
	cp build/mpy-build/mpy $@

# Host test for the C++ expression core: same header, hosted g++/libstdc++.
build/expr_host_test: tests/cxx/expr_test.cpp src/user/cxx/expr_core.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/expr_test.cpp

build/explorer_nat_test: tests/cxx/explorer_nat_test.cpp src/kernel/include/explorer_nat.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/explorer_nat_test.cpp

build/explorer_filter_test: tests/cxx/explorer_filter_test.cpp src/kernel/include/explorer_filter.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/explorer_filter_test.cpp

build/explorer_detail_test: tests/cxx/explorer_detail_test.cpp src/kernel/include/explorer_detail.hpp src/kernel/include/explorer_detail.h src/kernel/include/explorer_nat.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/explorer_detail_test.cpp

build/wincraft_logic_test: tests/cxx/wincraft_logic_test.cpp src/kernel/include/wincraft_logic.hpp src/kernel/include/wincraft_items.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/wincraft_logic_test.cpp
build/wincraft_survival_test: tests/cxx/wincraft_survival_test.cpp src/kernel/include/wincraft_survival.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/wincraft_survival_test.cpp

build/wincraft_biomes_test: tests/cxx/wincraft_biomes_test.cpp src/kernel/include/wincraft_biomes.h src/kernel/include/wincraft_items.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/wincraft_biomes_test.cpp

build/wincraft_caves_test: tests/cxx/wincraft_caves_test.cpp src/kernel/include/wincraft_caves.h src/kernel/include/wincraft_items.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/wincraft_caves_test.cpp

build/notewin_layout_test: tests/cxx/notewin_layout_test.cpp src/kernel/include/notewin_layout.hpp src/kernel/include/notewin_layout.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/notewin_layout_test.cpp

build/browser_layout_test: tests/cxx/browser_layout_test.cpp src/browser/layout/browser_layout.hpp src/browser/layout/browser_layout.cpp src/browser/layout/browser_layout_calc.cpp src/browser/layout/browser_layout_grid.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/browser_layout_test.cpp src/browser/layout/browser_layout.cpp src/browser/layout/browser_layout_calc.cpp src/browser/layout/browser_layout_grid.cpp

build/taskmgr_model_test: tests/cxx/taskmgr_model_test.cpp src/kernel/include/taskmgr_model.hpp src/kernel/ui/desktop/taskmgr_model.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ tests/cxx/taskmgr_model_test.cpp src/kernel/ui/desktop/taskmgr_model.cpp

# Host test for the SEH decoding helpers (win32_seh.h, 0.1.692).
build/win32_seh_host_test: tests/cxx/win32_seh_test.c src/kernel/include/win32_seh.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Isrc/kernel/include -o $@ tests/cxx/win32_seh_test.c

# Host test for the awk language engine (/bin/awk, 0.1.545).
build/awk_host_test: tests/cxx/awk_test.c src/user/awk_core.h src/user/uregex.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/kernel/include -Isrc/user -o $@ tests/cxx/awk_test.c

# Host test for the base locale engine and shipped catalogs (0.1.558).
build/locale_host_test: tests/cxx/locale_test.c src/user/locale_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/locale_test.c

# Host test for the df/du helpers (0.1.561).
build/dfdu_host_test: tests/cxx/dfdu_test.c src/user/dfdu_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/dfdu_test.c

# Host test for the cron engine (crond/crontab, 0.1.549 -> 0.1.550 after WinCraft 0.1.549).
build/cron_host_test: tests/cxx/cron_test.c src/user/cron_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/cron_test.c

# Host test for the minimal make engine (/bin/make, 0.1.548).
build/make_host_test: tests/cxx/make_test.c src/user/make_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/make_test.c

# miniz 3.0.2 (MIT, vendor/miniz/) adapté en freestanding pour /bin/gzip
# (0.1.648) : arène statique, pas de stdio, mêmes règles que le userland.
build/miniz_wc.o: src/user/miniz_wc.c src/user/miniz_wc.h vendor/miniz/miniz.c vendor/miniz/miniz.h
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

build/gzip: build/gzip.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/gzip.o build/miniz_wc.o

# logrotate et journalctl utilisent le moteur gzip/miniz interne.
build/logrotate: build/logrotate.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/logrotate.o build/miniz_wc.o
build/journalctl: build/journalctl.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/journalctl.o build/miniz_wc.o

# tar -z (lot 14) reutilise le moteur gzip/miniz de /bin/gzip.
build/tar: build/tar.o build/miniz_wc.o build/bz2_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/tar.o build/miniz_wc.o build/bz2_wc.o

# Gestionnaire de paquets .wpkg (0.1.901, issue #336) : pkg lit les ZIP via
# le meme moteur miniz que /bin/unzip et /bin/zip.
build/pkg: build/pkg.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/pkg.o build/miniz_wc.o

# Archives ZIP et compression bzip2/xz (0.1.900, issue #324).
build/zip: build/zip.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/zip.o build/miniz_wc.o
build/unzip: build/unzip.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/unzip.o build/miniz_wc.o
build/bzip2: build/bzip2.o build/bz2_wc.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/bzip2.o build/bz2_wc.o build/miniz_wc.o
build/xz: build/xz.o build/miniz_wc.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/xz.o build/miniz_wc.o

USER_BINS += build/zip build/bunzip2 build/bzcat build/xz build/unxz build/xzcat
build/bunzip2: build/bzip2
	@cp build/bzip2 build/bunzip2
build/bzcat: build/bzip2
	@cp build/bzip2 build/bzcat
build/unxz: build/xz
	@cp build/xz build/unxz
build/xzcat: build/xz
	@cp build/xz build/xzcat

# libbzip2 1.0.8 (lot 17) : vendor/bzip2/ inclus par bz2_wc.c.
build/bz2_wc.o: src/user/bz2_wc.c src/user/bz2_wc.h vendor/bzip2/bzlib.h vendor/bzip2/bzlib_private.h $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

# Host test for the gzip/DEFLATE engine (/bin/gzip, /bin/gunzip, 0.1.547 ;
# moteur miniz depuis 0.1.648).
build/gzip_host_test: tests/cxx/gzip_test.c src/user/gzip_core.h src/user/miniz_wc.c src/user/miniz_wc.h vendor/miniz/miniz.c vendor/miniz/miniz.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -fno-builtin -iquote src/kernel/include -Isrc/user -o $@ tests/cxx/gzip_test.c src/user/miniz_wc.c

# Real /bin/gzip host binary (CLI interop with the system gzip, 0.1.822).
build/miniz_wc_host.o: src/user/miniz_wc.c src/user/miniz_wc.h vendor/miniz/miniz.c vendor/miniz/miniz.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -fno-builtin -iquote src/kernel/include -Isrc/user -c src/user/miniz_wc.c -o build/miniz_wc_host.o

build/gzip_host_bin: src/user/gzip.c src/user/gzip_core.h src/user/miniz_wc.c src/user/miniz_wc.h vendor/miniz/miniz.c vendor/miniz/miniz.h tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/gzipapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/gzipapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/gzip.c -o build/gzip_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -fno-builtin -iquote src/kernel/include -Isrc/user -c src/user/miniz_wc.c -o build/miniz_wc_host.o
	$(CC) -o $@ build/gzip_host.o build/miniz_wc_host.o build/gzipapp_sys.o build/gzipapp_argv.o

# Real /bin/pkg host binary (0.1.901): .wpkg install/remove/update/upgrade
# against a temporary root with WC_HOST_ROOT.
build/pkg_host_bin: src/user/pkg.c src/user/pkg_wpkg.h src/user/wcpkg_user.h src/user/wcpkg_db.h src/user/gzip_core.h src/user/miniz_wc.h build/miniz_wc_host.o tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/pkgapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/pkgapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/pkg.c -o build/pkg_host.o
	$(CC) -o $@ build/pkg_host.o build/miniz_wc_host.o build/pkgapp_sys.o build/pkgapp_argv.o

# Host test for the ustar header core (/bin/tar, 0.1.546).
# Real /bin/zip and /bin/unzip host binaries (interop with the system zip).
build/zip_host_bin: src/user/zip.c src/user/gzip_core.h src/user/miniz_wc.h build/miniz_wc_host.o tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/zipapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/zipapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/zip.c -o build/zip_host.o
	$(CC) -o $@ build/zip_host.o build/miniz_wc_host.o build/zipapp_sys.o build/zipapp_argv.o

build/unzip_host_bin: src/user/unzip.c src/user/gzip_core.h src/user/miniz_wc.h build/miniz_wc_host.o tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/unzipapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/unzipapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/unzip.c -o build/unzip_host.o
	$(CC) -o $@ build/unzip_host.o build/miniz_wc_host.o build/unzipapp_sys.o build/unzipapp_argv.o

# Real /bin/bzip2 and /bin/xz host binaries (interop with the system tools).
build/bz2_wc_host.o: src/user/bz2_wc.c src/user/bz2_wc.h vendor/bzip2/bzlib.h vendor/bzip2/bzlib_private.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -c src/user/bz2_wc.c -o build/bz2_wc_host.o

build/bzip2_host_bin: src/user/bzip2.c src/user/bz2_wc.c src/user/bz2_wc.h build/bz2_wc_host.o tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/bzip2app_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/bzip2app_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/bzip2.c -o build/bzip2_host.o
	$(CC) -o $@ build/bzip2_host.o build/bz2_wc_host.o build/bzip2app_sys.o build/bzip2app_argv.o

build/xz_host_bin: src/user/xz.c src/user/xz_core.h src/user/xz_config.h vendor/xz-embedded/xz_dec_stream.c vendor/xz-embedded/xz_dec_lzma2.c vendor/xz-embedded/xz_dec_bcj.c vendor/xz-embedded/xz_crc32.c vendor/xz-embedded/xz_crc64.c vendor/xz-embedded/xz_sha256.c tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/xzapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/xzapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/xz.c -o build/xz_host.o
	$(CC) -o $@ build/xz_host.o build/xzapp_sys.o build/xzapp_argv.o

build/tar_host_test: tests/cxx/tar_test.c src/user/tar_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Isrc/user -o $@ tests/cxx/tar_test.c

# Real /bin/tar host binary (tar.c + gzip/miniz, 0.1.665) for the -z
# round-trip script tests/host/tar_tests.sh.
build/tar_host_bin: src/user/tar.c src/user/tar_core.h src/user/gzip_core.h src/user/xz_core.h src/user/xz_config.h src/user/bz2_wc.c src/user/bz2_wc.h src/user/uregex.h src/user/locale_utf8.h src/user/miniz_wc.c src/user/miniz_wc.h vendor/miniz/miniz.c vendor/miniz/miniz.h vendor/xz-embedded/xz_dec_stream.c vendor/xz-embedded/xz_dec_lzma2.c vendor/xz-embedded/xz_dec_bcj.c vendor/xz-embedded/xz_crc32.c vendor/xz-embedded/xz_crc64.c vendor/xz-embedded/xz_sha256.c vendor/bzip2/bzlib.c vendor/bzip2/compress.c vendor/bzip2/decompress.c vendor/bzip2/blocksort.c vendor/bzip2/huffman.c vendor/bzip2/randtable.c vendor/bzip2/crctable.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/tar.c -o build/tar_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -fno-builtin -iquote src/kernel/include -Isrc/user -c src/user/miniz_wc.c -o build/miniz_wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -c src/user/bz2_wc.c -o build/bz2_wc_host.o
	$(CC) -o $@ build/tar_host.o build/miniz_wc_host.o build/bz2_wc_host.o build/wc_host.o build/sh_host_main.o

# Host binaries for cp/mv/install (0.1.699): timestamp restoration tests
# in tests/host/utimes_tests.sh.
build/cp_host_bin: src/user/cp.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/cp_host_wc.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/cp_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/cp.c -o build/cp_host.o
	$(CC) -o $@ build/cp_host.o build/cp_host_wc.o build/cp_host_main.o

build/mv_host_bin: src/user/mv.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/mv_host_wc.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/mv_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/mv.c -o build/mv_host.o
	$(CC) -o $@ build/mv_host.o build/mv_host_wc.o build/mv_host_main.o

build/install_host_bin: src/user/install.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/install_host_wc.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/install_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/install.c -o build/install_host.o
	$(CC) -o $@ build/install_host.o build/install_host_wc.o build/install_host_main.o

build/cu_host_test: tests/cxx/cu_test.c src/user/cu_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/cu_test.c

# Host test for the .wcpkg package format core (0.1.634).
build/wcpkg_host_test: tests/cxx/wcpkg_test.c src/user/wcpkg_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/wcpkg_test.c

build/users_host_test: tests/cxx/users_test.c src/kernel/include/perm.h src/user/passwd_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -iquote src/kernel/include -o $@ tests/cxx/users_test.c

# Host tests for /bin/sh (0.1.594): pure helpers and the full shell under a
# POSIX syscall shim (tests/host/wc_host.c) with scripted cases.
build/sh_core_test: tests/cxx/sh_core_test.c src/user/sh_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/sh_core_test.c

build/htmlui_test: tests/cxx/htmlui_test.cpp src/kernel/ui/desktop/htmlui.cpp src/kernel/include/htmlui.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -iquote src/kernel/include -o $@ tests/cxx/htmlui_test.cpp src/kernel/ui/desktop/htmlui.cpp

build/md2html_test: tests/cxx/md2html_test.cpp src/user/cxx/md_core.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -iquote src/user/cxx -o $@ tests/cxx/md2html_test.cpp

build/cxx_stl_test: tests/cxx/cxx_stl_test.cpp src/user/cxx/stl.hpp src/user/cxx/exception.hpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -iquote src/user/cxx -o $@ tests/cxx/cxx_stl_test.cpp

build/top_test: tests/cxx/top_test.c src/user/top_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/user -o $@ tests/cxx/top_test.c

# Host test for utimensat/futimens timestamp and permission rules (0.1.697).
build/utime_host_test: tests/cxx/utime_test.c src/kernel/include/utime_core.h src/kernel/include/perm.h src/kernel/include/wcabi.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -iquote src/kernel/include -o $@ tests/cxx/utime_test.c

build/sh_host: tests/host/wc_host.c tests/host/sh_host.c src/user/sh.c src/user/wcuser.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/sh.c -o build/sh_host_sh.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -o $@ build/sh_host_sh.o build/wc_host.o build/sh_host_main.o

# Host tests for sed/grep/awk (0.1.595): same binaries compiled with -DWC_HOST
# against tests/host/wc_host.c and driven by tests/host/text_tests.sh.
build/sed_host_bin: src/user/sed.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/sed.c -o build/sed_host.o
	$(CC) -o $@ build/sed_host.o build/wc_host.o build/sh_host_main.o

build/grep_host_bin: src/user/grep.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/grep.c -o build/grep_host.o
	$(CC) -o $@ build/grep_host.o build/wc_host.o build/sh_host_main.o

build/awk_host_bin: src/user/awk.c src/user/awk_core.h tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/awk.c -o build/awk_host_bin.o
	$(CC) -o $@ build/awk_host_bin.o build/wc_host.o build/sh_host_main.o

build/cu_host_bin: src/user/cu.c tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/argv_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/cu.c -o build/cu_host.o
	$(CC) -o $@ build/cu_host.o build/wc_host.o build/argv_host.o

# wc applet host binary (0.1.822): distinct object names so it does not
# collide with the tests/host/wc_host.c syscall shim object.
build/wc_host_bin: src/user/wc.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wcapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/wcapp_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/wc.c -o build/wcapp.o
	$(CC) -o $@ build/wcapp.o build/wcapp_sys.o build/wcapp_main.o

# pgrep/pkill dispatch on argv[0], so they keep the real path (argv_host).
build/pgrep_host_bin: src/user/pgrep.c tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/argv_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/pgrep.c -o build/pgrep_host.o
	$(CC) -o $@ build/pgrep_host.o build/wc_host.o build/argv_host.o

build/pkill_host_bin: build/pgrep_host_bin
	@cp build/pgrep_host_bin build/pkill_host_bin

# Real /bin/service and /bin/chkconfig host binaries (0.1.902): SysV service
# status/table and chkconfig link/state logic against a temporary root.
build/service_host_bin: src/user/service.c src/user/proc_view.h tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/serviceapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/serviceapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/service.c -o build/service_host.o
	$(CC) -o $@ build/service_host.o build/serviceapp_sys.o build/serviceapp_argv.o

build/chkconfig_host_bin: src/user/chkconfig.c tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/chkconfigapp_sys.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/chkconfigapp_argv.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/chkconfig.c -o build/chkconfig_host.o
	$(CC) -o $@ build/chkconfig_host.o build/chkconfigapp_sys.o build/chkconfigapp_argv.o

# Generic host binary rule for coreutils tests (0.1.596+).
build/%_host_bin: src/user/%.c tests/host/wc_host.c tests/host/sh_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/sh_host.c -o build/sh_host_main.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c $< -o build/$*_host.o
	$(CC) -o $@ build/$*_host.o build/wc_host.o build/sh_host_main.o

# Host unit test for block-backed tmpfs (0.1.721): compiles the real kernel
# tmpfs.c with mount/rtc stubs.
build/tmpfs_test: tests/cxx/tmpfs_test.c src/kernel/fs/tmpfs.c src/kernel/include/tmpfs.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/kernel/lib -o $@ tests/cxx/tmpfs_test.c src/kernel/fs/tmpfs.c

# Host unit test for the TCP state machine (0.1.848): compiles the real
# src/kernel/net/tcp.c with timer/NIC stubs.
build/tcp_test: tests/cxx/tcp_test.c src/kernel/net/tcp.c src/kernel/include/tcp.h $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/kernel/lib -o $@ tests/cxx/tcp_test.c src/kernel/net/tcp.c

build/tcp_loopback_test: tests/cxx/tcp_loopback_test.c src/kernel/net/tcp.c src/kernel/include/tcp.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/kernel/lib -o $@ tests/cxx/tcp_loopback_test.c src/kernel/net/tcp.c

build/devices_test: tests/cxx/devices_test.c src/kernel/include/part.h src/user/vfat_core.h src/user/dfdu_core.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Isrc/user -Isrc/kernel/include -o $@ tests/cxx/devices_test.c

build/part_test: tests/cxx/part_test.c src/kernel/include/part.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Isrc/kernel/include -o $@ tests/cxx/part_test.c

build/pax_core_test: tests/cxx/pax_core_test.c src/kernel/include/wc_pax.h
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Isrc/kernel/include -o $@ tests/cxx/pax_core_test.c

# Host test AF_UNIX kernel sockets (0.1.908): socket.c with minimal stubs.
build/unix_socket_host_test: tests/host/unix_socket_host_test.c src/kernel/net/socket.c src/kernel/include/socket.h src/kernel/include/vfs.h src/kernel/include/wcabi.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -I src/kernel/include -c src/kernel/net/socket.c -o build/unix_socket_kernel_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -I src/kernel/include -o $@ tests/host/unix_socket_host_test.c build/unix_socket_kernel_host.o


# Host userland AF_UNIX tests (0.1.908): unixsocktest, syslogd, logger against
# wc_host.c with real POSIX AF_UNIX sockets.
build/unixsocktest_host_bin build/syslogd_host_bin build/logger_host_bin: tests/host/wc_host.c tests/host/argv_host.c src/kernel/include/wcabi.h src/user/wcuser.h build/unix_host_sys.o build/unix_host_argv.o
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/unixsocktest.c -o build/unixsocktest_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/syslogd.c -o build/syslogd_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/logger.c -o build/logger_host.o
	$(CC) -o build/unixsocktest_host_bin build/unixsocktest_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/syslogd_host_bin build/syslogd_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/logger_host_bin build/logger_host.o build/unix_host_sys.o build/unix_host_argv.o

build/unix_host_sys.o: tests/host/wc_host.c tests/host/argv_host.c src/kernel/include/wcabi.h src/user/wcuser.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o $@

build/unix_host_argv.o: tests/host/argv_host.c
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o $@

test-unixsock-host: build/unix_socket_host_test build/unixsocktest_host_bin build/syslogd_host_bin build/logger_host_bin
	./build/unix_socket_host_test
	sh tests/host/unix_socket_user_host_test.sh

# Host userland network server tests (0.1.909): inetd, httpd, telnetd, ss,
# netstat and nettest against wc_host.c with real POSIX AF_INET sockets.
NET_HOST_BINS := build/httpd_host_bin build/telnetd_host_bin build/inetd_host_bin build/ss_host_bin build/netstat_host_bin build/login_host_bin build/nettest_host_bin
build/httpd_host_bin build/telnetd_host_bin build/inetd_host_bin build/ss_host_bin build/netstat_host_bin build/login_host_bin build/nettest_host_bin: tests/host/wc_host.c tests/host/argv_host.c tests/host/sh_host.c src/kernel/include/wcabi.h src/user/wcuser.h build/unix_host_sys.o build/unix_host_argv.o build/sh_host_main.o
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/httpd.c -o build/httpd_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/telnetd.c -o build/telnetd_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/inetd.c -o build/inetd_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/ss.c -o build/ss_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/netstat.c -o build/netstat_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/login.c -o build/login_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/nettest.c -o build/nettest_host.o
	$(CC) -o build/httpd_host_bin build/httpd_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/telnetd_host_bin build/telnetd_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/inetd_host_bin build/inetd_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/ss_host_bin build/ss_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/netstat_host_bin build/netstat_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/login_host_bin build/login_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/nettest_host_bin build/nettest_host.o build/unix_host_sys.o build/unix_host_argv.o

build/sh_host_main.o: tests/host/sh_host.c
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c $< -o $@

test-netserver-host: build/unix_socket_host_test build/tcp_loopback_test build/httpd_host_bin build/telnetd_host_bin build/inetd_host_bin build/ss_host_bin build/netstat_host_bin build/login_host_bin build/nettest_host_bin build/sh_host
	./build/unix_socket_host_test
	./build/tcp_loopback_test
	python3 tests/host/net_server_host_test.py

# Host FTP tests (0.1.911): ftpd + client ftp against wc_host.c and real
# POSIX loopback sockets, plus independent Python ftplib checks.
build/ftpd_host_bin build/ftp_host_bin: tests/host/wc_host.c tests/host/argv_host.c src/kernel/include/wcabi.h src/user/wcuser.h src/user/ftpd.c src/user/ftp.c build/unix_host_sys.o build/unix_host_argv.o
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/ftpd.c -o build/ftpd_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/ftp.c -o build/ftp_host.o
	$(CC) -o build/ftpd_host_bin build/ftpd_host.o build/unix_host_sys.o build/unix_host_argv.o
	$(CC) -o build/ftp_host_bin build/ftp_host.o build/unix_host_sys.o build/unix_host_argv.o

test-sh-line: build/sh_host build/rm_host_bin build/trash_host_bin
	python3 tests/host/sh_line_test.py build/sh_host
	python3 tests/host/unixsh4_test.py build/sh_host
	python3 tests/host/unixjobs_test.py build/sh_host
	python3 tests/host/unixtrash_test.py build/rm_host_bin build/trash_host_bin

# Host replay of the guest unixtrash scenario (0.1.926), no QEMU.
test-unixtrash: build/rm_host_bin build/trash_host_bin
	python3 tests/host/unixtrash_test.py build/rm_host_bin build/trash_host_bin

# Host replay of the guest unixedit keystroke scenario (0.1.923), no QEMU.
test-unixedit: build/edit_host_bin
	python3 tests/host/unixedit_test.py build/edit_host_bin

test-unixsh4: build/sh_host
	python3 tests/host/unixsh4_test.py build/sh_host

test-unixjobs: build/sh_host
	python3 tests/host/unixjobs_test.py build/sh_host

test-ftp-host: build/unix_socket_host_test build/tcp_loopback_test build/ftpd_host_bin build/ftp_host_bin build/ss_host_bin build/netstat_host_bin build/nettest_host_bin build/sh_host
	./build/unix_socket_host_test
	./build/tcp_loopback_test
	python3 tests/host/ftp_host_test.py

# Host test noyau mmap (0.1.909): mmap.c avec stubs PMM/pagination/VFS.
build/mmap_kernel_host.o: src/kernel/mm/mmap.c src/kernel/include/mmap.h src/kernel/include/proc.h src/kernel/include/paging.h src/kernel/include/pmm.h src/kernel/include/vfs.h src/kernel/include/wcabi.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -I src/kernel/include -I vendor -c src/kernel/mm/mmap.c -o $@

build/mmap_host_test: tests/host/mmap_kernel_host_test.c build/mmap_kernel_host.o
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -I src/kernel/include -I vendor -o $@ tests/host/mmap_kernel_host_test.c build/mmap_kernel_host.o

test-mmap-host: build/mmap_host_test
	./build/mmap_host_test

test-cxx: check-captures build/devices_test build/part_test build/mmap_host_test build/cat_host_bin build/mknod_host_bin build/pax_core_test build/make_host_test build/htmlui_test build/md2html_test build/cxx_stl_test build/expr_host_test build/explorer_nat_test build/explorer_filter_test build/explorer_detail_test build/notewin_layout_test build/browser_layout_test build/taskmgr_model_test build/wincraft_logic_test build/wincraft_survival_test build/awk_host_test build/tar_host_test build/tar_host_bin build/ln_host_bin build/stat_host_bin build/readlink_host_bin build/chown_host_bin build/cp_host_bin build/mv_host_bin build/install_host_bin build/cron_host_test build/dfdu_host_test build/locale_host_test build/wincraft_biomes_test build/wincraft_caves_test build/cu_host_test build/users_host_test build/sh_core_test build/top_test build/utime_host_test build/sh_host build/sed_host_bin build/grep_host_bin build/awk_host_bin build/less_host_bin build/vi_host_bin build/nano_host_bin build/edit_host_bin build/rm_host_bin build/trash_host_bin build/ls_host_bin build/sort_host_bin build/head_host_bin build/tail_host_bin build/chmod_host_bin build/find_host_bin build/cu_host_bin build/tb_host build/env_host_bin build/wcpkg_host_test build/win32_seh_host_test build/tmpfs_test build/tcp_test build/gzip_host_bin build/zip_host_bin build/unzip_host_bin build/bzip2_host_bin build/xz_host_bin build/wc_host_bin build/tee_host_bin build/du_host_bin build/df_host_bin build/id_host_bin build/whoami_host_bin build/uname_host_bin build/sleep_host_bin build/ps_host_bin build/dmesg_host_bin build/which_host_bin build/pstree_host_bin build/pgrep_host_bin build/pkill_host_bin build/renice_host_bin build/pkg_host_bin build/service_host_bin build/chkconfig_host_bin
	./build/pax_core_test
	./build/mmap_host_test
	./build/devices_test
	./build/part_test
	./build/htmlui_test
	./build/md2html_test
	./build/cxx_stl_test
	./build/expr_host_test
	./build/explorer_nat_test
	./build/explorer_filter_test
	./build/explorer_detail_test
	./build/notewin_layout_test
	./build/browser_layout_test
	./build/taskmgr_model_test
	./build/wincraft_logic_test
	./build/wincraft_survival_test
	./build/awk_host_test
	./build/tar_host_test
	./build/make_host_test
	./build/cron_host_test
	./build/dfdu_host_test
	./build/locale_host_test
	./build/wincraft_biomes_test
	./build/wincraft_caves_test
	./build/cu_host_test
	./build/users_host_test
	./build/wcpkg_host_test
	sh tests/host/pkg_host_tests.sh build
	sh tests/host/services_host_tests.sh build
	./build/win32_seh_host_test
	./build/tmpfs_test
	./build/tcp_test
	./build/sh_core_test
	./build/top_test
	./build/utime_host_test
	sh tests/host/sh_tests.sh build/sh_host
	python3 tests/host/sh_line_test.py build/sh_host
	python3 tests/host/unixsh4_test.py build/sh_host
	python3 tests/host/unixjobs_test.py build/sh_host
	python3 tests/host/unixedit_test.py build/edit_host_bin
	python3 tests/host/unixtrash_test.py build/rm_host_bin build/trash_host_bin
	sh tests/host/text_tests.sh build
	sh tests/host/coreutils_tests.sh build
	sh tests/host/gzip_host_tests.sh build
	sh tests/host/compress_host_tests.sh build
	sh tests/host/toybox_tests.sh build
	sh tests/host/tar_tests.sh build
	sh tests/host/utimes_tests.sh build

# Verify the Python scripts in the built ISO: boot headless, run /bin/sh -
# c "/bin/mpy ..." (the kernel boot self-test does this) and check the script
# output markers.
test-python: windclone.iso tools/tests/test-python.py
	python3 tools/tests/test-python.py windclone.iso

build/wc_text_test: src/kernel/rust/wc_text.rs src/kernel/rust/wc_css.rs src/kernel/rust/wc_json.rs src/kernel/rust/wc_clock.rs src/kernel/rust/wc_keys.rs src/kernel/rust/wc_sched.rs src/kernel/rust/wc_update.rs src/kernel/rust/wc_slice.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_clock_test: src/kernel/rust/wc_clock.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_keys_test: src/kernel/rust/wc_keys.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_sched_test: src/kernel/rust/wc_sched.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_update_test: src/kernel/rust/wc_update.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_json_test: src/kernel/rust/wc_json.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_css_test: src/kernel/rust/wc_css.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

build/wc_slice_test: src/kernel/rust/wc_slice.rs
	@mkdir -p build
	$(RUSTC) --edition=2021 --test -O -o $@ $<

test-rust: build/wc_text_test build/wc_clock_test build/wc_keys_test build/wc_sched_test build/wc_update_test build/wc_json_test build/wc_css_test build/wc_slice_test
	./build/wc_text_test
	./build/wc_clock_test
	./build/wc_keys_test
	./build/wc_sched_test
	./build/wc_update_test
	./build/wc_json_test
	./build/wc_css_test
	./build/wc_slice_test

# hog is the memory-limit test: it links above the user stack so its 13 MiB
# BSS reaches the loader's per-process page cap rather than the stack fence.
build/browser_layout.o: src/browser/layout/browser_layout_c.cpp src/browser/layout/browser_layout.hpp src/browser/layout/browser_layout.h $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fno-exceptions -fno-asynchronous-unwind-tables -c $< -o $@

build/browser_gfx_layout.o: src/browser/layout/browser_layout.cpp src/browser/layout/browser_layout.hpp src/browser/layout/browser_layout.h $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fno-exceptions -fno-asynchronous-unwind-tables -c $< -o $@

build/browser_gfx_layout_calc.o: src/browser/layout/browser_layout_calc.cpp src/browser/layout/browser_layout.hpp src/browser/layout/browser_layout.h $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fno-exceptions -fno-asynchronous-unwind-tables -c $< -o $@

build/browser_gfx_layout_grid.o: src/browser/layout/browser_layout_grid.cpp src/browser/layout/browser_layout.hpp src/browser/layout/browser_layout.h $(USER_HDRS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fno-exceptions -fno-asynchronous-unwind-tables -c $< -o $@

build/browser.o: UCFLAGS := $(filter-out -O2,$(UCFLAGS)) -Os -Ivendor/libcss/include -Ivendor/libwapcaplet/include -Ivendor/libparserutils/include -Ivendor/libcss/shim
build/browser.o: src/browser/render/browser_gfx.c src/browser/render/browser_gfx_ui.c src/browser/render/browser_icons.h src/browser/render/browser_sites.c src/browser/render/gfxfont.c src/browser/render/gfxfont.h src/browser/layout/browser_layout.h src/browser/css/browser_libcss_select.inc src/browser/css/browser_libcss_style.inc src/browser/css/libcss_port.h src/browser/css/gumbo_port.h src/browser/js/browser_js.h
build/gfxfont.o: src/browser/render/gfxfont.c src/browser/render/gfxfont.h
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

GUMBO_SRC := $(wildcard vendor/gumbo/*.c)
GUMBO_OBJ := $(patsubst vendor/gumbo/%.c,build/gumbo_%.o,$(GUMBO_SRC)) build/gumbo_port.o
GUMBO_CFLAGS := -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie \
                -mno-red-zone -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
                -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
                -Ivendor/gumbo/shim -Ivendor/gumbo -Isrc/kernel/include -Isrc/user -Isrc
build/gumbo_%.o: vendor/gumbo/%.c
	@mkdir -p build
	$(CC) $(GUMBO_CFLAGS) -c $< -o $@
build/gumbo_port.o: src/browser/css/gumbo_port.c src/browser/css/gumbo_port.h
	@mkdir -p build
	$(CC) $(GUMBO_CFLAGS) -c $< -o $@
# NetSurf libcss + libparserutils + libwapcaplet (v0.1.641, MIT).
LCM_SRC := $(filter-out vendor/libcss/src/parse/properties/css_property_parser_gen.c,$(shell find vendor/libwapcaplet/src vendor/libparserutils/src vendor/libcss/src -name '*.c'))
LCM_OBJ := $(patsubst vendor/%.c,build/lcm_%.o,$(LCM_SRC))
LCM_CFLAGS := -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie \
              -mno-red-zone -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
              -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
              -D_BSD_SOURCE -D_DEFAULT_SOURCE -DWITHOUT_ICONV_FILTER -D_ALIGNED= \
              -Ivendor/libcss/shim -Ivendor/libwapcaplet/include -Ivendor/libparserutils/include \
              -Ivendor/libcss/include -Ivendor/libcss/src -Ivendor/libparserutils/src \
              -Isrc/kernel/include -Isrc/user -Isrc -MMD -MP
build/lcm_%.o: vendor/%.c
	@mkdir -p $(dir $@)
	$(CC) $(LCM_CFLAGS) -c $< -o $@
# dav1d 1.5.0 (BSD-2-Clause, VideoLAN) for AVIF still images: pure C, 8-bit,
# no asm, no logging. avif_decode.c holds the AVIF container parser, the
# YUV->RGB conversion and the mmap-backed bump allocator dav1d uses.
DAV1D_SRC := cdf.c cpu.c ctx.c data.c decode.c dequant_tables.c getbits.c intra_edge.c itx_1d.c lf_mask.c lib.c log.c mem.c msac.c obu.c pal.c picture.c qm.c ref.c refmvs.c scan.c tables.c thread_task.c warpmv.c wedge.c
DAV1D_TMPL := cdef_apply_tmpl.c cdef_tmpl.c fg_apply_tmpl.c filmgrain_tmpl.c ipred_prepare_tmpl.c ipred_tmpl.c itx_tmpl.c lf_apply_tmpl.c loopfilter_tmpl.c looprestoration_tmpl.c lr_apply_tmpl.c mc_tmpl.c recon_tmpl.c
DAV1D_OBJ := $(patsubst %.c,build/dav1d/%.o,$(DAV1D_SRC)) $(patsubst %.c,build/dav1d/%.o,$(DAV1D_TMPL)) build/dav1d/avif_decode.o
DAV1D_CFLAGS := -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie \
                -mno-red-zone -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float \
                -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
                -DNDEBUG -U_FORTIFY_SOURCE \
                -Dmalloc=wc_dav_malloc -Dfree=wc_dav_free -Dcalloc=wc_dav_calloc \
                -Drealloc=wc_dav_realloc -Daligned_alloc=wc_dav_aligned_alloc -Dabort=wc_dav_abort \
                -Ivendor/dav1d/shim -Ivendor/dav1d -Ivendor/dav1d/include \
                -Isrc/kernel/include -Isrc/user -Isrc
$(patsubst %.c,build/dav1d/%.o,$(filter-out $(DAV1D_TMPL),$(DAV1D_SRC))): build/dav1d/%.o: vendor/dav1d/src/%.c
	@mkdir -p build/dav1d
	$(CC) $(DAV1D_CFLAGS) -c $< -o $@
$(patsubst %.c,build/dav1d/%.o,$(DAV1D_TMPL)): build/dav1d/%.o: vendor/dav1d/src/%.c
	@mkdir -p build/dav1d
	$(CC) $(DAV1D_CFLAGS) -DBITDEPTH=8 -c $< -o $@
build/dav1d/avif_decode.o: src/browser/avif/avif_decode.c src/user/avif.h
	@mkdir -p build/dav1d
	$(CC) $(DAV1D_CFLAGS) -c $< -o $@
build/libcss_port.o: src/browser/css/libcss_port.c src/browser/css/libcss_port.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie -mno-red-zone -mno-sse -mno-sse2 -mno-avx -mno-mmx -mno-80387 -msoft-float -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin -Ivendor/libcss/shim -Ivendor/libwapcaplet/include -Ivendor/libparserutils/include -Ivendor/libcss/include -Ivendor/libcss/src -Ivendor/libparserutils/src -Isrc/kernel/include -Isrc/user -Isrc -MMD -MP -c $< -o $@
LCM_USER_OBJ := build/libcss_port.o $(LCM_OBJ)
BROWSER_EXTRA_OBJ := $(DAV1D_OBJ)
build/browser: build/browser.o build/browser_js.o build/duktape.o build/duk_port.o build/duk_asm.o build/gfxfont.o build/browser_layout.o build/browser_gfx_layout.o build/browser_gfx_layout_calc.o build/browser_gfx_layout_grid.o $(GUMBO_OBJ) $(LCM_USER_OBJ) $(BROWSER_EXTRA_OBJ) linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ build/browser.o build/browser_js.o build/duktape.o build/duk_port.o build/duk_asm.o build/gfxfont.o build/browser_layout.o build/browser_gfx_layout.o build/browser_gfx_layout_calc.o build/browser_gfx_layout_grid.o $(GUMBO_OBJ) $(LCM_USER_OBJ) $(BROWSER_EXTRA_OBJ)

# vidplay_embed.c is included by these three programs, not compiled alone.
build/browser.o build/vidplay.o build/vptest.o: src/user/vidplay_embed.c src/user/vidplay_stream.h

build/hog: build/hog.o linkers/hog.ld
	$(CC) -T linkers/hog.ld -nostdlib -static -no-pie \
	    -z max-page-size=0x1000 -z noexecstack \
	    -Wl,--build-id=none -Wl,-s -o $@ $<

# Without this make treats build/<name>.o as a throwaway intermediate and
# deletes it after linking, so every build recompiles every program and
# nothing is left for `objdump -d` to look at.
.PRECIOUS: build/%.o

# /bin/gunzip is the gzip binary: argv[0] selects decompression by default.
build/gunzip: build/gzip
	@cp build/gzip build/gunzip

USER_BINS += build/zcat
build/zcat: build/gzip
	@cp build/gzip build/zcat

# Extra coreutils (0.1.575): one multi-call binary installed under 23 names;
# argv[0] selects the tool. The copies are real files so mkinitrd packs them.
CU_MULTI := true false yes basename dirname realpath mktemp seq printf test [ \
            uniq cut tr paste comm join split csplit dd od diff timeout file xargs \
            md5sum sha256sum sha1sum sha512sum cal nohup nice mkfifo \
            pwd tty nproc hostname chgrp sync killall
CU_BINS := $(addprefix build/,$(CU_MULTI))
USER_BINS += $(CU_BINS)

build/cu: build/cu.o linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ $<

$(CU_BINS): build/cu
	@cp build/cu $@

# /bin/pkill is the pgrep binary with argv[0] selecting signal mode.
build/pkill: build/pgrep
	@cp build/pgrep build/pkill

# Extra Unix tools adapted from toybox 0.8.12 (0BSD, 0.1.614): one multi-call
# binary /bin/tb installed under each applet name, like /bin/cu.  Sources in
# src/user/toy/ are freestanding ports (wcabi syscalls, no libc/malloc).
TB_MULTI := xxd readelf patch base64 base32 rev tac nl fold fmt strings cmp \
            expand factor shuf free uptime printenv unlink clear usleep \
            hexdump hd unexpand uuencode uudecode dos2unix unix2dos cksum crc32 \
            truncate tsort pidof
TB_BINS := $(addprefix build/,$(TB_MULTI))
TB_SRC := src/user/toy/tb_main.c src/user/toy/tb_misc.c src/user/toy/tb_text.c \
          src/user/toy/tb_base.c src/user/toy/tb_xxd.c src/user/toy/tb_readelf.c \
          src/user/toy/tb_patch.c src/user/toy/tb_more.c \
          src/user/toy/tb_extra.c
TB_OBJS := build/tb_main.o build/tb_misc.o build/tb_text.o build/tb_base.o \
           build/tb_xxd.o build/tb_readelf.o build/tb_patch.o build/tb_more.o \
           build/tb_extra.o
USER_BINS += $(TB_BINS)

build/tb_%.o: src/user/toy/tb_%.c src/user/toy/toy_compat.h $(USER_HDRS)
	@mkdir -p build
	$(CC) $(UCFLAGS) -c $< -o $@

build/tb: $(TB_OBJS) linkers/user.ld
	$(CC) $(ULDFLAGS) -o $@ $(TB_OBJS)

$(TB_BINS): build/tb
	@cp build/tb $@

# Host build of the toybox-derived /bin/tb multi-call binary (0.1.614).  The
# applet symlinks point at build/tb_host so argv[0] selects the tool.
build/tb_host: $(TB_SRC) src/user/toy/toy_compat.h tests/host/wc_host.c tests/host/argv_host.c $(USER_HDRS)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/wc_host.c -o build/toy_wc_host.o
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc/kernel/include -Isrc/user -Isrc -c tests/host/argv_host.c -o build/toy_argv_host.o
	@set -e; for f in main misc text base xxd readelf patch more extra; do \
	    $(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -DWC_HOST -D_start=wc_sh_start -Isrc/kernel/include -Isrc/user -Isrc -c src/user/toy/tb_$$f.c -o build/toy_tb_$$f.o; \
	done
	$(CC) -o $@ build/toy_tb_main.o build/toy_tb_misc.o build/toy_tb_text.o build/toy_tb_base.o build/toy_tb_xxd.o build/toy_tb_readelf.o build/toy_tb_patch.o build/toy_tb_more.o build/toy_tb_extra.o build/toy_wc_host.o build/toy_argv_host.o

user: $(USER_BINS)

# ---- minimal Win32 runtime (WIN32.DLL) + PE examples (v0.1.508) ------
# The runtime is a real PE32+ DLL assembled from stubs generated off
# src/kernel/include/win32_api.h; the two example .exe files are freestanding C
# compiled with mingw-w64 against import libraries generated from the same
# table. Neither uses the Windows C runtime.
MINGW_CC      ?= x86_64-w64-mingw32-gcc
MINGW_LD      ?= x86_64-w64-mingw32-ld
MINGW_DLLTOOL ?= x86_64-w64-mingw32-dlltool
MINGW_RC      ?= x86_64-w64-mingw32-windres
MINGWFLAGS    := -ffreestanding -fno-stack-protector -O2 -mno-red-zone -Wall
WIN32_DLL     := build/win32.dll
PE_APPS       := build/apps/HelloConsole.exe build/apps/HelloWindow.exe \
                 build/apps/HelloDynamic.exe build/apps/HelloDll.dll \
                 build/apps/HelloThreads.exe build/apps/HelloDelay.exe \
                 build/apps/HelloProtect.exe build/apps/HelloNX.exe \
                 build/apps/HelloWin32.exe build/apps/HelloSeh.exe \
                 build/apps/HelloSehCrash.exe build/apps/HelloUnwind.exe \
                 build/apps/HelloPropagate.exe build/apps/HelloInput.exe \
                 build/apps/HelloPad.exe build/apps/DoomWad.exe \
                 build/apps/Tetris.exe build/apps/Solitaire.exe \
                 build/apps/HelloCompat.exe build/apps/HelloResource.exe \
                 build/apps/HelloFwd.dll build/apps/HelloFwd.exe \
                 build/apps/Setup.exe \
                 build/apps/Lot10Child.exe build/apps/Lot10Parent.exe \
                 build/apps/Lot10DllProbe.exe build/apps/Lot10MapProbe.exe \
                 build/apps/Lot10Side.dll \
                 build/apps/Lot10GrowMap.exe build/apps/Lot10FaultMap.exe \
                 build/apps/Lot10SyncProbe.exe build/apps/Lot10SyncChild.exe \
                 build/apps/Lot11Threads.exe build/apps/Lot11SharedReader.exe \
                 build/apps/HelloModules.exe build/apps/HelloModA.dll \
                 build/apps/HelloModB.dll build/apps/HelloModSeh.dll

build/win32_abi.stamp: tools/assets/make-win32-dll.py src/kernel/include/win32_api.h
	@mkdir -p build
	python3 tools/assets/make-win32-dll.py
	@touch $@

-include build/win32_import_libs.mk

build/win32.def build/win32_stubs.S build/kernel32.def build/user32.def build/gdi32.def build/winmm.def build/dinput8.def build/win32_import_libs.mk: build/win32_abi.stamp

build/win32_stubs.o: build/win32_stubs.S build/win32_abi.stamp
	$(MINGW_CC) -c $< -o $@

build/win32_exp.o: build/win32.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/win32.def -e build/win32_exp.o

build/libwin32.a: build/win32.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/win32.def -l build/libwin32.a

$(WIN32_DLL): build/win32_stubs.o build/win32_exp.o
	$(MINGW_LD) --dll -e 0 --image-base 0x50000000 --subsystem windows -o $@ build/win32_stubs.o build/win32_exp.o

build/libkernel32.a: build/kernel32.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/kernel32.def -l $@

build/libuser32.a: build/user32.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/user32.def -l $@

build/libgdi32.a: build/gdi32.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/gdi32.def -l $@

build/libwinmm.a: build/winmm.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/winmm.def -l $@

build/libdinput8.a: build/dinput8.def build/win32_abi.stamp
	$(MINGW_DLLTOOL) -d build/dinput8.def -l $@

# Import libraries for every DLL in win32_api.h (lot GUI 0.1.782).
-include build/win32_import_libs.mk

build/apps/HelloConsole.exe: tests/pe/hello_console.c tests/pe/hello_console_tls.S build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_console_tls.S -o build/pe/hello_console_tls.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_console.c -o build/pe/hello_console.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_console.o build/pe/hello_console_tls.o build/libkernel32.a

build/apps/HelloWindow.exe: tests/pe/hello_window.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_window.c -o build/pe/hello_window.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_window.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# Dynamic DLL example (v0.1.553): a real PE32+ DLL loaded at run time by
# HelloDynamic.exe through LoadLibraryA/GetProcAddress. Its preferred image
# base (0x180000000) is outside the user window, so the loader must relocate
# it to its dynamic slot at 0x51000000.
build/apps/HelloDll.dll: tests/pe/hello_dll.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_dll.c -o build/pe/hello_dll.o
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/hello_dll.o build/libkernel32.a

build/apps/HelloDynamic.exe: tests/pe/hello_dynamic.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_dynamic.c -o build/pe/hello_dynamic.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_dynamic.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# Thread example (v0.1.554): CreateThread/ExitThread/WaitForSingleObject,
# real Sleep and a CRITICAL_SECTION; the spinner proves timer preemption.
build/apps/HelloThreads.exe: tests/pe/hello_threads.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_threads.c -o build/pe/hello_threads.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_threads.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# Delay-load example (v0.1.591): GNU ld has no data directory 13, so the
# reserved .diat/.delay sections are patched by make-pe-delay.py.
build/apps/HelloDelay.exe: tests/pe/hello_delay.c build/libkernel32.a tools/assets/make-pe-delay.py
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_delay.c -o build/pe/hello_delay.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_delay.o build/libkernel32.a
	python3 tools/assets/make-pe-delay.py $@

# Section protection probes (v0.1.591): HelloProtect writes .text (fault),
# HelloNX executes .data (NX fault); both prove the PTE flags in real QEMU.
build/apps/HelloProtect.exe: tests/pe/hello_protect.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_protect.c -o build/pe/hello_protect.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_protect.o build/libkernel32.a

build/apps/HelloNX.exe: tests/pe/hello_protect.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -DPROBE_EXEC -c tests/pe/hello_protect.c -o build/pe/hello_nx.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_nx.o build/libkernel32.a

# Jeux/compat .exe example (v0.1.764): qsort/bsearch, _stat64, environment,
# CreatePipe, _popen, shared memory sections, GDI drawing in a DIB section.
build/apps/HelloCompat.exe: tests/pe/hello_compat.c build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwin32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_compat.c -o build/pe/hello_compat.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_compat.o build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwin32.a

build/apps/HelloWin32.exe: tests/pe/hello_win32.c build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwinmm.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_win32.c -o build/pe/hello_win32.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_win32.o build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwinmm.a

# Basic SEH example (v0.1.692): HelloSeh.exe runs the vectored handler,
# the __try/__except scope table (hello_seh.S) and the unhandled filter;
# HelloSehCrash.exe declines an exception and must end cleanly.
build/apps/HelloSeh.exe: tests/pe/hello_seh.c tests/pe/hello_seh.S build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_seh.S -o build/pe/hello_seh_asm.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_seh.c -o build/pe/hello_seh.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_seh.o build/pe/hello_seh_asm.o build/libkernel32.a build/libuser32.a build/libgdi32.a

build/apps/HelloSehCrash.exe: tests/pe/hello_seh.c tests/pe/hello_seh.S build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -DSEH_CRASH -c tests/pe/hello_seh.S -o build/pe/hello_seh_crash_asm.o
	$(MINGW_CC) $(MINGWFLAGS) -DSEH_CRASH -c tests/pe/hello_seh.c -o build/pe/hello_seh_crash.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_seh_crash.o build/pe/hello_seh_crash_asm.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# Full stack unwind example (v0.1.702): __try/__finally, RtlUnwind,
# RtlUnwindEx and CONTINUE_EXECUTION from a filter (tests/pe/hello_unwind.S).
build/apps/HelloUnwind.exe: tests/pe/hello_unwind.c tests/pe/hello_unwind.S build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_unwind.S -o build/pe/hello_unwind_asm.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_unwind.c -o build/pe/hello_unwind.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_unwind.o build/pe/hello_unwind_asm.o build/libkernel32.a

# Fault propagation example (v0.1.709): a fault in a frame without __except
# is searched in the callers, __finally blocks run on the way (tests/pe/hello_propagate.S).
build/apps/HelloPropagate.exe: tests/pe/hello_propagate.c tests/pe/hello_propagate.S build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_propagate.S -o build/pe/hello_propagate_asm.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_propagate.c -o build/pe/hello_propagate.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_propagate.o build/pe/hello_propagate_asm.o build/libkernel32.a

# DirectInput8 + precise timer example (v0.1.709, tests/pe/hello_input.c).
build/apps/HelloInput.exe: tests/pe/hello_input.c build/libdinput8.a build/libkernel32.a build/libwinmm.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_input.c -o build/pe/hello_input.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_input.o build/libdinput8.a build/libkernel32.a build/libwinmm.a

# Playable mini-DOOM (v0.1.716): reads the Freedoom E1M1 map from
# /games/freedoom1.wad and renders it with DirectInput keyboard + mouse
# (tests/pe/doomwad.c).
# USB HID gamepad example (v0.1.732, tests/pe/hello_pad.c): EnumDevices
# callback, CreateDevice(GUID_Joystick), 6 axes + 12 buttons + POV via
# DirectInput8, unplug/replug re-enumeration.
build/apps/HelloPad.exe: tests/pe/hello_pad.c build/libdinput8.a build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_pad.c -o build/pe/hello_pad.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_pad.o build/libdinput8.a build/libkernel32.a

build/apps/DoomWad.exe: tests/pe/doomwad.c build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwinmm.a build/libdinput8.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/doomwad.c -o build/pe/doomwad.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/doomwad.o build/libdinput8.a build/libwinmm.a build/libkernel32.a build/libuser32.a build/libgdi32.a

# Tetris (v0.1.732, tests/pe/tetris.c): 10x20 board, arrows + Space, GDI window.
build/apps/Tetris.exe: tests/pe/tetris.c build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwinmm.a build/libdinput8.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/tetris.c -o build/pe/tetris.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/tetris.o build/libdinput8.a build/libwinmm.a build/libkernel32.a build/libuser32.a build/libgdi32.a

# Solitaire (v0.1.732, tests/pe/solitaire.c): Klondike, mouse + keyboard, high scores.
build/apps/Solitaire.exe: tests/pe/solitaire.c build/libkernel32.a build/libuser32.a build/libgdi32.a build/libwinmm.a build/libdinput8.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/solitaire.c -o build/pe/solitaire.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/solitaire.o build/libdinput8.a build/libwinmm.a build/libkernel32.a build/libuser32.a build/libgdi32.a

# Installateur .exe du lot 9 (0.1.782): /Program Files, desinstallation,
# entree de desinstallation dans /var/lib/winget/installed.db et raccourci
# /Bureau/Tetris.lnk. Perdu a la resolution du conflit Makefile lors de la
# fusion de main ; remis ici tel qu'il etait sur 7b8e14c1.
build/apps/Setup.exe: tests/pe/setup.c build/libkernel32.a build/libuser32.a build/libgdi32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/setup.c -o build/pe/setup.o
	$(MINGW_LD) -nostdlib -e WinMainCRTStartup --subsystem windows --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/setup.o build/libkernel32.a build/libuser32.a build/libgdi32.a

# Resource and forwarded/ordinal export examples (v0.1.769).
build/apps/HelloResource.exe: tests/pe/hello_resource.c tests/pe/hello_resource.rc tests/pe/hello_rsrc.txt tests/pe/hello_rsrc2.txt build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_RC) -i tests/pe/hello_resource.rc -o build/pe/hello_resource_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_resource.c -o build/pe/hello_resource.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_resource.o build/pe/hello_resource_rc.o build/libkernel32.a

# Lot 0.1.873 : modules, SEH/TLS/FLS/sections critiques dans les DLL.
build/apps/HelloModB.dll: tests/pe/hello_modb.c tests/pe/hello_modb.rc tests/pe/hello_modb_data.txt tests/pe/hello_modb.def build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_RC) -i tests/pe/hello_modb.rc -o build/pe/hello_modb_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_modb.c -o build/pe/hello_modb.o
	$(MINGW_DLLTOOL) -d tests/pe/hello_modb.def -e build/pe/hello_modb_exp.o -l build/libmodb.a --dllname HelloModB.dll
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/hello_modb.o build/pe/hello_modb_rc.o build/pe/hello_modb_exp.o build/libkernel32.a

build/apps/HelloModA.dll: tests/pe/hello_moda.c tests/pe/hello_moda.rc tests/pe/hello_moda.def build/apps/HelloModB.dll build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_RC) -i tests/pe/hello_moda.rc -o build/pe/hello_moda_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_moda.c -o build/pe/hello_moda.o
	$(MINGW_DLLTOOL) -d tests/pe/hello_moda.def -e build/pe/hello_moda_exp.o -l build/libmoda.a --dllname HelloModA.dll
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/hello_moda.o build/pe/hello_moda_rc.o build/pe/hello_moda_exp.o build/libkernel32.a build/libmodb.a

build/apps/HelloModSeh.dll: tests/pe/hello_modseh.c tests/pe/hello_modseh.S tests/pe/hello_modseh.def build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_modseh.S -o build/pe/hello_modseh_asm.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_modseh.c -o build/pe/hello_modseh.o
	$(MINGW_DLLTOOL) -d tests/pe/hello_modseh.def -e build/pe/hello_modseh_exp.o -l build/libmodseh.a --dllname HelloModSeh.dll
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/hello_modseh.o build/pe/hello_modseh_asm.o build/pe/hello_modseh_exp.o build/libkernel32.a

build/apps/HelloModules.exe: tests/pe/hello_modules.c tests/pe/hello_modules.rc build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_RC) -i tests/pe/hello_modules.rc -o build/pe/hello_modules_rc.o
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_modules.c -o build/pe/hello_modules.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_modules.o build/pe/hello_modules_rc.o build/libkernel32.a

build/apps/HelloFwd.dll: tests/pe/hello_fwd.c tests/pe/hello_fwd.def
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_fwd.c -o build/pe/hello_fwd.o
	$(MINGW_DLLTOOL) -d tests/pe/hello_fwd.def -e build/pe/hello_fwd_exp.o -l build/libhellofwd.a --dllname HelloFwd.dll
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/hello_fwd.o build/pe/hello_fwd_exp.o

build/apps/HelloFwd.exe: tests/pe/hello_fwd_client.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/hello_fwd_client.c -o build/pe/hello_fwd_client.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x140000000 --enable-reloc-section -o $@ build/pe/hello_fwd_client.o build/libkernel32.a

# Lot 10 (0.1.801): CreateProcess child + parent probe, sibling DLL probe
# (Lot10Side.dll is staged under /tests, not /apps, so the probe proves the
# exe-directory search) and file mapping probe.
build/apps/Lot10Child.exe: tests/pe/lot10_child.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_child.c -o build/pe/lot10_child.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_child.o build/libkernel32.a

build/apps/Lot10Parent.exe: tests/pe/lot10_parent.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_parent.c -o build/pe/lot10_parent.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_parent.o build/libkernel32.a

build/apps/Lot10DllProbe.exe: tests/pe/lot10_dll.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_dll.c -o build/pe/lot10_dll.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_dll.o build/libkernel32.a

build/apps/Lot10MapProbe.exe: tests/pe/lot10_map.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_map.c -o build/pe/lot10_map.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_map.o build/libkernel32.a

# Lot 0.1.813: mapped file growth/fault flush and named sync objects.
build/apps/Lot10GrowMap.exe: tests/pe/lot10_growmap.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_growmap.c -o build/pe/lot10_growmap.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_growmap.o build/libkernel32.a

build/apps/Lot10FaultMap.exe: tests/pe/lot10_faultmap.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_faultmap.c -o build/pe/lot10_faultmap.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_faultmap.o build/libkernel32.a

build/apps/Lot10SyncProbe.exe: tests/pe/lot10_syncprobe.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_syncprobe.c -o build/pe/lot10_syncprobe.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_syncprobe.o build/libkernel32.a

build/apps/Lot10SyncChild.exe: tests/pe/lot10_syncchild.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_syncchild.c -o build/pe/lot10_syncchild.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot10_syncchild.o build/libkernel32.a

# Lot 0.1.836: preemptive threads and named shared memory between processes.
build/apps/Lot11Threads.exe: tests/pe/lot11_threads.c build/libkernel32.a build/libwin32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot11_threads.c -o build/pe/lot11_threads.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot11_threads.o build/libkernel32.a build/libwin32.a

build/apps/Lot11SharedReader.exe: tests/pe/lot11_sharedreader.c build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot11_sharedreader.c -o build/pe/lot11_sharedreader.o
	$(MINGW_LD) -nostdlib -e mainCRTStartup --subsystem console --image-base 0x40000000 -o $@ build/pe/lot11_sharedreader.o build/libkernel32.a

build/apps/Lot10Side.dll: tests/pe/lot10_side.c tests/pe/lot10_side.def build/libkernel32.a
	@mkdir -p build/apps build/pe
	$(MINGW_CC) $(MINGWFLAGS) -c tests/pe/lot10_side.c -o build/pe/lot10_side.o
	$(MINGW_DLLTOOL) -d tests/pe/lot10_side.def -e build/pe/lot10_side_exp.o -l build/lib10side.a --dllname Lot10Side.dll
	$(MINGW_LD) --dll -e DllMainCRTStartup --subsystem windows --image-base 0x180000000 --enable-reloc-section -o $@ build/pe/lot10_side.o build/pe/lot10_side_exp.o

pe-examples: $(WIN32_DLL) $(PE_APPS)

test-pe: windclone.iso tools/tests/test-pe.py
	python3 tools/tests/test-pe.py windclone.iso
	python3 tools/ci/boot-check.py windclone.iso 120

# Reseau noyau (0.1.843) : deux boots QEMU avec -net user, RTL8139 puis e1000.
# tools/tests/net-linux-test.py pilote le terminal du bureau : DHCP, ifconfig,
# ping reel avec temps, dns, wget HTTP/1.0 vers un serveur local, ip/route.
test-net: windclone.iso tools/tests/net-linux-test.py
	python3 tools/tests/net-linux-test.py windclone.iso all

# SEH scenario (v0.1.692, etendu 0.1.702, 0.1.709): HelloSeh.exe /
# HelloSehCrash.exe / HelloUnwind.exe / HelloPropagate.exe / HelloInput.exe,
# captures pe-seh-01.png, pe-unwind-01.png, pe-prop-01.png, pe-input-01.png.
test-pe-seh: windclone.iso tools/tests/test-pe-seh.py
	python3 tools/tests/test-pe-seh.py windclone.iso

# Lot 0.1.873 : modules/DLL, SEH dans une DLL, TLS/FLS par thread, sections critiques.
test-pe-modules: windclone.iso tools/tests/test-pe-modules.py
	python3 tools/tests/test-pe-modules.py windclone.iso

build/initrd.tar: tools/build/mkinitrd.sh $(ROOTFS_FILES) $(USER_BINS) build/libwc.so build/libgnu.so build/libver.so build/ld-wc.so $(WIN32_DLL) $(PE_APPS) $(wildcard resources/freeware/*.exe) build/mouse.wcm build/wctest.wcm $(BAD_WCM) $(wildcard tests/python/*.py) $(wildcard lib/python/*.py) $(wildcard lib/js/*.js) $(wildcard lib/java/*.jar)
	@mkdir -p build
	./tools/build/mkinitrd.sh $(INITRD)

initrd: build/initrd.tar

# ---- bootable ISO (Limine BIOS + UEFI) -------------------------------

iso: windclone.iso

# Bootable USB disk image: the same BIOS+UEFI hybrid image, flagged bootable
# on its first MBR entry, with its own manifest (build/usb-manifest.txt).
usb: windclone.iso tools/build/build-usb.sh
	./tools/build/build-usb.sh


windclone.iso: build/kernel.elf $(INITRD) limine.conf config/autoinstall.cfg tools/build/build-iso.sh \
               limine/limine-bios-cd.bin limine/limine-uefi-cd.bin \
               limine/limine-bios.sys \
               limine/BOOTX64.EFI limine/BOOTIA32.EFI
	./tools/build/build-iso.sh

limine/limine-bios-cd.bin:
	./tools/build/fetch-limine.sh

limine/%: limine/limine-bios-cd.bin
	./tools/build/fetch-limine.sh

fetch-limine:
	./tools/build/fetch-limine.sh

# Boot the built windclone-<version>.iso in QEMU (BIOS + UEFI) and check
# its name, manifest, labels and boot records.
README_DATE ?=
readme-captures: windclone.iso tools/shots/readme-shots.py tools/ci/update-readme.py
	python3 tools/shots/readme-shots.py all windclone.iso
	python3 tools/ci/update-readme.py $(if $(README_DATE),--date $(README_DATE))

verify-iso: iso
	./tools/ci/verify-iso.sh

# ---- educational MBR (pure assembly, not used by the ISO) ------------
# stage-0 (MBR, 512 bytes at LBA0) loads stage-2 from LBA1 via BIOS
# int 13h and jumps to it: a real two-stage bootloader in ~1 KB.

build/mbr.bin: src/boot/mbr.asm
	@mkdir -p build
	$(NASM) -f bin -o $@ $<

build/stage2.bin: src/boot/stage2.asm
	@mkdir -p build
	$(NASM) -f bin -o $@ $<

mbr: build/mbr.bin build/stage2.bin

# 1MB sparse disk: mbr (LBA0) + stage2 (LBA1..) + zero padding
build/mbr.img: build/mbr.bin build/stage2.bin
	cat build/mbr.bin build/stage2.bin > $@
	truncate -s 1M $@

run-mbr: build/mbr.img
	$(QEMU) -drive format=raw,file=build/mbr.img

# ---- run -------------------------------------------------------------

run: windclone.iso
	$(QEMU) -cdrom windclone.iso -boot d -m 512 \
	       -serial stdio -device isa-debug-exit,iobase=0xf4,iosize=0x04

clean:
	rm -rf build isodir windclone.iso

# Automatic header dependencies. Every .o carries the .d that gcc wrote beside it
# (-MMD -MP), so editing any kernel or userland header - version.h, usermode.h,
# wcabi.h, net.h - rebuilds exactly the translation units that include it. Before
# this the kernel object rule listed no headers, so a header change silently kept
# the stale .o: USER_ARG_MAX was raised in usermode.h while proc.o still refused
# a wider command line, and the mismatch only showed up at run time. -include
# tolerates the first build, when no .d exists yet.
-include $(filter-out build/initrd-root/%,$(wildcard build/*.d build/*/*.d build/*/*/*.d))

# Test hote du coeur ext2 (sans QEMU), 0.1.928.
build/ext2_host_test: tests/host/ext2_host.c src/kernel/fs/ext2_core.c src/kernel/include/ext2.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -I src/kernel/include -o $@ tests/host/ext2_host.c src/kernel/fs/ext2_core.c
test-ext2-host: build/ext2_host_test
	sh tests/host/ext2_host_test.sh
