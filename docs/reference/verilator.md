# Verilator 后端

## 运行与调试

### 记录波形

```bash
make case CASE=stimuli/cases/shared/int_mma.json TRACE=ON \
  CUTE_WAVE_BEGIN=0 CUTE_WAVE_END=1000 CUTE_WAVE_FILE="$PWD/build/int_mma.vcd"
```

`TRACE=ON` 将 VCD 支持编入模型。JSON 运行器在设置 `CUTE_WAVE_BEGIN` 时才打开波形文件，周期从初始复位算起。`CUTE_WAVE_END` 默认取 `EmuConfig::max_cycles`（`100000`），`CUTE_WAVE_FILE` 默认是运行目录下的 `cute.vcd`。建议用 `make case` 单独录制，避免并发用例写入同一文件。

排查命令超时可先用 `CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/int_mma.json` 查看命令发送、接收、任务忙闲和释放掩码变化。需要 RTL 内部调试打印时加 `RTL_PRINTF=ON`。

## 覆盖率

```bash
make coverage SUITE=shared
```

常规构建关闭覆盖率插桩。`make coverage` 在 `build/verilator-coverage/` 单独构建插桩模型，清理上一次的分片和报告，运行所选 CTest 用例，再用 `verilator_coverage` 合并。

每条 JSON 用例有独立的 `coverage.dat.<CTest 名称>` 基础路径，仿真器再附加进程号和实例编号，避免并发写入冲突。直接执行插桩版 `cute_sequence_runner` 时，可用 `--coverage-file` 指定基础路径。合并脚本收集覆盖率构建目录顶层的 `coverage.dat` 和 `coverage.dat.*`。

| 文件（相对于 `build/verilator-coverage/`） | 用途 |
| --- | --- |
| `coverage/cute-merged.dat` | 合并后的 Verilator 原始数据，包括行、分支、翻转和表达式等覆盖项。是否有 FSM 记录取决于 Verilator 版本及其对 RTL 的识别结果。 |
| `coverage/annotated/` | 按原始数据标注的 RTL 源码，用于定位未覆盖代码。 |
| `coverage/cute.info` | 归一化后的 LCOV 数据。行统计排除生成的非综合代码。 |
| `coverage-history.csv` | 每次合并追加时间、命中行数、总行数和百分比，便于对比新增测试前后的变化。 |

[LCOV 归一化脚本](../../cmake/normalize_lcov.cmake)从行记录中移除 `` `ifndef SYNTHESIS `` 块，并重新计算每个文件的 `LF` 和 `LH`。该过滤只针对 LCOV 行统计，原始数据和源码标注仍保留；[VCS](vcs.md#覆盖率)还限定统计层次，**两者的百分比不能直接对比**。

已有插桩构建时，可单独重跑已注册的部分用例并合并。先清除旧分片，避免把其他套件计入本次结果：

```bash
cmake --build build/verilator-coverage --target cute_coverage_clean
ctest --test-dir build/verilator-coverage -L '^shared$' --no-tests=error --output-on-failure
cmake --build build/verilator-coverage --target cute_coverage
```

## 框架自测与 C++ 扩展

Make 默认只运行 RTL 套件。`make test BUILD_TESTING=ON` 额外注册框架自测，需要 Python 3.7 或更新版本。直接配置 CMake 时，`BUILD_TESTING` 默认开启。GoogleTest 可选，安装位置不在默认搜索路径时可用：

```bash
make test BUILD_TESTING=ON CMAKE_ARGS=-DCMAKE_PREFIX_PATH=/path/to/gtest
```

找到 GoogleTest 后，CTest 会在 `TestTop` 上逐条注册 [GoogleTest 用例](../../tests/verilator/cute_unit_test.cpp)，覆盖复位、超时、背压、矩阵载荷、TileLink 访存和记分板等。常规 `TestTop` 构建另有不依赖 GoogleTest 的 `cute_self_tests`，覆盖率构建跳过这组重复检查。

### 驱动端口

- 用 [`CuteEmu`](../../include/cute_emu.h) 的 `reset()` 复位，`cycle()` 统一驱动输入、采样握手并推进时钟。用 `run_until(predicate, timeout)` 等待条件时给出明确上限，检查返回值和 `emu.error()`。
- 用 `emu.memory().load(address, bytes)` 预加载数据。`TestTop` 下手写 C++ 测试若要与 JSON 一样经矩阵入口返回 Get 数据，需调用 `emu.memory().set_matrix_read_responses(true)`。
- 用 `emu.agent().send_amu_ctrl(command)` 提交 `AmuCtrl`。`TestTop` 还可用 `provide_matrix_data(data)` 手动提供 `MatrixData`。每个通道只保留一个待发送项，已占用时返回 `false`；提交成功后代理保持 `valid` 和载荷直到 `ready` 握手。可用 `has_pending_amu_ctrl()` 判断命令是否已被接收。
- I/O Bundle 变化时，检查 [控制代理](../../src/verilator/cute_agent.cpp)、[TileLink 绑定](../../src/verilator/memory_model.cpp) 或 [CHI 绑定](../../src/verilator/chi_sn_model.cpp)。测试通过顶层端口施加激励；`no_verilator_whitebox` 自测会拒绝生成的内部头文件、`rootp` 和 `__PVT__` 访问。

### 检查结果

在任务完成并排空后调用 `emu.check_results()`，检查返回的 `passed` 和 `message`。命令被接收仅表示握手成功。参考 [JSON 运行器](../../src/verilator/sequence_main.cpp)的调用顺序：先登记期望，再执行序列，最后检查结果。

- `emu.scoreboard().expect_memory(address, bytes)` 登记逐字节期望，适用于确定的写回结果。L2 下会计入边界探针观测到的写入。
- `emu.scoreboard().add_checker(...)` 可注册回调或实现 `ResultChecker::check(const MemoryReader&) const` 的对象，返回 `ScoreboardReport`。传入对象时需保证其生命周期覆盖结果检查。回调读取原始 `MemoryReader`，需要的矩阵布局和数值容差由检查器定义。

两个后端共用 [`Scoreboard`](../../include/scoreboard.h) 和 [`MemoryReader`](../../include/memory_reader.h)，可在 C++ 封装和 VCS DPI 中复用同一检查器。
