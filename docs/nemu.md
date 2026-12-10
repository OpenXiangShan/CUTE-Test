# NEMU 联合验证

NEMU 有两种运行模式。**Golden** 从 JSON 用例执行相同的语义操作，把每条 store 对应的期望字节交给 DUT scoreboard。**Control** 运行 RV64 裸机程序，由 NEMU 的 AMU 回调驱动 DUT，并在写回和 release 时同步、比对。

## 构建

```bash
git submodule update --init third_party/NEMU
make nemu-golden
make nemu-ctrl
```

和旧版一样，这两个目标直接调用 `third_party/NEMU/Makefile`。Golden 使用 `riscv64-matrix-xs-golden_defconfig`，Control 使用 `riscv64-matrix-xs-ctrl_defconfig`。它们共用 NEMU 的 `.config` 和 `build/`，切换模式时重新应用配置。`JOBS` 控制编译并行度，默认 `8`。

运行时默认读取 `third_party/NEMU/build/riscv64-nemu-golden-so` 和 `third_party/NEMU/build/riscv64-nemu-interpreter-so`。适配器和仿真运行器随仿真器构建生成。子模块若缺少指定配置，`make nemu-golden` 或 `make nemu-ctrl` 会直接报告 NEMU 的构建错误。

## 运行

```bash
# 默认只跑常规回归和框架自测。
make CUTE_PATH=/path/to/CUTE test

# 为 RTL 回归启用 Golden 比对，使用默认 provider。
make CUTE_PATH=/path/to/CUTE test NEMU=golden

# 运行一条任意位置的 JSON 用例，无需注册到 CTest。
make CUTE_PATH=/path/to/CUTE case CASE=/path/to/case.json NEMU=golden

# 在已有构建中按测试名运行一条 Golden 用例。
NEMU_TEST_MODE=golden ctest --test-dir build/verilator \
  -R '^sequence\.nemu_golden_smoke$' --output-on-failure

# 构建并运行自带的裸机工作负载。
make CUTE_PATH=/path/to/CUTE ctrl-workloads
```

CTest 中每个 RTL 用例只注册一次，启用 Golden 后测试名不变。直接运行 CTest 时，设置 `NEMU_TEST_MODE=golden` 使用默认库，或只设置 `NEMU_GOLDEN_LIB=/path/to/golden.so` 来启用比对并指定库；`NEMU_TEST_MODE=off` 显式关闭比对。可以用 `-L '^sequence$'` 只运行共享用例。VCS 的 Golden 比对仅支持 `TestTop`。

`make ctrl-workloads` 需要 `TOP=TestTop`，会从仓库里的汇编源码构建镜像，并用 NEMU Control 运行。可加 `BACKEND=vcs`，也可用 `NEMU_CTRL_LIB` 覆盖默认库路径。

历史 golden provider 不支持全部指令和形状；启用比对的用例会报告不支持的操作和模型间差异。旧版结果记录在 `docs/history/nemu_golden_analysis.md`。启用 `BUILD_TESTING` 且找到 GoogleTest 时，常规 CTest 还会使用假的 provider 验证动态库接口、内存比对和 Verilator 控制运行器；`nemu.golden.provider` 自测仅在启用 Golden 时使用真实库。
