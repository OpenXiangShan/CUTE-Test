# Bug Report — `coverage_tf32_transpose_exceptions`

## 摘要

**与 `coverage_full_transpose` / `coverage_lsu_tail_transpose` 同一根因**（multi-channel `MultiChannelsABMemLoader` 的 `group_size_reg` 生命周期 bug，Bug B）。A 的转置 load（多通道 AML，32×128 e32，迭代维 128 > 一个 group）在第一个 group 收敛后推进第二个 group 时永久卡死，仅发 33 个请求。A 未完成 → TF32 MMA 不启动 → store 零写 → release 不发。已 RTL 逐拍实锤：`[AML] TransposeReq`=33、`TransposeResp` drain=1@beat31，与 `full_transpose` 逐字段一致。

- **分类**：RTL 功能 bug（A 路转置 load 的 group 流控）——**Bug B 的第 3 个已知触发 case**
- **严重性**：高
- **状态**：✅ **RTL 逐拍实锤**（`[AML] TransposeReq`=33、`TransposeResp` drain=1@beat31、新组仅 1 请求即卡 —— 与 full_transpose 逐字段一致）；未修改 RTL（待授权）

## 环境

DUT `CUTE@v2r2a-verify` HEAD `7abdd42`，`CUTE_8Tops_128SCP`，`LoaderBridgeChannelConfig="A1BLCL1CS2"`；Mill 0.12.3 / Chisel 6.7.0 / firtool 1.56.1 / Verilator 5.048；`Matrix_MN=8`、`CMatrixRegNBanks=8`。精化日志：A=`AML=bridge(1resp)`（多通道），B=`BML=legacy(1resp)`。

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
ctest --test-dir build/cmake -R '^sequence.coverage_tf32_transpose_exceptions$' --output-on-failure
```

## 用例语义

`cases/coverage_tf32_transpose_exceptions.json`：
1. `load A`（target=a, 32×128, **e32(tf32)**, stride 512, addr 0x6a0000, **transpose=true**，统一正无穷）
2. `load B`（target=b, 128×32, e32, stride 128, addr 0x6b0000, transpose=true，统一 NaN）
3. `mzero C`（matrix 4）
4. `mma`（**tf32** `source_a_type=6`, m=128, n=128, k=32, dest=4, rounding_mode=3）
5. `store C`（128×128 e32, stride 512, addr 0x6c0000，非转置）
6. `release 25`

覆盖转置 LSU + TF32 Inf/NaN 异常传播。无 `memory_expect`，只校验完成与 `release`。

## 症状

```
completion condition for release mask 0x2000000 was not satisfied within 30000 cycles
(observed 0x0, task busy seen true, task busy now true)
```
- store **PUTF = 0**（compute 没跑）。

## 确认证据（C++ `CUTE_DEBUG_SEQ` signature，与 RTL 已验证的 full_transpose 一致）

- **GET 289**：A（AML，`useAllocId=0`）33 个**干净 distinct** sourceId（`0xe000,0xe800,…,0xf800` 等，= 第一个 group 32 + 第 2 group 1），**之后停发**；B（BML，`useAllocId=1`）256 个 allocated source ID 在 62/63 间循环（编码成 `0x80000000000001f9`/`0x...1f1`，各 128 次）。
- **matrix-data-in 289**：与 GET 一一对应（A 33 干净 + B 256 损坏）。
- **PUTF = 0**：store 零写。
- 最后活动 cyc 396，之后静默到 3 万拍超时。

此 signature 与 `coverage_full_transpose`（已用 RTL `[AML] TransposeReq` 钉死：33=32+1、drain=1@beat31、新组仅 1 请求即卡）**完全一致**，且 A 走同一 `MultiChannelsABMemLoader` 转置代码路径、迭代维 128 > `ABMatrixRegEntryByteSize=32`（多 group）。故判定为同一根因。

## 根因

**同 `coverage_full_transpose.md`**：`MultiChannelsAML.scala` 行 256/280/328 的 `group_size_reg` 生命周期——group 收敛时清 0，重装依赖 `transPipelineEmpty`，对齐管道排空时为假 → 第 2 个 group `active_group_size=0` → `transpose_group_can_issue=(req_cnt<0)=false` → 仅 1 请求混入后永久卡死 → A 不完成 → compute 阻塞。

## 本 case 的额外价值（tf32 专项）

本 case 原本是要覆盖 **TF32 Inf/NaN 异常传播**，但因 **load 阶段就卡死**（Bug B），compute 根本没机会跑——所以 TF32 异常路径目前**完全未被测到**。修 Bug B 后，本 case 才能真正去测 tf32 异常值处理（届时若仍有失败，将是 tf32 计算路径的独立问题）。

## Bug B 触发条件汇总（4 个 case 已确认）

| Case | A 的 load | 迭代维 | 是否多 group | 触发 Bug B |
|---|---|---|---|---|
| `coverage_full_transpose` | 128×128 e8 转置 | 128 | 是（4 group）| ✅ |
| `coverage_lsu_tail_transpose` | 17×128 e16 转置 | 128 | 是 | ✅ |
| `coverage_tf32_transpose_exceptions`（本报告）| 32×128 e32 转置 | 128 | 是 | ✅ |
| `coverage_deep_transpose_queue` | 128×128 e8 转置 | 128 | 是 | ✅ |

共同点：**A 走多通道 AML、且 load 迭代维 > 32**。元素宽度（e8/e16/e32）和另一维的大小不影响触发。

## 建议修复

见 `coverage_full_transpose.md`（同一处修复 `group_size_reg` 生命周期即可同时解决这 4 个 case）。修复后本 case 应：A 发完全部请求 → TF32 MMA 启动 → store 正常 → `release 25` 在 3 万拍内拉起；届时再评估 TF32 异常路径本身是否正确。
