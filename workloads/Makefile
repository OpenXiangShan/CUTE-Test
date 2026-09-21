RISCV_PREFIX ?= riscv64-unknown-elf-
AS := $(RISCV_PREFIX)as
LD := $(RISCV_PREFIX)ld
OBJCOPY := $(RISCV_PREFIX)objcopy

ASFLAGS := -march=rv64gc -mabi=lp64d
LDFLAGS := -T nemu_ctrl_smoke.ld -nostdlib

.PHONY: all clean

all: nemu_ctrl_smoke.bin

nemu_ctrl_smoke.o: nemu_ctrl_smoke.S
	$(AS) $(ASFLAGS) -o $@ $<

nemu_ctrl_smoke.elf: nemu_ctrl_smoke.o nemu_ctrl_smoke.ld
	$(LD) $(LDFLAGS) -o $@ nemu_ctrl_smoke.o

nemu_ctrl_smoke.bin: nemu_ctrl_smoke.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -f nemu_ctrl_smoke.o nemu_ctrl_smoke.elf nemu_ctrl_smoke.bin
