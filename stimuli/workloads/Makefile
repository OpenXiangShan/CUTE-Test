.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

# GNU RISC-V binutils prefix. A riscv64-linux-gnu- prefix also works.
RISCV_PREFIX ?= riscv64-unknown-elf-

src_dir := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
OUT_DIR ?= $(src_dir)/../../build/workloads
out_dir := $(abspath $(OUT_DIR))
smoke := $(out_dir)/nemu_ctrl_smoke

.PHONY: all clean
all: $(smoke).bin

$(out_dir):
	mkdir -p "$@"

$(smoke).o: $(src_dir)/nemu_ctrl_smoke.S | $(out_dir)
	"$(RISCV_PREFIX)as" -march=rv64gc -mabi=lp64d -o "$@" "$<"

$(smoke).elf: $(smoke).o $(src_dir)/nemu_ctrl_smoke.ld
	"$(RISCV_PREFIX)ld" -T "$(src_dir)/nemu_ctrl_smoke.ld" -nostdlib -o "$@" "$<"

$(smoke).bin: $(smoke).elf
	"$(RISCV_PREFIX)objcopy" -O binary "$<" "$@"

clean:
	rm -f "$(smoke).o" "$(smoke).elf" "$(smoke).bin"
