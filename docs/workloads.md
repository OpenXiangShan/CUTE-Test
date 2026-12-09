# NEMU 控制模式工作负载

`stimuli/workloads/nemu_ctrl_smoke.S` 是一个裸机 RV64 程序：加载 u8 矩阵、清零累加器、执行 MMA、写回 i32 数据，最后发出 release token 3 并退出 NEMU。链接入口和镜像加载地址都是 `0x80000000`。

```bash
make -C stimuli/workloads
# 若安装的是 Linux 版 RISC-V GNU binutils：
make -C stimuli/workloads RISCV_PREFIX=riscv64-linux-gnu-
```

生成的扁平镜像位于 `build/workloads/nemu_ctrl_smoke.bin`，同目录保留 ELF 供反汇编和调试。工作负载构建只需要对应前缀的 RISC-V GNU `as`、`ld` 和 `objcopy`；顶层构建暂不负责启动 NEMU。
