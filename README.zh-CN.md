# CUTE Test

[English](README.md) | 简体中文

CUTE Test 是 CUTE 矩阵加速器的 RTL 仿真与验证框架。它使用 Verilator 或 Synopsys VCS 运行 JSON 指令序列并收集覆盖率，提供随机激励生成工具，也可接入 NEMU 进行结果比对或运行裸机工作负载。

## 平台结构

- `include/` 定义仿真封装、协议代理、序列格式和结果检查等公共接口；
- `src/core/` 实现两个后端共用的序列解析、TileLink 内存模型和记分板；
- `src/verilator/` 与 `src/vcs/` 分别连接 Verilator 模型和 VCS/DPI 测试平台；
- `src/nemu/` 提供 NEMU Golden 与 Control 适配器。
- 验证输入集中在 `stimuli/`
  - `cases/` 保存注册为 RTL 套件的 JSON 用例；
  - `repro/` 保存缺陷复现归档，可用 `make case` 单独运行，不参与 CTest 套件；
  - `workloads/` 保存 NEMU 裸机程序。
- `tools/randgen/` 提供随机测试生成、校验、仿真和报告工具；
- `tools/mxfp4_expected_memory/` 提供 MXFP4 软件参考计算和预期写回校验；
- `tests/` 放验证框架自身的单元和集成测试；
- `cmake/` 放构建、运行器及覆盖率处理脚本；
- `docs/` 放详细使用说明。

CUTE RTL 从 `CUTE_PATH` 指向的外部源码树生成，NEMU 源码作为 `third_party/NEMU` 子模块提供；仿真器、生成 RTL、运行日志和覆盖率报告等构建产物统一放在 `build/` 下。

## 快速开始

准备 GNU Make、CMake 3.27 或更新版本、JDK、Mill、C++ 编译器和所选仿真器。默认使用 Verilator，需要支持 C++17 的编译器。使用 VCS 时，请先在运行命令的主机上配置工具和许可证。

`CUTE_PATH` 指向单独检出且已初始化子模块的 CUTE 源码目录，需要在其中手动创建一个 `build` 目录。在本仓库根目录运行：

```bash
export CUTE_PATH=/path/to/CUTE
make test
```

这会按需生成拆分的 SystemVerilog 和 SRAM 模型，构建 `TestTop` 仿真器，再用 CTest 运行 `stimuli/cases/shared/` 中的 JSON 用例。构建默认使用 Release 优化仿真速度。需要用调试器时，运行 `make test BUILD_TYPE=Debug`。下文和参考文档沿用上面的环境变量，也可将常用设置写入由 direnv 加载的 `.envrc`。

## 注意事项

- 不建议使用 Verilator 的 coverage 测试，有严重性能问题。
- 现阶段 NEMU 主线尚未合入 `nemu-golden` 功能，`NEMU=golden` 默认使用外部预编译库 `third_party/riscv64-nemu-golden-so`，可跳过下文的 `make nemu-golden`。

## 常用命令

```bash
# 单独运行一个 JSON 文件，无需注册到 CTest
make case CASE=stimuli/cases/shared/int_mma.json

# 为单个用例记录 VCD，输出路径使用绝对路径
make case CASE=stimuli/cases/shared/int_mma.json TRACE=ON \
  CUTE_WAVE_BEGIN=0 CUTE_WAVE_END=1000 CUTE_WAVE_FILE="$PWD/build/int_mma.vcd"

# 切换顶层，或选择 VCS 专用的接口激励
make TOP=TestTopWithL2 test
make BACKEND=vcs test SUITE="shared vcs" JOBS=4

# 在独立的覆盖率构建目录中重新运行所选套件
make coverage SUITE=shared
make BACKEND=vcs coverage SUITE="shared vcs"

# 可选：初始化本仓库的子模块，分别构建并使用两种 NEMU 库
make init
make nemu-golden
make case CASE=tests/data/nemu_golden_smoke.json NEMU=golden
make nemu-ctrl
make BACKEND=vcs ctrl-workloads
```

## 构建选项与产物

| Make 变量 | 默认值 | 用途 |
| --- | --- | --- |
| `BACKEND` | `verilator` | 选择 `verilator` 或 `vcs`。两个后端都在当前主机运行。 |
| `TOP` | `TestTop` | `TestTop` 使用 TileLink，`TestTopWithL2` 使用 CHI，后者需要对应的 `TestTopWithL2.scala`。 |
| `SUITE` | `shared` | 选择 [RTL 套件](docs/reference/cases.md)，多个名称用空格分隔，如 `SUITE="shared scale"`。 |
| `JOBS` | `8` | 控制编译和 CTest 并行度。共享主机上可按内存和许可证数量调低。 |
| `BUILD_TYPE` | `Release` | 设置 CMake 构建类型，调试时可设为 `Debug`。 |
| `BUILD_TESTING` | `OFF` | `ON` 额外启用框架自测，需要 Python 3.7 或更新版本，GoogleTest 可选。此开关不影响 RTL 套件。 |
| `TRACE` / `RTL_PRINTF` | `OFF` | `TRACE=ON` 编译 Verilator VCD 支持；`RTL_PRINTF=ON` 恢复 RTL 调试打印。 |
| `NEMU` | `off` | `golden` 为 JSON 用例增加参考结果比对。建议先单独验证功能，再收集覆盖率。`ctrl-workloads` 直接使用 Control 库。 |
| `CMAKE_ARGS` | 空 | 传入额外的 CMake 参数，如 `CMAKE_ARGS="-G Ninja -DCMAKE_CXX_COMPILER=/path/to/g++"`。首次配置时选择生成器和编译器。 |

`make rtl` 只生成 RTL。Scala 输入、`CUTE_PATH`、`TOP` 或 `MILL_HOME` 变化后，Make 会重新生成共用的 `build/rtl/`；也可用 `make rtl-force` 强制刷新。

| 后端 | 常规构建 | 覆盖率构建 | 主要报告 |
| --- | --- | --- | --- |
| Verilator | `build/verilator/` | `build/verilator-coverage/` | `coverage/cute.info`、`coverage-history.csv` |
| VCS | `build/vcs/` | `build/vcs-coverage/` | `report/dashboard.html` |

报告路径相对于对应的覆盖率构建目录。`make coverage` 会先清理上次的覆盖率分片，再运行所选测试并尝试合并本轮已生成的数据。即使部分用例失败，也会尝试生成报告；命令最终仍以非零状态报告测试失败。`make clean` 删除整个 `build/`，包括报告和历史记录。

## 参考文档

- [JSON 用例](docs/reference/cases.md)：编写 v1 序列。
- [随机测试生成](docs/reference/randgen.md)：生成、运行、检查和归档随机用例。
- [JSON 用例套件](docs/reference/platform.md): 等待任务完成、检查写回和设置内存时序。
- [Verilator 后端](docs/reference/verilator.md)：运行器、波形、覆盖率、C++ 端口级测试和记分板。
- [VCS 后端](docs/reference/vcs.md)：DPI 回归、外部接口激励、日志与 URG 覆盖率口径。
- [NEMU 联合验证](docs/reference/nemu.md) 与 [Control 工作负载](docs/reference/workloads.md)：Golden 比对、运行裸机镜像和排查写回差异。
