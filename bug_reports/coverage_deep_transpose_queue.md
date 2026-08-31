# Bug Report — `coverage_deep_transpose_queue`

## 摘要

**与 `coverage_full_transpose` / `lsu_tail_transpose` / `tf32_transpose_exceptions` 同一根因**（multi-channel `MultiChannelsABMemLoader` 的 `group_size_reg` 生命周期 bug，Bug B）。A3 的转置 load（多通道 AML，128×128）在第一个 group 收敛后推进第二个 group 时卡死，仅发 33 个请求（应为 256）。A 未完成 → 任务窗口不空 → `task_busy` 永不回 0 → completion 的 `task_idle` 分支永不满足 → 超时。C++ signature（A=33、AML 多通道转置）与已用 RTL 钉死的 `full_transpose` 完全一致。

**与其它 Bug B case 的表现差异**：本 case 没有 compute/store 挡在 release 前面，`release 28` 在 cyc 10 就被处理并拉起 `msyncRd[28]`（`observed=0x10000000`，故失败信息里"observed=要求值"），但任务窗口因 A 不退休而始终非空（`task_busy=1`），completion 卡在 `task_idle` 而非 `release_seen`。**根因不变**。

- **分类**：RTL 功能 bug（A 路转置 load 的 group 流控）——**Bug B 的第 4 个已知触发 case**
- **严重性**：高
- **状态**：✅ **RTL 逐拍实锤**（`[AML] TransposeReq`=33、drain=1@beat31 —— 与 full_transpose 逐字段一致；高延迟 1024 不改变卡死点）；未修改 RTL（待授权）

## 环境

DUT `CUTE@v2r2a-verify` HEAD `7abdd42`，`CUTE_8Tops_128SCP`，`LoaderBridgeChannelConfig="A1BLCL1CS2"`；Mill 0.12.3 / Chisel 6.7.0 / firtool 1.56.1 / Verilator 5.048；`Matrix_MN=8`、`CMatrixRegNBanks=8`。精化日志：A=`AML=bridge(1resp)`（多通道），B=`BML=legacy(1resp)`，C-Load=`bridge`。

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
ctest --test-dir build/cmake -R '^sequence.coverage_deep_transpose_queue$' --output-on-failure
```
（超时 250000 周期，单跑约 1–2 分钟）

## 用例语义

`cases/coverage_deep_transpose_queue.json`：在 `memory_response_latency=1024`、`memory_response_source_delay=7` 的高延迟下，连续发起 3 个完整转置 load（A3 128×128 e8、B0 128×128 e8、C2 128×128 e32），然后 `release 28`。**无 compute、无 store**——纯 load 压力。目的：制造大量 outstanding TL 请求 + 跨 source 返回乱序，压深转置队列，覆盖排队/返回路由/drain。预期：3 个 load 全退休、250000 拍内 `0x10000000` 且任务 idle。

## 症状

```
completion condition for release mask 0x10000000 was not satisfied within 250000 cycles
(observed 0x10000000, task busy seen true, task busy now true)
```
注意 `observed=0x10000000`（= 要求值，release 已拉起），与其它 case 的 `observed=0x0` 不同——但 `task busy now true` 表明任务窗口没回 idle。

## 确认证据（C++ `CUTE_DEBUG_SEQ` signature）

- 4 条命令在 cyc 6–9 全被接受。
- **GET 按矩阵**：A(`0xda0000`)=**33**、B(`0xdb0000`)=256、C(`0xdc0000`)=1024，共 1313；matrix-data-in 1313（响应全收到）。
  - **A 只发了 33（应 256）→ A 的多通道 AML 转置 load 卡在 group 边界**（= Bug B signature，与 full_transpose 一致）。
  - B（legacy BML）256 全发完、C（CLoad）1024 全发完。
- `msyncRd[28]` 在 **cyc 10** 即拉起（`observed=0x10000000`，release 早发——因无 compute/store 阻挡）。
- `task_busy` 全程为 1，从未回 0（grep `task_busy=0` = 0 次）。
- 内存活动到 cyc ~10693 后停止（A 卡死后无新请求），随后静默到 25 万拍超时。

## 根因

**同 `coverage_full_transpose.md`**：`MultiChannelsAML.scala` 行 256/280/328 的 `group_size_reg` 生命周期——group 收敛时清 0，重装依赖 `transPipelineEmpty`，对齐管道排空时为假 → 第 2 个 group `active_group_size=0` → `transpose_group_can_issue=(req_cnt<0)=false` → 仅 1 请求混入后永久卡死。**高延迟（1024）不改变卡死点**（仍在第一个 group 边界 33 处），因 group_size_reg bug 与延迟无关。

## 本 case 的两层问题

1. **直接根因（Bug B）**：A 的 AML 转置 load 卡死 → 任务窗口不空 → `task_idle` 永不满足 → 超时。
2. **顺带观察（语义层，非本次失败根因）**：`release` 在 load 未完成时就拉起 `msyncRd`（cyc 10）。当前 CUTE 设计里 msync 似乎不等前置 load 完成（软件自测顺序）。这本身不导致本 case 失败（case 还查 `task_idle`），但语义上"release/fence 应等前置 op"值得跟师兄确认是否符合预期。

## 本 case 的实际测试意图未被覆盖

本 case 原本要压测**深转置队列 + 高延迟 + 跨 source 乱序**的 drain 行为，但 **A 在第一个 group 边界（33 请求）就卡死（Bug B）**，根本没机会把队列压深。**修 Bug B 后，本 case 才真正开始测深队列 drain**（届时若仍失败，将是队列深度/source 乱序相关的独立问题）。

## Bug B 触发条件汇总（4 个 case 已确认）

| Case | A 的 load | 迭代维 | release 表现 |
|---|---|---|---|
| `coverage_full_transpose` | 128×128 e8 转置 | 128 | observed=0x0（被 compute/store 挡）|
| `coverage_lsu_tail_transpose` | 17×128 e16 转置 | 128 | observed=0x0 |
| `coverage_tf32_transpose_exceptions` | 32×128 e32 转置 | 128 | observed=0x0 |
| `coverage_deep_transpose_queue`（本报告）| 128×128 e8 转置 | 128 | observed=0x10000000（无 compute/store 挡，早发）|

共同点：**A 走多通道 AML、load 迭代维 > 32**。`observed` 是 0x0 还是要求值，只取决于 release 前面有没有 compute/store 阻挡其发出，与根因无关。

## 建议修复

见 `coverage_full_transpose.md`（同一处修复 `group_size_reg` 生命周期即可同时解决这 4 个 case——**占 6 个失败的 2/3**）。修复后本 case：A 发完全部 256 请求 → 3 个 load 全退休 → 任务 idle → 真正开始压测深队列 drain。
