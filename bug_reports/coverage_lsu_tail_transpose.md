# Bug Report — `coverage_lsu_tail_transpose`

## 摘要

**与 `coverage_full_transpose` 同一根因**（multi-channel `MultiChannelsABMemLoader` 的 `group_size_reg` 生命周期 bug）。A 的转置 load（多通道 AML）在第一个 group 收敛、推进到第二个 group 时永久卡死，仅发 33 个请求（应为 ~160）。A 未完成 → MMA（需 A+B）不启动 → store 零写 → release 不发。已通过 RTL 逐请求日志确认 signature 与 `full_transpose` 完全一致。

- **分类**：RTL 功能 bug（A 路转置 load 的 group 流控）——**与 `coverage_full_transpose` 同根因，重复触发**
- **严重性**：高（多 group 转置 load 死锁）
- **状态**：✅ **RTL 逐拍实锤**（`[AML] TransposeReq`=33、drain=1@beat31 —— 与 full_transpose 逐字段一致）；未修改 RTL（待授权）

## 环境

DUT `CUTE@v2r2a-verify` HEAD `7abdd42`，`CUTE_8Tops_128SCP`，`LoaderBridgeChannelConfig="A1BLCL1CS2"`；Mill 0.12.3 / Chisel 6.7.0 / firtool 1.56.1 / Verilator 5.048；`Matrix_MN=8`、`CMatrixRegNBanks=8`。精化日志：A=`AML=bridge(1resp)`（多通道），B=`BML=legacy(1resp)`。

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
ctest --test-dir build/cmake -R '^sequence.coverage_lsu_tail_transpose$' --output-on-failure
```

## 用例语义

`cases/coverage_lsu_tail_transpose.json`：
1. `load A`（target=a, 17×128, **e16**, stride 256, addr 0x140000, **transpose=true**）
2. `load B`（target=b, 128×17, e16, stride 34, addr 0x240000, transpose=true）
3. `mzero C`（matrix 4）
4. `mma`（**fp16**, m=128, n=128, **k=17**, dest=4）— K 维带尾（17 非整块）
5. `store C`（target=acc, 128×128, e32, stride 512, addr 0x440000）— 非转置 store
6. `release 17`

覆盖 e16 转置 load 的 K/行列尾、A/B 两种相反形状、fp16 计算。无 `memory_expect`，只校验完成与 `release`。

## 症状

```
completion condition for release mask 0x20000 was not satisfied within 10000 cycles
(observed 0x0, task busy seen true, task busy now true)
```
- store **PUTF = 0**（一个写都没发）→ compute 没跑。

## 确认证据（RTL 逐请求日志，`AllDebugOn + RTL_PRINTF`）

`[AML] TransposeReq` 共 **33 个**：
```
m=0..31, k=0, group=0..31   （第 1 个 group，32 个请求，source=8192,8448,…,16128 = m×256+8192，全 tail=1）
m=32,   k=0, group=0        （第 2 个 group 第 1 个请求，source=8193）
↓ 之后再无 TransposeReq
```
`[AML] TransposeResp` 共 33 个：
```
beat=0..31 (第1组32个响应), 第32个 beat=31 drain=1   ← 第1组收敛、group_size_reg 被清 0
beat=0     (第2组第1个响应, drain=0)                 ← 之后无响应（不再发请求）
```
- `[BML_TRANS_REQ]` 128 个（B 的 load 全部发完）——B 正常。
- 与 `full_transpose` 的 signature **完全一致**（33 = 32+1，drain=1 @ beat31，新组仅 1 请求即卡）。

## 根因

**同 `coverage_full_transpose.md`**：`MultiChannelsAML.scala` 的 `group_size_reg` 生命周期——group 收敛时 `group_size_reg:=0`（行 328），重装条件 `group_is_idle` 依赖 `transPipelineEmpty`（行 256、280），对齐管道排空时为假 → 第 2 个 group `active_group_size = group_size_reg = 0`（行 257）→ `transpose_group_can_issue = (group_req_cnt < 0) = false`（行 258–262）→ 仅 1 个请求混入后永久卡死。

（本 case 第 33 个请求是 `m=32`、`full_transpose` 是 `m=0,k=1`——仅迭代变量在 group 边界处的取值不同，根因完全相同。）

## 与同 bug 的其它 case

本 case 与 `coverage_full_transpose` 同根因（AML `group_size_reg` 生命周期）。**触发条件（已 4 case 实锤验证）**：凡 A 路走多通道 AML 且 load 的迭代维 > 一个 group（> `ABMatrixRegEntryByteSize=32`）的转置 load，都会触发本 bug。已确认同 bug 的 4 个 case：`full_transpose`、`lsu_tail_transpose`（本报告）、`tf32_transpose_exceptions`、`deep_transpose_queue`——**修这一处可同时解决这 4 个**。

## 建议修复

见 `coverage_full_transpose.md`（同一处修复即可覆盖本 case）。修复后回归：A 应发完全部请求，MMA 启动，store 正常，`release 17` 在 1 万拍内拉起。
