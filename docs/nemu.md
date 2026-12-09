# NEMU 联合验证

NEMU 有两种运行模式。**Golden** 从 JSON 用例执行相同的语义操作，把每条 store 对应的期望字节交给 DUT scoreboard。**Control** 运行 RV64 裸机程序，由 NEMU 的 AMU 回调驱动 DUT，并在写回和 release 时同步、比对。

## 构建

```bash
git submodule update --init third_party/NEMU
make nemu-golden
make nemu-ctrl
```

和旧版一样，这两个目标直接调用 `third_party/NEMU/Makefile`。Golden 使用 `riscv64-matrix-xs-golden_defconfig`，Control 使用 `riscv64-matrix-xs-ctrl_defconfig`。它们共用 NEMU 的 `.config` 和 `build/`，切换模式时重新应用配置。`JOBS` 控制编译并行度，默认 `8`。

运行时默认读取 `third_party/NEMU/build/riscv64-nemu-golden-so` 和 `third_party/NEMU/build/riscv64-nemu-interpreter-so`。适配器和仿真运行器随仿真器构建生成；默认工作负载通过 `make workloads` 单独构建。子模块若缺少指定配置，`make nemu-golden` 或 `make nemu-ctrl` 会直接报告 NEMU 的构建错误。

## 运行

```bash
# 默认只跑常规回归和框架自测。
make CUTE_PATH=/path/to/CUTE test

# 用真实 provider 比对一条 JSON 用例；省略 CASE 会运行共享 golden 套件。
make CUTE_PATH=/path/to/CUTE test NEMU=golden \
  CASE=stimuli/cases/shared/nemu_golden_smoke.json

# 构建并运行自带的裸机工作负载。
make CUTE_PATH=/path/to/CUTE workloads NEMU=ctrl
```

`BACKEND=vcs` 可运行 `TestTop` 的两种模式。Golden 比对也可在已有构建上用 `NEMU_TEST_MODE=golden ctest --test-dir build/cmake -L '^nemu_golden$'` 运行；`NEMU_GOLDEN_LIB` 可覆盖默认库路径。Control 工作负载需要 `TOP=TestTop`，由 `make workloads NEMU=ctrl` 直接启动；`NEMU_CTRL_LIB` 可覆盖默认库路径。设置 `NEMU_WORKLOAD=/path/to/image.bin` 时直接使用指定镜像，无需汇编默认镜像。

历史 golden provider 不支持全部指令和形状；共享 golden 回归会如实报告不支持的操作和模型间差异。旧版结果记录在 `docs/history/nemu_golden_analysis.md`。启用 `BUILD_TESTING` 且找到 GoogleTest 时，常规 CTest 还会使用假的 provider 验证动态库接口、内存比对和 Verilator 控制运行器。
