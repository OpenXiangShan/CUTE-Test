# NEMU 联合验证

NEMU 有两种运行模式。**Golden** 根据 JSON 用例执行对应的操作，把每条 store 对应的期望字节交给 DUT scoreboard。**Control** 运行 RV64 裸机程序，由 NEMU 的 AMU 驱动 DUT，并在写回和 release 时同步、比对。

## 构建

```bash
make init
make nemu-golden
make nemu-ctrl
```

这两个目标直接调用 `third_party/NEMU/Makefile`。Golden 使用 `riscv64-matrix-xs-golden_defconfig`，Control 使用 `riscv64-matrix-xs-ctrl_defconfig`。它们共用 NEMU 的 `.config` 和 `build/`，切换模式时重新应用配置。

运行时默认读取 `third_party/NEMU/build/riscv64-nemu-golden-so` 和 `third_party/NEMU/build/riscv64-nemu-interpreter-so`。适配器和仿真运行器随仿真器构建生成。

## 运行

```bash
# 默认只跑常规回归和框架自测。
make CUTE_PATH=/path/to/CUTE test

# 为 RTL 回归启用 Golden 比对。
make CUTE_PATH=/path/to/CUTE test NEMU=golden

# 运行一条任意位置的 JSON 用例，无需注册到 CTest。
make CUTE_PATH=/path/to/CUTE case CASE=/path/to/case.json NEMU=golden

# 构建并运行自带的裸机工作负载。
make CUTE_PATH=/path/to/CUTE ctrl-workloads
```

CTest 中每个 RTL 用例只注册一次，启用 Golden 后测试名不变；VCS 的 Golden 比对仅支持 `TestTop`。

`make ctrl-workloads` 需要 `TOP=TestTop`，会从仓库里的汇编源码构建镜像，并用 NEMU Control 运行。可加 `BACKEND=vcs`，也可用 `NEMU_CTRL_LIB` 覆盖默认库路径。

使用时需要注意，由于 NEMU 行为与 硬件开发并不同步，golden provider 不一定支持全部指令和形状。

启用 `BUILD_TESTING` 且找到 GoogleTest 时，常规 CTest 还会使用假的 provider 验证动态库接口、内存比对和 Verilator 控制运行器；`nemu.golden.provider` 自测仅在启用 Golden 时使用真实库。
