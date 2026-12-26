# WindClone port of the MicroPython core.
#
# Builds the vendored py/ core and the port's main.c/port.c into a ring-3
# ELF64 (build/mpy) linked with linkers/user.ld. Called by the top-level
# Makefile as:
#   make -C vendor/micropython/ports/windclone BUILD=<abs>/build/mpy-build
#
# SPDX-License-Identifier: MIT

include ../../py/mkenv.mk

CC = cc
CROSS = 0
TOP := ../..
PY_SRC := $(TOP)/py
QSTR_DEFS = qstrdefsport.h
MICROPY_ROM_TEXT_COMPRESSION ?= 0
include $(TOP)/py/py.mk

REPO := $(abspath ../../../..)
INC += -I.
INC += -Ishim
INC += -I$(TOP)
INC += -I$(BUILD)
INC += -I$(REPO)/src/kernel/include
INC += -I$(REPO)/src/user

CFLAGS += $(INC) -std=gnu11 -Os -Wall -Wno-unused-parameter -Wno-sign-compare \
    -ffreestanding -fno-pic -fno-pie -mno-red-zone -msse2 -mfpmath=sse \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin \
    -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DNDEBUG -fno-omit-frame-pointer
CSUPEROPT = -Os
LDFLAGS += -T $(REPO)/linkers/user.ld -nostdlib -static -no-pie \
    -z max-page-size=0x1000 -z noexecstack -Wl,--build-id=none -Wl,-s
LD = $(CC)

SRC_C = main.c port.c math.c modos.c
SRC_QSTR += main.c port.c modos.c
LGCC := $(shell $(CC) -print-libgcc-file-name)
OBJ += $(addprefix $(BUILD)/, $(SRC_C:.c=.o))
OBJ += $(PY_CORE_O)

all: $(BUILD)/mpy

$(BUILD)/mpy: $(OBJ) $(REPO)/linkers/user.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LGCC)

include $(TOP)/py/mkrules.mk
