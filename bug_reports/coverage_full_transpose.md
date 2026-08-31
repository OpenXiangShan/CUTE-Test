# Bug Report — `coverage_full_transpose`

## 摘要

A 矩阵的转置 load（多通道 `MultiChannelsABMemLoader`）在**第一个 group 收敛、推进到第二个 group 时永久卡死**，只发出 33 个请求（应为 256）。根因是 `MultiChannelsAML.scala` 里 `group_size_reg` 的生命周期 bug：group 收敛时被清 0，但重新装载它的条件 `group_is_idle` 依赖 `transPipelineEmpty`，而转置对齐管道此时正忙于排空 → `active_group_size` 坍缩为 0 → 发射条件 `group_req_cnt < active_group_size` 恒假 → 第二个 group 仅混进 1 个请求即死锁。A 未完成 → MMA（需 A+B）不启动 → store 零写 → release 不发。

- **分类**：RTL 功能 bug（A 路转置 load 的 group 流控）
- **严重性**：高（多 group 转置 load 死锁，整条流水线不前进）
- **状态**：✅ **RTL 逐拍实锤**（`[AML] TransposeReq`=33、`TransposeResp` drain=1@beat31、新组仅 1 请求即卡）；✅ **VCS 交叉验证复现**（`make vcs-case`，同症状；`A tags [0:33, 1:256]` 直接显示 A 卡 33 / B 完成 256，A 握手 289、store 零写，与 Verilator 逐项吻合）；未修改 RTL（待授权）

## 环境

DUT `CUTE@v2r2a-verify` HEAD `7abdd42`，`CUTE_8Tops_128SCP`，`LoaderBridgeChannelConfig="A1BLCL1CS2"`；工具链 Mill 0.12.3 / Chisel 6.7.0 / firtool 1.56.1 / Verilator 5.048；几何常量 `Matrix_MN=8`、`CMatrixRegNBanks=8`（精化日志确认）。**A 走多通道 `AML=bridge(1resp)`、B 走 `BML=legacy(1resp)`**——两矩阵用**不同 loader 实现**。

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
ctest --test-dir build/cmake -R '^sequence.coverage_full_transpose$' --output-on-failure
```
调试时用 `CUTE_TEST_RTL_PRINTF=ON`（解除 `PRINTF_COND=0`）+ TestTop `Debug=CuteDebugParams.AllDebugOn` 重编，可拿到 `[AML] TransposeReq/Resp`、`[BML_TRANS_REQ]`、`[LocalMMU]` 逐拍日志。

## 用例语义

`cases/coverage_full_transpose.json`：load A（128×128 e8 转置）+ load B（128×128 e8 转置）+ mzero C + mma(i8 128×128×128) + store C（转置）+ release 23。完整 load→compute→转置 store 流程；无 `memory_expect`，只校验完成与 `release`。

## 症状

```
completion condition for release mask 0x800000 was not satisfied within 30000 cycles
(observed 0x0, task busy seen true, task busy now true)
```
- store **PUTF = 0**（一个写都没发）→ compute 根本没跑。

## 观测到的事实（RTL 逐请求日志）

1. **A 的 load（`[AML] TransposeReq`）只发了 33 个请求**：
   - k=0：m=0..31，共 32 个（`source=0,256,…,7936 = m×256`，**全部 distinct**，无 sourceId 问题）；
   - k=1：m=0，第 33 个（`source=16`）—— k-wrap 后第 1 个；
   - **之后再无 TransposeReq**。
2. **A 的响应（`[AML] TransposeResp`）33 个，与请求一一对应**：
   - beat 0..31（k=0 的 32 个），第 32 个 `beat=31 drain=1`（第一个 group 收敛、复位）；
   - beat=0（k=1 第 1 个响应，`drain=0`）后**再无响应**（因为不再发请求）；
   - `TransposeWorkingEnd` **从未出现**（load 永未完成）。
3. **B 的 load（`[BML_TRANS_REQ]`）256 个请求全发完**，地址覆盖 `0x610000..0x613fc0`，迭代 `largeN/kBeat/beat` 正常推进；其 allocated source ID 在 62/63 间循环（MMU 取最高空闲、仅 ~2 未决，**次要现象、非主因**）。
4. 转置对齐管道 `[AML_TRANS_ALIGN]` 在请求停发后仍排空到 time 401（数据在流，但 group 流控不让发新请求）。

## 根因（完全定位）

文件：`CUTE-verify/src/main/scala/MultiChannelsAML.scala`，`Is_FullLoad && Is_Transpose` 分支的 group 流控。

```scala
// 行 256
val group_is_idle = group_has_no_requests && transPipelineEmpty
// 行 257-262
val active_group_size = Mux(group_has_no_requests, current_group_size, group_size_reg)
val transpose_group_can_issue = Mux(group_is_idle, current_group_size =/= 0.U,
                                   group_req_cnt < active_group_size)
...
// 行 278-280（仅 group_is_idle 时重装 group_size_reg）
when(group_is_idle) { group_size_reg := current_group_size }
...
// 行 325-328（group 收敛时把 group_size_reg 清 0）
when(next_group_resp_cnt === active_group_size) {
    group_req_cnt := 0.U
    group_resp_cnt := 0.U
    group_size_reg := 0.U        // ← BUG 起点：清 0
}
```

机制（与"33 = 32 + 1"完全吻合）：
1. 第一个 group（k=0，32 请求）收齐 32 响应 → `drain=1` → 行 325-328 把 `group_req_cnt/group_resp_cnt/group_size_reg` 全清 0。
2. 新 group 的第 1 个请求（第 33 个）能发出：此刻 `group_has_no_requests=1` → `active_group_size = current_group_size = 32` → `0 < 32` 成立。但 `group_is_idle=0`（因 `transPipelineEmpty=0`，对齐管道正排空）→ **行 280 的 `group_size_reg := current_group_size` 不执行**，`group_size_reg` 仍为 0。
3. 发第 2 个请求（第 34 个）时：`group_has_no_requests=0` → `active_group_size = group_size_reg = 0` → `transpose_group_can_issue = (group_req_cnt=1 < 0) = false` → **永久卡死**。

即：**group 收敛后 `group_size_reg` 被清 0，而重新装载它依赖 `transPipelineEmpty`；只要对齐管道还在排空，新 group 的 `active_group_size` 就是 0，发射条件恒假，第二个 group 只能混进 1 个请求就死锁。**

## 为什么小尺寸/单 group 不暴露

只需要 **1 个 group**（请求总数 ≤ `ABMatrixRegEntryByteSize=32`）的 load 不发生 group 切换，不会触发。本 case A 的 M=128 → 需要 4 个 group → 在第 1→2 个 group 切换处卡死。故常规小矩阵通过，**大 M（多 group）转置 load 必死**。

## 与其它 case 的关系

- **主因（A 路 group 流控）** 是 multi-channel `MultiChannelsABMemLoader` 独有；legacy `BMemoryLoader`（B 路）256 请求正常完成，说明该 `group_size_reg` 生命周期 bug 是多通道 loader 特有。
- **已 RTL 实锤同一 bug 的 case 共 4 个**（均 A 走多通道 AML、load 迭代维 > 32）：`coverage_full_transpose`（本报告，128×128 e8）、`coverage_lsu_tail_transpose`（17×128 e16）、`coverage_tf32_transpose_exceptions`（32×128 e32）、`coverage_deep_transpose_queue`（128×128 e8 + 高延迟）。四者 `[AML] TransposeReq`=33、drain@beat31 逐字段一致——**修这一处 group_size_reg 可同时解决 4 个失败（占 6 个的 2/3）**。

## 建议修复方向（未实施）

`AGENTS.md` 规定未经授权不得改 RTL，以下仅建议：
- **核心（推荐）**：把重装条件从 `group_is_idle` 放宽为 `group_req_cnt === 0.U`（新 group 第一条请求前就重读 `current_group_size`，不等管道排空）。**不建议**用"行 328 不清 `group_size_reg`"的改法——那会保留上一组大小，对非均分组（如 M 非 32 整数倍的尾组）会错带尺寸、可能多发。
- 或解耦 `group_is_idle` 对 `transPipelineEmpty` 的依赖（group 就绪与管道排空是两件事）。
- 同步检查 `MultiChannelsABMemLoader` 里所有依赖 `active_group_size` 的判定。

## 验证修复

1. 重跑 `coverage_full_transpose`：A 应发完 256 个请求（4 个 group 全收敛），MMA 启动，store 发出全部写，`release 23` 在 3 万拍内拉起。
2. 回归其余含多通道 AML 转置 load 的 case。
3. 加边界回归：M ∈ {32, 33, 64, 65, 128}，确认 group 切换处不再卡死。
