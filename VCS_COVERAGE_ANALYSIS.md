# VCS 覆盖率未命中项审阅与补测方案

## 结论摘要

本报告的覆盖率数字来自 2026-07-31 的 [VCS URG 报告](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/dashboard.html>)，使用 VCS Q-2020.03-SP2；当时 `make CUTE_VCS_RUN_JOBS=8 vcs-coverage` 运行 `cases/` 和 `vcs/cases/` 中的全部 **62** 条 JSON，全部 `accepted`。2026-08-06 重新 elaboration 后 FSM policy 已按新模块名更新，但完整回归尚未重新建立本表的覆盖率基线。

当前覆盖范围严格为 `cute_vcs_tb.dut.cute`（`CUTEV2Top`）和 `cute_vcs_tb.dut.cute_tl`（`Cute2TL`）及各自完整子树。`TestTop`、`TLFragmenter`、`TLWidthWidget`、`Repeater`、VCS testbench 与其他集成/库 IP 不属于 CUTE 覆盖率，已从分子和分母排除。

coverage 编译还会将生成 RTL 复制到 `build/vcs/coverage/rtl/`，并在当前 RTL 的全部 159 个 `` `ifndef SYNTHESIS`` 块外添加成对的 `//VCS coverage off/on`。非综合 assertion、诊断输出和随机初始化辅助逻辑仍参与仿真，但不进入 line、condition、toggle 或 FSM 统计。URG 报告阶段还加载 [fsm_exclusions.el](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/fsm_exclusions.el>)，排除仅由运行时 reset 触发的 FSM 边和结构不可达的 active-to-init 边。

| 指标 | 历史 62-case CUTE 范围 | 命中 / 总数 |
| --- | ---: | ---: |
| instance/tree 总分 | 98.42% | - |
| line | 99.83% | 57063 / 57158 |
| condition | 97.45% | 21649 / 22216 |
| toggle | 96.38% | 4107853 / 4262130 |
| FSM | 100.00% | 32 / 32 |

上一版 elaboration 的同一 62-case、同一 CUTE 层级白名单在 exclusion 前为总分 79.03%、FSM 22.44%（891/3970）；其中 `Cute2TL.id_5_0` 这个组合 source-ID selector 单独占 3906 条候选边。该对象在 2026-08-06 的 RTL 中已不再被 VCS 识别为 FSM。旧 FSM policy 另排除 32 条运行时 reset 或结构不可达边；被排除对象中原有 859 条已命中，因此当时最终保留 32 条正常协议边且全部命中。更早在排除非综合代码前，总分为 78.83%、line 99.06%（57207/57752）；非综合过滤移除了 594 个 line point，其中 450 个原为未命中。此前文档中的 45/56/62-case `77.57%`、`78.77%`、`78.80%` 是**未过滤全 TestTop 集成层级**的历史快照，仅保留作补测过程追溯，不能与上表分数混用。

当前红点应分为四类。

| 分类 | 含义 | 处理原则 |
| --- | --- | --- |
| A. JSON-only 可达 | 配置交叉、矩阵形状、调度压力、数值输入不足 | 增加有功能 oracle 的定向用例 |
| B. 已由扩展 JSON/VCS 驱动可达 | A 回压、合法 D 延迟/跨源重排、matrix ingress | 使用 `transport` 和 `coverage_goals`，并保留目标自检 |
| C. 当前范围外或无合法正向激励 | TestTop / RocketChip TileLink IP、非 Get/Put opcode、LocalMMU scaling 端口、任意 D fault 字段 | 不计入本报告；只有另立库级验证范围时才处理 |
| D. 非正向覆盖目标 | 非综合 assertion/诊断代码、运行时 reset-only FSM 边、静态不可达 FSM 边、testbench 自身分支 | 非综合块已从 code coverage 排除；FSM 使用 checksum-bound waiver，其余使用 expected-fail 或 waiver |

不要为了把分数刷绿而发非法 TileLink response、force 内部状态，或故意触发 Chisel `$fatal`。这会污染正常回归，也不能证明功能正确。

本地 Verilator 回归原有的内部寄存器/FSM/FIFO 写入探针已移除，普通构建也不再为了稳定 `rootp` 成员名而启用 coverage instrumentation。C++ 测试现在只通过 `TestTop` 端口驱动 DUT，并由 CTest 守卫禁止重新引入 Verilator 内部头或 `rootp`/`__PVT__` 访问。历史本地 coverage 中由这些探针产生的命中不属于功能证据；本报告的 VCS 62-case 数据未运行这些本地 GoogleTest，因此数值不受此次清理影响。后续内部目标只能由合法外部 stimulus 触发，并用只读 bind/hierarchical monitor 自检。

## JSON-only 补测结果（历史 56-case）

本轮遵守“不修改 CUTE 代码和配置”的约束，累计保留 11 条定向 JSON。每条先通过远端 `vcs-case`，随后合并进全量 `vcs-coverage`；当时 56/56 个 VDB 均为 `accepted`。数值 case 的 `memory_expect` 在 completion/drain 后由 DPI 的 C++ Scoreboard 校验。

| JSON | 补测语义 | 单用例结果 | 覆盖率证据与边界 |
| --- | --- | --- | --- |
| [coverage_fp16_finite_destination0.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_fp16_finite_destination0.json>) | FP16 有限 normal，A=1、B=0、destination=0 | 6 条操作，452 cycle；首个 FP32 C 元素为 16.0 | 提供有限 normal 数据路径；不把合并 VDB 的变化归因给单一 case |
| [coverage_fp16_negative_infinity_destination0.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_fp16_negative_infinity_destination0.json>) | FP16 `-Inf`，A=1、B=0、destination=0 | 6 条操作，452 cycle；`memory_expect` 校验首个 FP32 C 元素为 `-Inf` | 证明数值结果，不只证明任务完成 |
| [coverage_tail_masks_1_2_4_7.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_tail_masks_1_2_4_7.json>) | A/B/C 的 1、2、4、7-byte 尾掩码 | 13 条操作，1329 cycle | TaskController 与 loader 的配置/toggle 进入最终 56-case 合并 VDB |
| [coverage_deep_transpose_queue.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_deep_transpose_queue.json>) | 1024-cycle response latency、source-dependent delay 与 A/B/C 长转置 | 4 条操作，43890 cycle | 已证明协议/调度完成；没有 Fill Table bind monitor，不能宣称已观测到 index 2/3 occupancy |
| [coverage_true_e4_lsu.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_true_e4_lsu.json>) | 真 e4 LSU：`element_width: 7`、A/B/C load 与 C store | 5 条操作，1666 cycle | 更正旧 `element_width: 3`（实际 e64）的误用，走到 e4 datatype 路径；不接 MMA，因为当前 TestTop 未启用 4-bit compute |
| [coverage_bf16_overflow.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_bf16_overflow.json>) | BF16 最大有限数乘 2 的溢出 | 6 条操作，452 cycle；首个 FP32 C 元素为 `+Inf` | 覆盖有限数溢出的 `_ResultSig_T_8` 分支 |
| [coverage_bf16_subnormal.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_bf16_subnormal.json>) | BF16 最小 subnormal 乘 1 并累加 | 6 条操作，452 cycle；首个 FP32 C 元素为 `2^-129` | 覆盖 FP32 subnormal 的 `_ResultSig_T_1` 分支 |
| [coverage_bf16_underflow_zero.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_bf16_underflow_zero.json>) | BF16 最小 subnormal 相乘并累加 | 6 条操作，452 cycle；首个 FP32 C 元素为 0 | 保留为 underflow-to-zero 功能 oracle；不能触达后级严格 `ShiftExp < -149` 真侧 |
| [coverage_fp16_high_address_destination0.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_fp16_high_address_destination0.json>) | 48-bit 高地址的已验证 FP16 C0 路径 | 6 条操作，452 cycle；首个 FP32 C 元素为 16.0 | 使 TaskController、CMemoryLoader 的地址相关 toggle 改善；总分按两位小数不变 |
| [coverage_fp16_k128_destination0.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_fp16_k128_destination0.json>) | FP16 K=128，覆盖第八个 reduction tile | 6 条操作，1380 cycle；首个 FP32 C 元素为 128.0 | 与下一条一起将总 Toggle 从 96.25% 升至 96.26%，TaskController Toggle 从 83.80% 升至 84.06% |
| [coverage_fp16_m9_destination0.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_fp16_m9_destination0.json>) | FP16 M=9，覆盖 partial-M 向上取整路径 | 6 条操作，486 cycle；首个 FP32 C 元素为 16.0 | 与 K=128 case 的合并增益见上一行；二者均通过功能 oracle |

实验性的真 e4 transpose LSU 交叉曾在 120000 cycle 后仍未达到 completion mask，已删除，未进入 56-case 回归；这不是有效的正向 JSON 激励。

56-case 快照中重点模块分数为：FReduceMACPipe4 97.74%（condition 96.15%，toggle 99.33%），TaskController 90.94%（toggle 84.06%），AMemoryLoader 80.25%（toggle 76.70%），BMemoryLoader 81.19%（toggle 80.10%），CMemoryLoader 84.01%（toggle 90.70%），CDataController 66.32%（toggle 79.06%）。这些是历史模块汇总，不应被解读为每条新 JSON 或框架用例的独立增量；当前 aggregate 指标见开头的 62-case 表。

### 2026-07-30 JSON-only 远程复验（框架扩展前）

在框架扩展前，未修改 CUTE RTL、顶层、VCS DPI 或配置地重新执行 `make vcs-test` 和 `make vcs-coverage`：56/56 条 JSON 均为 `accepted`，并从同一轮 per-case VDB 重合并 Git 已跟踪的 45 条 case 后与全部 56 条对照：

| 范围 | 45 条已跟踪 VDB | 全部 56 条 VDB | 变化 |
| --- | ---: | ---: | ---: |
| instance/tree 总分 | 77.57% | 78.77% | +1.20 |
| instance/tree line | 99.01% | 99.01% | +0.00 |
| instance/tree condition | 94.12% | 97.40% | +3.28 |
| instance/tree toggle | 96.22% | 96.26% | +0.04 |
| instance/tree FSM | 20.91% | 22.42% | +1.51 |
| definition 总分 | 75.75% | 76.35% | +0.60 |
| definition condition | 97.69% | 98.37% | +0.68 |
| definition toggle | 89.68% | 89.89% | +0.21 |

这次重合并直接证明增益来自新增的 11 条 JSON VDB，而非 RTL、编译选项或历史报告差异。可分别查看 [45-case dashboard](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report-tracked-45/dashboard.html>) 与当时的 56-case dashboard 快照。

### 2026-07-30 测试框架扩展与最终复验

在不修改 CUTE RTL、Chisel、TestTop 或其配置的前提下，测试框架新增了可选 JSON 字段；旧 JSON 未提供这些字段时，驱动路径和默认时序保持不变。

| 字段 / 能力 | 框架行为 | 实际通过的 VCS 用例 |
| --- | --- | --- |
| `transport.a_stalls` | 在指定的 A 请求前将 `a_ready` 保持低电平指定周期 | [coverage_transport_a_backpressure.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/cases/coverage_transport_a_backpressure.json>)，目标 `a_stalled` |
| `transport.responses` | 只对实际接受的 A 请求调整正常 D 的延迟；响应内容、opcode、source 仍由真实请求派生 | [coverage_transport_cross_source_reorder.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/cases/coverage_transport_cross_source_reorder.json>)，目标 `cross_source_reordered` |
| `transport.matrix_responses` | 对实际 Get 抑制同一请求的普通 D，按 `A.user.AmeIndex` 回传完整 source，并从 TLXbar 反向前缀解码 channel，驱动 64-byte matrix ingress payload 且保持 valid 到握手 | [coverage_transport_matrix_priority.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/cases/coverage_transport_matrix_priority.json>)，目标 `matrix_response_seen`、`matrix_response_raced`；另有 A/B/C payload sweep |
| `events.reset` | 在指定 A handshake 后拉运行时 reset，可取消未完成响应但保留 backing memory | [coverage_transport_runtime_reset.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/cases/coverage_transport_runtime_reset.json>)，目标 `runtime_reset_seen`、`reset_with_outstanding_seen` |

新增 6 条用例位于 `vcs/cases/`，由 VCS runner 与普通 `cases/` 一起发现；它们不进入本地 JSON runner，避免旧本地路径静默忽略 VCS 专用的外部端口刺激。2026-07-31 的 `make CUTE_VCS_RUN_JOBS=8 vcs-coverage` 先排除 staging RTL 中的非综合 coverage，再同时使用 VCS `-cm_hier`、URG `-hier` 白名单和 `-elfile` FSM policy；合并 62 个 per-case VDB 后得到 CUTE 范围总分 98.42%、line 99.83%、condition 97.45%、toggle 96.38%、FSM 100.00%（32/32）。`TestTop` 在层级页只作为无 coverage 值的父容器出现；`TLFragmenter`、`TLWidthWidget`、`Repeater` 及其 coverage 页均不存在。当时 62/62 条回归通过，日志中没有 `Fatal`、`ERROR`、exclusion checksum 告警或 coverage-goal 未命中。运行时 reset case 保留为框架鲁棒性检查，但其 active-to-idle transition 不属于正式 FSM 分母。

## 审阅方法与可追溯性

1. 以 URG 的 `modXX.html`/`modXX_lN.html` 红色行、条件和 toggle 为事实来源。
2. URG 行号映射到带 pragma 的 `build/vcs/coverage/rtl/<Module>.sv`；去掉 `//VCS coverage off/on` 行即可对应 `build/rtl/<Module>.sv`，firtool 保留的尾部 `// ...scala:L:C` locator 可直接映射回 Chisel。
3. 覆盖率不是逐条重复列出同一语义的 firtool 展开赋值。例如一个 Fill Table 的第 2/3 项会在多个 assignment、mux 和 bit toggle 中重复出现，下文将其归并为一个可验证的行为。

当前 RTL 由外部 Chisel 工作区生成：`/nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE`。该工作区的 `build.sc` 和 `src/test/scala/TestTop.scala` 存在未提交改动。因此，本报告对当前 `build/rtl` 和 VDB 有效；重新 elaboration 后，必须用同一映射流程复核行号和 waiver。

## 当前刺激的边界

`vcs/run_vcs.sh` 当前扫描 `cases/` 和 `vcs/cases/`，最终回归为 62 条 JSON；它不运行 [tests/cute_unit_test.cpp](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/tests/cute_unit_test.cpp>) 的本地单元测试。单元测试验证 parser 和 memory model，VCS 用例才构成端到端接口证据。

[vcs/cute_vcs_dpi.cpp](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/cute_vcs_dpi.cpp>) 现在支持可选的 A backpressure、基于真实 A handshake 的正常 D 延迟、matrix ingress 响应和运行时 reset。普通 D 仍由 [src/tilelink_memory.cpp](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/src/tilelink_memory.cpp>) 根据真实请求生成，且只允许合法的 `AccessAck` / `AccessAckData`；matrix response 的普通 D 会被显式抑制，防止同一 source 被完成两次。当前仍**不**表达 `denied`、`corrupt`、`sink`、任意伪造 D opcode/数据或任意内部状态 force；这些都不能拿来作为正常功能覆盖刺激。

### 2026-08-06 completion timeout 修正

`completion mask 0x80000 was not reached` 的复现不是 completion checker
误报。旧 TestTop manager 没有导出 `MatrixKey`/`AmeIndexKey`，验证内存又把
Get 当作普通 TileLink D data 返回；CUTE2TL 实际要求 load 数据经 matrix
ingress 返回。最初补接口时使用的 7-bit AmeIndex 仍会截断 LocalMMU
`RequestSourceID` 中的分配标记（包括 bit 60），使 loader 无法释放请求。

当前 TestTop/CUTE2TL 验证接口将 AmeIndex 和 matrix source 全程保留为
64 bit。backend-neutral Get 默认以 `A.user.AmeIndex` 和
`7 - (a_source >> 2)` 对应的 channel 回灌 matrix ingress；Put 仍由普通 D
返回 `AccessAck`。显式 `transport.responses` 可以让定向用例对某个 Get
走普通 D，显式 `transport.matrix_responses` 则覆盖 payload/delay 并抑制
该 Get 的普通 D。原有 62-case coverage 数字来自该修正之前，不能据此
声称新接口的覆盖率不变；修改后需重新执行 `make vcs-coverage` 才能更新
覆盖率结论。

接口修正后，`coverage_ab_load_compute_overlap` 已在 VCS 中完成 8 个操作，
4263 cycles 后通过；`coverage_transport_matrix_priority` 也命中 matrix
response/normal-D race 两项目标。`coverage_c_nonzero_tail` 仍复现
`0x80000` 超时，但增强诊断证明框架已经完整返回事务：34 个 C-read Get
均由 matrix ingress 握手，44 个 C-store A beat 组成 22 个 Put，22 个
tag=3 的 D acknowledgement 全部握手，最后一个 A/D AmeIndex 均为
`0x180b`。临时 RTL 层次探针进一步观测到 CML 已在 `store_end`，实际发出
和收到的 store 都是 22，而 `Max_Store_Memory_Time` 为 18；
`WriteResponseCountSum === Max_Store_Memory_Time` 因而永远为假。这是 CUTE
`MultiChannelsCML` 尾块完成计数缺陷，不应在验证框架里伪造 release 或
吞掉多余响应。建议 RTL 将完成条件改为收到的响应总数等于各 bank 实际
发出的 `TotalStoreSize` 总数，并对该 case 重新 elaboration/回归。

JSON 支持可选 `memory_expect`；VCS DPI 会在序列 completion 与 drain 后调用 C++ `Scoreboard` 比较最终内存。当前新增的 FP16/BF16 MMA/store 用例均已使用字节级 `memory_expect` 并通过。对于能建立确定性 oracle 的新增 MMA 或 store 用例，应继续使用它；复杂数值容差或全矩阵参考仍需要自定义 checker，不能仅以 `task_idle` 作为正确性判据。

基线中 `coverage_mma_config_threshold_00.json` 至 `_11.json` 在 parser 输出层完全等价：`_00` 仅省略了默认即为 `false` 的 `saturate`。现已收敛为一个 [coverage_mma_config_extremes.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_mma_config_extremes.json>)，保留原有的 TF32/BF16 高控制位代表场景，避免重复运行 11 次相同序列。

历史 56 case 合计 408 个操作：LSU 148（116 load、32 store，其中 17 个 transpose）、MMA 73、mzero 59、release 84、`raw_amu_ctrl` 44。62-case 最终集另增加 6 条接口定向用例。MMA 现已出现 A/B selector 0--3、destination 0--7、M=8/9/128、N=128、K=16/128 以及多种 K；因此“selector/destination 未覆盖”的旧结论已失效。当前 TestTop 的 CDataController 要求计算路径的 N=128，不能为刷 toggle 构造 N=1/17/31 等非法形状。44 条 `raw_amu_ctrl` 仍全部是 `op=3`，payload 仅有全 0 或全 1；在没有已审阅 ISA 编码前，不能把任意 raw payload 当作有效覆盖刺激。

## 需要补测的功能点

下表中的“现有 JSON”指不修改 VCS DPI/顶层参数时能否覆盖，`mod` 为 URG 模块页。

| 优先级 | URG / Chisel 对齐 | 未覆盖的真实语义 | 现有 JSON | 建议激励 / 验收 |
| --- | --- | --- | --- | --- |
| 已完成 | `mod30` Cute2TL；[CUTE2YGJK.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/CUTE2YGJK.scala:102>) | `matrix_data_in.valid` 相对普通 `tl_out.d` 的优先响应 mux，以及 source/data 位 | 已通过扩展 JSON | `coverage_transport_matrix_priority` 实测 matrix/normal D 同周期竞争；matrix payload sweep 覆盖 0/全 1 数据 |
| P0 | `mod6` FReduceMACPipe4；[FReducePE.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/cute-fpe/fpe/src/main/scala/top/FReducePE.scala:994>) | finite normal、`-Inf`、BF16 overflow、subnormal 与功能性 underflow-to-zero 已覆盖；仅余 `ShiftExp < -149` 真侧 | 否，当前合法 JSON 路径结构不可达 | `ShiftExp = (MaxExp - 511) - CLZ(ReduceRes) + 8`；C addend 使 `MaxExp >= 385`，且 `CLZ <= 31`，故最小仅为 -149，严格小于 -149 不可能。记录为当前配置 waiver，而非继续加数值 JSON |
| P1 | `mod31` AMemoryLoader；[AMemoryLoader.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/AMemoryLoader.scala:363>) | Fill Table 2/3 项被分配、填满、释放；transpose write address counter wrap；load quiesce/idle 收尾 | 仅部分 | 对同 bank 发至少 3--4 个未完成 coherent A read，脚本化 response burst/hold 使 occupancy 到 3/4；transpose 用足够 rows/cols 令 counter 全幅 wrap，再 drain 到 quiesce 与下一任务 idle |
| P1 | `mod24` BMemoryLoader；[BMemoryLoader.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/BMemoryLoader.scala:198>) | 与 A 对称：Fill Table 2/3、transpose counter wrap、load 返回 idle；另有 coherent source mux 的非 coherent 分支 | 仅部分 | B load 的同 bank 深队列 + transpose 长传输；如果 ISA 定义有合法 non-coherent 操作，加入一例并检查 source=0 语义，未定义则 waiver |
| P1 | `mod39` CMemoryLoader；[CMemoryLoader.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/CMemoryLoader.scala:193>) | C 的 Load/Store Fill Table 2/3，coherent source mux，收尾状态；真 e4 的 `D_DataType == 4` 已覆盖 | 仅部分 | C load 和 C store 分开覆盖并做最终 memory check；Fill Table 深度仍需要可观测 occupancy 或可控 response burst |
| P1 | `mod36` ADataController、`mod25` BDataController、`mod8` CDataController；[ADataController.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/ADataController.scala:64>)、[BDataController.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/BDataController.scala:59>)、[CDataController.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/CDataController.scala:88>) | calculate init/restart 和 `MatrixRegDataHoldReg`；C 的 post-op result transpose lane de-interleave 及 hold mux | 仅部分 | 分别制造“MatrixReg response 已到、合法下游 `ComputeGo/ready` 暂不接受”一拍以上的 stall，恢复后验证不丢/不重；C 额外覆盖 result/C post-op transpose false/true。不要强行违反源码的 ready/ComputeGo 断言 |
| P1 | `mod28` TaskController；[TaskController.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/TaskController.scala:444>) | 数据类型组合、tail byte-mask、transpose/post-op/repeat-row、8 slot dependency/read/complete mask 的组合缺口；大量高位 config toggle 未变 | 是 | 用替换掉的 threshold 用例建合法 cross：各启用类型、rounding/saturate、目标矩阵选择、tail 宽度 1/2/4/7、transpose 与 post-op；填满 8-slot window，构造非相邻生产者/消费者依赖并 release |
| P2 | `mod35` LocalMMU；[LocalMMU.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/LocalMMU.scala:20>) | `FirstRequestIndex` 从 5 wrap 到 0 的 round-robin 分支 | 取决于配置 | 启用 scaling-factor 端口时，让六路 requester 都持续请求，观察 5->0；若当前 elaboration 永远没有第 5 路 valid，则作为结构不可达 waiver |
| P2 | `mod30`、`mod31/24/39`、`mod28` | 高地址位、source ID 高位、wide data/config 位只出现常量值，造成 toggle 红点 | 部分 | 已以合法 48-bit 高地址验证一条 FP16 C0 路径并改善 TaskController/CMemoryLoader toggle；其余固定编码位记录为 waiver，不能用任意 raw payload 刷分 |

### 补测前（45-case）生成 RTL 红点归并快照

下面的 raw 数量和模块百分比来自新增四条 JSON 前的生成 SV / URG 快照，保留它们是为了追溯红点语义，而不是描述当前最终分数。当前分数见“本轮 JSON 补测结果”；它们也不应被误解为同等数量的独立测试场景。

| 模块 | 原始覆盖率与红点 | 去重后的功能缺口 | 明确排除/另行处理 |
| --- | --- | --- | --- |
| AMemoryLoader | line 94.96%，35/695 red；cond 99.33%；tgl 75.82%；FSM 50% | 30 条生成行归为四类：`s_load_init` 任务启动/重启、transpose 写地址计数终值/递增、Fill Table `[2]/[3]` 的 data/address/time、槽位 2/3 的 time mux | 4 条 assertion macro（源 467 附近）和 1 条 `$fwrite` |
| BMemoryLoader | line 95.70%，29/675 red；cond 98.94%；tgl 79.21%；FSM 50% | 28 条归为：任务进入 `s_load_init`、transpose 地址计数、Fill Table `[2]/[3]` data/address/time mux | 1 条 `$fwrite` |
| CMemoryLoader | line 96.76%，32/987 red；cond 97.86%；tgl 90.71%；Load/Store FSM 均 50% | 24 条归为 C-load/C-store 微任务启动和 load response Fill Table `[2]/[3]` 的 data/address/time/并发占用 | 两个 assertion site 展开的 8 条宏：load/store 配置互斥、load 类型 one-hot |
| ADataController | line 88.24%，8/68 red；cond 50%；tgl 65.87%；FSM 50% | config 接受时 arm `s_cal_init`，以及 MatrixReg 数据 hold/直通选择 | `ComputeGo === VectorA.ready` assertion 的 4 条宏 |
| BDataController | line 88.24%，8/68 red；cond 50%；tgl 65.87%；FSM 50% | 与 A 对称：`s_cal_init` arm 与 MatrixReg hold/直通选择 | `ComputeGo === VectorB.ready` assertion 的 4 条宏 |
| CDataController | line 86.21%，12/87 red；cond 50%（9/18）；tgl 78.99%；FSM 50% | `s_cal_init` arm、MatrixReg read hold；9 个 condition 实际是 8 路 ResultMatrix 打包布局 mux 的同一未测 post-op/transpose 模式加一个 read-hold mux | `ComputeGo === Matrix_C.ready`、N 维满矩阵 assertion 展开的 8 条宏 |
| FReduceMACPipe4 | cond 53.85%，12/26 red；tgl 99.33% | 12 个 condition 归为同一条 FP 输出归一化/打包选择链：zero/exception、NaN/正负 Inf 优先级、underflow/normal/overflow exponent 和 mantissa | 无；应由合法数值边界向量覆盖 |

Loader 的 `MReg_Fill_Table[2]/[3]`、其 `Addr/Time/IsTail/Free` 与 `Bank_Fill_Search_FIFO` 高位全为 `No` toggle，和上述 line miss 是同一个“队列从未真正达到深度 3/4”的证据。DataController 的 `ComputeGo`、Vector/Matrix ready、iterator 高位与 hold data 未完整翻转，也与 hold 场景缺失相互印证。

### P0-1：`matrix_ingress_priority_and_hold`

已完成。`coverage_transport_matrix_priority.json` 对第一个实际 Get 使用 128-cycle matrix response 延迟，并将第二个真实请求的正常 D 调到相邻周期，从而自检 `matrix_response_seen` 与 `matrix_response_raced`。框架从外部 TL A handshake 取得完整 `A.user.AmeIndex`，并按 `7 - (a_source >> 2)` 解码 TLXbar channel；该 Get 的普通 D 被抑制，64-byte matrix payload 会保持到 `matrix_ready`。`coverage_transport_matrix_payload_sweep.json` 与 `coverage_transport_ab_matrix_payload_sweep.json` 进一步对 C 与 A/B 路径使用 0/全 1 payload。

不能在 matrix response 后继续送同一请求的普通 D：matrix path 已清掉 `busy(source)`，后续普通 D 会触发 `assert(busy(...))`。这是正常协议序列的一部分，不能用 expected `$fatal` 来“覆盖”它。

### Cute2TL 外部接口时序

对 A ready 的独立协议覆盖已实现：`coverage_transport_a_backpressure.json` 在首笔请求前拉低 `a_ready` 四周期，并以 `a_stalled` 自检。正常 D 的延迟与跨 source 重排由 `coverage_transport_cross_source_reorder.json` 自检。注意：本 TestTop 在 A backpressure 时不满足“全部 A payload 位稳定”的额外假设；框架只验证真正发生的握手和之后的响应一致性，不把该非接口保证强行当作断言。

`TLFragmenter`、`TLWidthWidget` 和 `Repeater` 是 `TestTop` 下与 `cute_tl` 同级的 RocketChip TileLink IP，不属于本覆盖范围。它们不再列为补测点，也不会在当前 URG 报告中影响分数。

### P1：Loader 深队列与 Controller hold

本轮 [coverage_deep_transpose_queue.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/cases/coverage_deep_transpose_queue.json>) 已用 `memory_response_latency=1024` 和 `memory_response_source_delay=7` 跑通长转置，但把每笔 response 向后推并不保证 Fill Table 会在同一时刻积压到索引 2/3。下一轮新增 loader 压力 JSON 前，应在 DPI/RTL bind monitor 记录 `FillTableOccupancy`、每个 index 的 valid、bank 和 response source。覆盖达成条件必须写成“observed index 2/3 valid”，而不是“运行了一个名字叫 fill pressure 的 JSON”。

建议为 A、B、C 各建如下序列。

1. 选同 bank、不同 source 的 4 个 load，令请求先全部发出。
2. 用 response scheduler 延迟前两个、集中释放后两个，制造 backpressure/顺序竞争。
3. 检查 Fill Table `[2]`、`[3]` 先后写入和释放；再分别跑 non-transpose、transpose。
4. transpose 用能跨完整 counter 周期的 row/col/stride，直到 `transWriteAddrCnt` wrap；所有 response drain 后发下一任务，观测 quiesce 到 idle。
5. C store/MMA 场景还要检查最终 memory；不能只以 task_busy 清零为判据。

对于 DataController，使用合法下游 stall 将 read response 放进 hold register，再释放。A/B 应覆盖 calculate init/restart；C 还要覆盖 compute-result 路径的 transpose false/true。内部 force 或使 `ComputeGo` 与 ready 违反断言不是可接受的刺激。

### P1：计算、类型、tail 与任务窗口

本轮 FP16/BF16 数值用例均形成 `A/B load -> mzero -> MMA -> C store -> memory_expect` 的完整路径，已覆盖 finite normal、`-Inf`、BF16 overflow、BF16 subnormal、功能性 underflow-to-zero，以及 K=128 和 partial-M=9。后续若有新的合法 JSON-only 尝试，仍应形成真正发生的数据路径：A/B load -> mzero 或 C load -> MMA -> C store -> reference compare。建议的最小 cross 为：

| 维度 | 值/组合 |
| --- | --- |
| M/N/K | 当前集成的计算路径要求 N=128；已验证 M=8/9/128 与 K=16/128。后续只在 ISA/RTL 允许的 M、K 边界取值，不能用 N=1/17/31 等非法形状刷覆盖 |
| 矩阵/目标选择 | A/B selector 0--3 与 destination 0--7 已出现；后续 case 应以真实数据依赖或数值语义区分，而不是重复 selector 枚举 |
| 数据类型 | 所有启用的 int/FP8/FP16/BF16/TF32 组合；分别测试 signed/finite/special 值约束，并仅使用已确认合法的 rounding/saturate 编码 |
| tail/mask | 1、2、4、7 byte 尾部已覆盖；后续只补尚未出现的合法 bank/transpose/element-width 组合 |
| transpose/post-op | A/B/C load transpose false/true，C result/post-op transpose false/true，repeat-row/column 的合法组合 |
| scheduler | 8 个槽位同时占用，非相邻 dependency mask，blocked/unblocked、release 和不同 issue age |

FP 数据族不能只放 NaN 和 `+Inf`。本轮已补有限 normal、`-Inf`、BF16 subnormal、overflow 与功能性 underflow-to-zero，并对每一条保存最终 C bytes。`FReduceMACPipe4` 现为 25/26 个 condition；唯一余下的 `ShiftExp < -149` 真侧由当前 `MaxExp`/C addend 下界限制而结构不可达，不能再用不同数值模式解决。有限负值、相反符号相消为零、NaN 与 `+Inf` 优先级交叉仍可作为功能回归加强，但在没有目标 URG 红点和增益假设时不应无目的堆叠。

`raw_amu_ctrl` 目前 44 条操作均为 `op=3`，payload 只有全 0 或全 1；应先以 ISA 位定义审阅合法编码，才能做 one-hot、相邻双 bit、保留字段零值和合法组合的 decoder coverage。没有这一语义约束时，不应为了 toggle 直接新增 raw case。

## JSON-only 候选结论

当前 parser 已支持的 `lsu`、`mma`、`mzero`、`release`、memory initializer 和 `memory_expect` 已完成高置信度定向筛选和 VCS 验证。下表记录结果；“保留”同时要求功能 oracle 通过和合并 VDB 有可解释的覆盖收益。

| 候选 | 结果 | 结论 |
| --- | --- | --- |
| 真 e4 LSU，`element_width: 7` | 5 操作、1666 cycle 通过，并进入 56-case VDB | 保留。`Bundles.MSew.e4` 确为编码 7；旧 `element_width: 3` 是 e64 |
| BF16 overflow / subnormal / underflow-to-zero | 三条各 6 操作、452 cycle，通过 `memory_expect` | 保留。前两条使 FReduceMACPipe4 达到 25/26 condition；第三条保留为功能性 0 结果 oracle |
| 48-bit 高地址 FP16 C0 | 6 操作、452 cycle 通过 | 保留。改善 TaskController/CMemoryLoader toggle，虽未改变总分的两位小数 |
| FP16 K=128 与 M=9 | 分别 1380 / 486 cycle 通过 | 保留。两条合并后总 Toggle `96.25% -> 96.26%`、definition Toggle `89.87% -> 89.89%`、TaskController Toggle `83.80% -> 84.06%` |
| 真 e4 transpose LSU 交叉 | completion mask 在 120000 cycle 未达到 | 删除。当前配置下不能作为有效 VCS regression case，不能以超时 case 充数 |

本轮没有发现仍可由纯操作 JSON 高置信度、合法且可量化提升的未试点。唯一剩余 FReduce 条件是 `ShiftExp < -149` 的真侧；合法路径中 `ShiftExp` 下界正好是 -149，因此应列为结构不可达 waiver。测试框架已补足 `matrix_data_in`、`a_ready`、合法 D 延迟/跨源重排和一次带 outstanding response 的运行时 reset；仍不应盲试 `denied/corrupt/sink` 或任意伪造 D。C 的 post-op/transpose 配置在当前生成 TaskController 中被固定为 0，LocalMMU 的 5->0 wrap 需要当前关闭的 scaling 端口。Fill Table `[2]/[3]` 仍是可用 response 控制施压、但尚无法由现有框架单独证明 occupancy 的灰区：下一步应增加非侵入 bind monitor，而不是只加大尺寸 load。

## FSM coverage policy

| 模块族 | 保留的正常边 | 排除的边 | 原因 |
| --- | --- | --- | --- |
| A/B/C DataController | `h0->h1->h2->h3->h0` | reset-only `h1/h2->h0`；结构不可达 `h2/h3->h1` | 产品 workload 不执行中途 reset；配置只在 outer `state == idle` 时被接受 |
| MultiChannels A / legacy B MemoryLoader | `h0->h1`、`h1->h2`、`h2->h3/h4`、`h3->h4`、`h4->h0` | reset-only `h1/h2/h3->h0`；结构不可达 `h2/h3/h4->h1` | `h4->h0` 是正常完成，保留；其余 active-to-idle 只可能由 reset 产生 |
| MultiChannels C MemoryLoader Load/Store | `h0->h1->h2->h3->h0` | reset-only `h1/h2->h0`；结构不可达 `h2/h3->h1` | 与 DataController 相同，正常完成的 `h3->h0` 保留 |

上述 policy 在 URG 合并阶段应用，不改变 per-case VDB。当前排除 16 条 reset-only 边和 16 条结构不可达边，七个真实 FSM 保留 32 条正常 transition。Q-2020.03-SP2 对失效的 EL checksum 不报错，因此 runner 在编译前使用 [fsm_exclusions.sha256](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/fsm_exclusions.sha256>) 锁定六个相关 RTL 文件，并在报告后强制检查 7 个 FSM、32/32 条有效边。运行时 reset 支持和 `coverage_transport_runtime_reset` 可继续用于验证框架鲁棒性，但不再承担产品 FSM coverage 目标。重新 elaboration 后必须重新导出 full exclusion 模板并审阅 EL 和 SHA-256 manifest。

## 已排除的非正向功能覆盖点

| 模块/来源 | 典型 Chisel 位置 | 原因与处理 |
| --- | --- | --- |
| CUTEV2Top | [CUTETOP.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/CUTETOP.scala:307>)、327、373 | `ASSERT_VERBOSE_COND_`、`$error/$fatal` 包装继续参与仿真，但其 assertion `ALWAYS` 在 URG 中为灰色且 `Total=0` |
| TaskController | [TaskController.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/TaskController.scala:444>) 等 19 个 assertion site 的多实例展开 | 同上；可另建 expected-fail assertion suite，但不合并普通功能 VDB |
| CMatrixReg | [CMatrixReg.scala](</nfs-nvme/home/wangkaifan/ai/xsai-env/XSAI/CUTE/src/main/scala/CMatrixReg.scala:56>)、57、160、161 | 4 个 bank 中重复出现的断言失败包装已不再构成功能 line 分母 |
| `cute_vcs_tb` | [vcs/vcs_tb.sv](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/vcs_tb.sv:1>) | DPI import、plusarg fatal、test failure 分支是 testbench 自身，不代表 CUTE RTL |
| `array_ext` 等 memory macro | [metadata/seq_mems.json](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/rtl/metadata/seq_mems.json:1>) | 宏的 `RW0_en && RW0_wmode` 等泛化条件在每个实例重复；单独报告宏/工艺 wrapper 覆盖，勿与核心 Chisel 功能混算 |
| RocketChip Fragmenter 非 Get/Put opcode | `Fragmenter.scala` 的 opcode limit 选择 | CUTE2TL 不会生成这些事务，且当前 manager 不宣告支持；移到 RocketChip 库级直接 TL TB |
| FSM reset/unreachable | [fsm_exclusions.el](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/vcs/fsm_exclusions.el>) | 运行时 reset 不属于产品 workload；active-to-init 由状态约束不可达。仅在 URG 报告阶段从 FSM 分子和分母排除 |

VCS 编译仍不定义 `SYNTHESIS`，而是用 coverage pragma 仅关闭当前 159 个非综合块的 instrumentation。因此 assertion 和诊断行为没有被删掉，且不会污染正式功能覆盖率。若后续增加故意触发断言的 negative suite，仍应单独保存其 VDB，不与 `functional + protocol` 合并；结构不可达 FSM 等剩余 waiver 应保留 Chisel locator、理由、审阅人和 RTL hash。

## 推荐实现顺序与退出标准

1. **已完成：56-case JSON-only 补测。** finite normal、`-Inf`、tail 1/2/4/7、深延迟转置、真 e4 LSU、BF16 overflow/subnormal/underflow-to-zero、高地址、K=128 与 M=9 均已通过 `vcs-case` 和全量 `vcs-coverage`；数值 case 使用 `memory_expect`。
2. **已完成：62-case 外部接口定向回归。** A backpressure、跨 source reorder、matrix ingress/normal-D 竞争、A/B/C matrix payload 和带 outstanding response 的运行时 reset 均由扩展 JSON 和 coverage goal 实测通过。
3. **已完成：排除全部非综合 code coverage。** 当前 159 个 `` `ifndef SYNTHESIS`` 块继续执行但不计分；上一版 elaboration 的 62-case 远端回归通过，line 分母减少 594。
4. **已完成：定义产品 FSM policy。** 当前 policy 排除运行时 reset-only 和结构不可达边，目标有效 FSM 为 32/32；98.42% 是上一版 elaboration 的历史总分。
5. **停止无目标的 JSON 扩张。** 高置信度候选已验证，真 e4 transpose 已因 completion timeout 删除；FReduce 的最后一个条件在当前配置下结构不可达。后续 JSON 只有在先定义目标 URG point、功能 oracle 和预期 delta 时才加入。
6. **不要把 loader 压力当作已证明。** 对 Fill Table `[2]/[3]`，下一步先增加非侵入观测；已有 response 延迟/重排只能证明协议压力，不能替代 occupancy 证据。
7. **保持范围边界。** TestTop / RocketChip TileLink IP 已排除；LocalMMU scaling、任意 D error fields 等未配置接口仅在单独立项时处理，不能混入 CUTE 功能覆盖。
8. **收敛和可追溯性。** 新 JSON 需记录输入 pattern、期望结果、RTL hash 和覆盖率 delta；未产生有效增量的重复 case 应移除或合并，不用 raw 控制字盲目刷 toggle。

建议的闭环验收条件：

- 每个表中 A 类点有一个通过的最小 case、相应 URG point 从红变绿、并有行为检查；对于本文的候选项，单例 `vcs-case` 成功本身还不够，必须再看合并 VDB。
- 每个 B 类点必须有 coverage goal 或等价的行为检查；未支持的接口点明确列为 C 类缺口，不能误报“JSON 已覆盖”。
- 每个 C/D 类点有 waiver 或 expected-fail 归属；不能留在“待补测试”的普通清单里。
- 对重新生成的 RTL，重新导出 URG dashboard 和 mapping，确认 Chisel locator/RTL hash 没有漂移。

## 关键原始页索引

| 模块 | URG 页 | 主要类别 |
| --- | --- | --- |
| FReduceMACPipe4 | [mod6](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod6.html>) | FP finite/exception 条件 |
| CDataController | [mod8](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod8.html>) | C transpose、hold、FSM |
| BMemoryLoader | [mod24](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod24.html>) | 深 Fill Table、transpose |
| BDataController | [mod25](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod25.html>) | hold、FSM |
| TaskController | [mod28](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod28.html>) | config/mask/toggle/断言 |
| Cute2TL | [mod30](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod30.html>) | matrix ingress、source-ID selector |
| AMemoryLoader | [mod31](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod31.html>) | 深 Fill Table、transpose |
| LocalMMU | [mod35](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod35.html>) | round-robin wrap |
| ADataController | [mod36](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod36.html>) | hold、FSM |
| CMemoryLoader | [mod39](</nfs-nvme/home/wangkaifan/ai/xsai-env/cute-test/build/vcs/coverage/report/mod39.html>) | C load/store 深 Fill Table |
