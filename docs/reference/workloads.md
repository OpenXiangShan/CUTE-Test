# NEMU 控制模式工作负载

Control 模式加载启用了 `CONFIG_SHARE_CTRL` 的 NEMU 共享库，执行 RV64 裸机程序，并将 AMU 回调转换为发给 DUT 的 `AmuCtrl` 命令。两个后端都要求 `TOP=TestTop`。

## 运行自带的冒烟程序

按[快速开始](../../README.md#快速开始)设置 `CUTE_PATH`，首次使用时执行 `make init`。准备 RISC-V GNU binutils（`as`、`ld`、`objcopy`），默认工具前缀为 `riscv64-unknown-elf-`。

```bash
make nemu-ctrl
make ctrl-workloads

# 使用 VCS 和另一套工具前缀
make BACKEND=vcs ctrl-workloads RISCV_PREFIX=riscv64-linux-gnu-
```

`ctrl-workloads` 调用 [工作负载 Makefile](../../stimuli/workloads/Makefile)，生成 `build/workloads/nemu_ctrl_smoke.bin`，同目录保留 `.elf` 供反汇编。可用 `NEMU_CTRL_LIB=/path/to/ctrl.so` 指定已有的 [Control 库](nemu.md#构建)。

## 同步与通过条件

- **加载**：每次派发 load 前，运行器根据地址、步长、元素宽度和转置设置，从 NEMU PMEM 逐行复制输入到 DUT 内存。这样能反映客户机在运行中修改的数据。
- **存储**：目标数据由 DUT 写入。运行器等待 DUT 存储完成，再让 NEMU 回调返回并更新 PMEM。在下一条 AMU 命令或本次 NEMU 执行结束时，逐行比对双方的字节。首次不匹配会报告地址、行号、字节偏移及双方的值。VCS 还会拒绝 TileLink Put 有效写入字节中的未知位。
- **释放**：每次 `mrelease` 都要等到 DUT 为对应的同步索引发出新的释放脉冲，才调用 `ctrl_msync_advance` 推进 NEMU 中的 `msync` 寄存器。此前同一索引的释放不算本次完成。

Success 要求 NEMU 正常停机（`ctrl_status == 6`）、至少发出一条 AMU 命令、所有命令都被 DUT 接收且写回比对通过。成功消息以 `nemu-ctrl: ok` 开头。

## 运行自定义镜像

`make ctrl-workloads` 固定运行自带程序。运行其他扁平二进制镜像时，先构建对应后端的常规 `TestTop` 仿真器，再直接调用控制运行器。以下示例使用默认的 Control 库。

### Verilator

```bash
make BACKEND=verilator TOP=TestTop build
build/verilator/cute_nemu_ctrl_runner \
  --nemu-ctrl "$PWD/third_party/NEMU/build/riscv64-nemu-interpreter-so" \
  --workload /path/to/workload.bin \
  --command-timeout 4096 --release-timeout 10000 \
  --log "$PWD/build/nemu-ctrl.log"
```

`--load-addr` 默认 `0x80000000`。修改它只改变镜像放置地址，PC 仍从复位向量 `0x80000000` 开始。`--log` 可选，输出纯文本诊断日志，包含 AMU 事件、加载行字节和存储快照。双方一致时只输出 `Result` 块；不一致时分别输出 `DUT Result` 和 `REF Result`，失败的比较也会保留。

### VCS

```bash
make BACKEND=vcs TOP=TestTop build
build/vcs/nemu-ctrl/simv \
  +CUTE_NEMU_CTRL="$PWD/third_party/NEMU/build/riscv64-nemu-interpreter-so" \
  +CUTE_WORKLOAD=/path/to/workload.bin
```

VCS 使用独立的 Control 仿真器，镜像固定加载到 `0x80000000`。通过 `make BACKEND=vcs ctrl-workloads` 运行时，日志位于 `build/vcs/runs/nemu.ctrl.smoke/simulation.log`。

### 超时设置

两个后端的超时都以 DUT 周期计。Verilator 使用运行器参数，VCS 使用环境变量：

| 等待条件 | 默认周期数 | Verilator | VCS |
| --- | ---: | --- | --- |
| 单条 AMU 命令被接收 | `4096` | `--command-timeout` | `CUTE_NEMU_CTRL_COMMAND_TIMEOUT` |
| `mrelease` 或矩阵存储完成 | `10000` | `--release-timeout` | `CUTE_NEMU_CTRL_RELEASE_TIMEOUT` |
