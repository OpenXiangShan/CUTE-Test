# NEMU 控制模式工作负载

`stimuli/workloads/nemu_ctrl_smoke.S` 是一个裸机 RV64 程序，链接入口和镜像加载地址都是 `0x80000000`。

```bash
make nemu-ctrl
make CUTE_PATH=/path/to/CUTE ctrl-workloads
```

`ctrl-workloads` 调用 `stimuli/workloads/Makefile`，使用对应前缀的 RISC-V GNU 从源码构建镜像，再用 NEMU Control 运行。扁平镜像位于 `build/workloads/nemu_ctrl_smoke.bin`，同目录保留 ELF 供反汇编和调试。可加 `BACKEND=vcs` 选择 VCS，或通过 `NEMU_CTRL_LIB` 指定已有的 Control 库。
