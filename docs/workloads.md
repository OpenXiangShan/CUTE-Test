# NEMU 控制模式工作负载

`stimuli/workloads/nemu_ctrl_smoke.S` 是一个裸机 RV64 程序：加载 u8 矩阵、清零累加器、执行 MMA、写回 i32 数据，最后发出 release token 3 并退出 NEMU。链接入口和镜像加载地址都是 `0x80000000`。

```bash
make workloads
# 若安装的是 Linux 版 RISC-V GNU binutils：
make workloads RISCV_PREFIX=riscv64-linux-gnu-
```

扁平镜像位于 `build/workloads/nemu_ctrl_smoke.bin`，同目录保留 ELF 供反汇编和调试。`make workloads` 只调用 `stimuli/workloads/Makefile`，使用对应前缀的 RISC-V GNU `as`、`ld` 和 `objcopy`。运行控制模式见 `docs/nemu.md`。

要构建并运行默认镜像，使用 `make CUTE_PATH=/path/to/CUTE workloads NEMU=ctrl`。可加 `BACKEND=vcs` 选择 VCS，或加 `NEMU_WORKLOAD=/path/to/image.bin` 直接运行已有镜像。
