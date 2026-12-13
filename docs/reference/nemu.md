# NEMU 联合验证

| 模式 | 激励来源 | 检查时机 | 支持的顶层 |
| --- | --- | --- | --- |
| Golden | DUT 和参考模型执行同一份 [JSON 操作序列](cases.md) | 序列结束后，比对所有矩阵存储区域的最终字节 | Verilator 支持两种顶层；VCS 要求 `TestTop` |
| [Control](workloads.md) | NEMU 执行 RV64 裸机镜像，AMU 回调驱动 DUT | 逐次同步矩阵写回和 `mrelease` | 两个后端均要求 `TestTop` |

## 构建

在仓库根目录执行 `make init` 初始化子模块，再按模式选择下表中的构建命令。

| 构建命令 | NEMU 配置 | 默认共享库（相对于 `third_party/NEMU/build/`） | 预构建库变量 |
| --- | --- | --- | --- |
| `make nemu-golden` | `riscv64-matrix-xs-golden_defconfig` | `riscv64-nemu-golden-so` | `NEMU_GOLDEN_LIB` |
| `make nemu-ctrl` | `riscv64-matrix-xs-ctrl_defconfig` | `riscv64-nemu-interpreter-so` | `NEMU_CTRL_LIB` |

两个目标直接调用 `third_party/NEMU/Makefile`，共用 NEMU 的 `.config` 和 `build/`，切换模式时重新应用配置。适配器和运行器随仿真器构建。`test`、`case` 和 `ctrl-workloads` 在运行时加载共享库，需提前构建或指定已有的库路径。

## Golden 比对

```bash
make nemu-golden
make case CASE=tests/data/nemu_golden_smoke.json NEMU=golden

# 对选中套件的每个 JSON 启用比对
make test SUITE=shared NEMU=golden

# 换用 VCS 和预构建的 Golden 库
make BACKEND=vcs case CASE=tests/data/nemu_golden_smoke.json \
  NEMU=golden NEMU_GOLDEN_LIB=/path/to/golden.so
```

`NEMU` 默认为 `off`。`NEMU=golden` 适用于 `test`、`case` 和 `coverage`，只改变运行时参数，不会重复注册 CTest 用例，也不会自动过滤参考模型不支持的操作。

### 如何解读结果

1. 运行器用 `memory_init` 初始化独立的稀疏参考内存，未写入的字节读为零。NEMU 通过读写回调访问这份内存，保留完整的 48 位 CUTE 地址。
2. 参考模型按顺序同步执行解码后的 `lsu`、`mma`、`mzero` 和 `release`。运行器记录每个 store 的地址、行数、步长和行宽。B 矩阵先交换行列以恢复内存布局，再按 `transpose` 决定是否转置。
3. 所有操作执行完后，运行器从参考内存按行提取**最终内容**，用 `Scoreboard::expect_memory()` 登记期望。DUT 完成并排空后，逐字节比对这些行和 JSON 显式给出的 `memory_expect`。

成功消息中的 `NEMU compared N store row(s)` 表示登记的存储行数。[整数冒烟用例](../../tests/data/nemu_golden_smoke.json)写回 8 行，适合检查整条比对路径。若 `N` 为 `0`，即使两个模型都完成执行，也没有通过 Golden 验证写回结果。

### 接口与支持范围

[`cute_nemu_golden`](../../src/nemu/golden/nemu_golden_model.cpp) 通过 [C ABI](../../include/nemu_golden_model_api.h) 动态加载参考库并检查 ABI 版本。NEMU 状态是进程全局的，同一进程同时只能有一个已初始化的 Golden 实例；不同 CTest 进程可并行运行。

由于 NEMU 的源码也一直在更新，这里不详细写 NEMU 的支持范围，有需要的可以参考 NEMU 库的文档。

启用 `BUILD_TESTING=ON` 且找到 GoogleTest 时，CTest 使用测试替身验证动态库接口、内存比对和可用的 Verilator 控制运行器。`nemu.golden.provider` 自测仅在启用 Golden 时加载真实库。裸机程序的构建和调试见 [Control 工作负载](workloads.md)。
