# v2 迁移核查

以旧版 `6f0fc5c` 和 v2 `22446f6` 的当前工作区为准。逐个匹配 Git 跟踪及未忽略的新增文件，核对改名后的内容、构建和 CTest 注册、运行参数以及结果判据。旧版四个未跟踪的 MXFP4 用例也纳入核查。旧版和 v2 分别清点了 282 和 171 个项目文件（另有相同的 NEMU 子模块 `5f4e9b68`）。

## 功能和测试遗漏

- **MXFP4 参考校验及八个 RTL 用例。** 旧版 `tools/mxfp4/reference.py` 和 `test_reference.py` 能独立重算每个 MX32 块对 FP32 累加器的贡献，并逐字节验证定向用例的写回和保护区。v2 的四个用例仍带静态期望，缺少这套参考校验。旧版已提交的 `active_scale_nan`、`m9_row_groups`、`rounding_nonzero_c`、`strided_scale` 分别覆盖有效 NaN scale、跨 M 行组、非零 C 逐块舍入和非连续 scale 行。旧工作区另有 `finite_scale_exponent_limits`、`k32_k33_scale_boundary`、`ordered_block_overflow`、`signed_zero_k_tail` 四个 JSON，v2 也缺少对应场景。[v2 套件](../stimuli/cases/mxfp4/)
- **框架自测。** 旧版 `tests/cute_unit_test.cpp` 的 48 个 GoogleTest、`cute_test_main.cpp` 和八个 `tests/data/sequence_*.json` 未迁入。缺失直接检查包括 AMU 位编码、非法 MXFP4 scale 字段、严格 JSON 解析、TileLink 多拍与掩码、scoreboard、握手及周期边界。旧版无 GoogleTest 的 `cute_self_test.cpp`、CHI 协议的 `chi_sn_selftest.cpp`、看门狗的 `watchdog_selftest.cpp` 也没有对应注册。CHI 和看门狗实现已迁入，但 DBID 耗尽延期、TxnID 授权窗口、停滞触发和环境变量覆盖等行为失去了原有的独立回归。旧版 `test_no_verilator_whitebox.sh` 对生成内部头、`rootp` 等访问的 CTest 守卫也未迁入。[v2 自测注册](../tests/CMakeLists.txt)
- **NEMU Control 的 Make 参数。** 旧版 `NEMU_CTRL_COMMAND_TIMEOUT`、`NEMU_CTRL_RELEASE_TIMEOUT`、`NEMU_CTRL_LOG` 由 Make 传给 Verilator runner。v2 `make workloads NEMU=ctrl` 只传库和工作负载，三个参数仍可在直接调用 runner 时使用。VCS DPI 仍读取 `CUTE_NEMU_CTRL_COMMAND_TIMEOUT` 和 `CUTE_NEMU_CTRL_RELEASE_TIMEOUT` 环境变量。[启动脚本](../cmake/RunNemuTest.cmake#L39) · [Verilator runner](../src/verilator/nemu_ctrl_main.cpp#L18) · [VCS DPI](../src/vcs/cute_vcs_nemu_ctrl_dpi.cpp#L148)
- **Golden 构建及冒烟入口。** v2 保留了真实 provider 自测和 Golden RTL 回归，缺少旧版可选的 CMake provider 构建目标，以及把 provider 构建、C++ 自测和单个 RTL smoke 串起来的 `nemu-golden-smoke`。运行时可用 `NEMU_GOLDEN_LIB` 提供外部库。两版当前锁定的 NEMU 都缺少 `riscv64-matrix-xs-golden_defconfig`，因此随仓构建 Golden 在这两个检出中都有同一前置缺口。[v2 NEMU 文档](nemu.md) · [v2 provider 自测](../tests/CMakeLists.txt#L40)

## VCS 流程差异

- **MXFP4 专项回归已可通过标签选择。** 旧版 `vcs-mxfp4-test` 能直接选择该套件，v2 要先用 `MXFP4=ON` 注册，再用 CTest `-L '^mxfp4$'` 选择。两套 VCS 测试台的 `minitClear`、`resetReady`、`mrelease` 接口适配已迁入。[用例注册](../stimuli/CMakeLists.txt#L64) · [VCS 测试台](../src/vcs/)
- **FSM 基线失去了独立留存入口。** 旧版 `vcs-coverage-baseline` 每次把未加 FSM 排除的报告和 per-case VDB 留在新目录，正式覆盖率则强制验 RTL 哈希及 URG 的 7 个 FSM、32/32 条有效转换。v2 默认关闭排除，复用并清理同一个覆盖率目录，需显式启用 `CUTE_VCS_FSM_EXCLUSIONS` 才执行两项检查。哈希清单和 EL 沿用历史规则，旧工作区的分析记录了它们与 MXFP4 RTL 的版本差异。旧版 RTL staging 还校验 coverage on/off pragma 数量相等，v2 仅检查至少一个 off。[VCS 文档](vcs.md#覆盖率) · [RTL staging](../cmake/CompileVcs.cmake#L42) · [报告生成](../cmake/MergeVcsCoverage.cmake)
- **部署方式是构建重写中的主动调整。** v2 以本机 `BACKEND=vcs` 和 CTest 取代旧 Make/SSH 包装，已覆盖构建、单例、并行回归、覆盖率以及两种 NEMU 模式。旧入口的远程 module 加载、独立编译/运行并行度、按工具链隔离的远程 Control SO 和 `fixdep` 构建没有对应自动化，randgen 的 VCS 批跑也改用预先构建的本地模拟器。旧 `make init` 和部分目录、编译器变量随 Make 接口简化移除，子模块仍可通过 Git 初始化。移除旧入口见提交 `b419487`。[v2 VCS 用法](vcs.md) · [randgen 用法](randgen.md)

## 常规用例和历史资料

- **普通回归由 57 个共享用例变为 55 个，6 个 VCS 专用用例全部保留。** `coverage_element_width_e4.json` 缺少对应副本。它实际用的是编码 3（e64）的 17×17 A/B/C 访存，v2 保留的 `coverage_true_e4_lsu.json` 用编码 7；旧 Golden 记录也指出前者超出了参考模型的行宽。`coverage_c_nonzero_tail.json` 已主动移入 `stimuli/repro/`，步长从 96 改为 128，并增加了写回及哨兵检查。`coverage_fp16_k128_destination0` 已按实际 K=32 更名，激励参数相同。[套件说明](cases.md) · [Golden 历史记录](history/nemu_golden_analysis.md#unsupported-cases)
- **四个保留用例另有实际激励变化。** `coverage_lsu_tail_transpose` 交换了 A/B 的长短维度并改了 B 步长，`coverage_same_bank_fill_pressure` 改了 B 步长及 C 加载行数，`coverage_true_e4_lsu` 加大了 C 读写步长，`task_controller_operation_classes` 补齐 LSU 和 MMA 参数并改变了部分旧默认值。其余 60 个已对应的 RTL JSON 只增加 `description`。这些变化可能影响复用旧覆盖率结果。[共享用例](../stimuli/cases/shared/) · [解析默认值](../src/core/sequence_format.cpp#L189)
- **历史和使用说明缺口。** v2 的分主题文档和用例 `description` 覆盖了常用命令与用例概要。旧 `README.md` 的完整 JSON v1/transport 字段示例、TestTop 端口约定和 C++ 扩展说明，`VCS_COVERAGE_ANALYSIS.md` 的覆盖率基线与审阅依据，以及 `bug_reports/` 下七份诊断仍无对应文档。旧 `repro/` 下的三个 HintQueue 复现、一个 K=16 卡死复现及日志也未迁入，`repro/sweep/` 的 24 例扫描、生成和重跑脚本及结果同样缺失。移除这些旧资料在重写提交 `693b700` 中有记录。[v2 用例说明](cases.md) · [v2 VCS 文档](vcs.md)

## 核查结果

核心库、两种后端的运行器、NEMU 适配器、工作负载及 Verilator LCOV 工具均有对应实现。旧 MXFP4 参考自测 8 项通过，并复算通过 v2 的 4 个现有用例。v2 randgen 自测 26 项通过，两个版本按四个内置 profile 生成的 125 个用例文件名和字节一致。VCS FSM 排除清单的静态自测通过。本次核查未运行 Verilator/VCS RTL 回归或真实 NEMU provider，仿真表现和当前 RTL 的 FSM 覆盖率仍待实测。
