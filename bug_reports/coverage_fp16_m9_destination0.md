# Bug Report — `coverage_fp16_m9_destination0`

## 摘要

C-store（`MultiChannelsCMemLoader.BankStore`）的写请求 **不被完成条件门控**：每个 bank 在 `TotalStoreSize` 达到应停值（8）时虽置了 `end:=true`，但 `WriteRequest.valid` 只跟随 StoreQueue、并不因 `end` 而停。当 M 非 `Matrix_MN(=8)` 整数倍（本 case M=9）时，scratchpad 读预算 `MaxIncStoreScpRequestSize`（按 `ceil(M/8)=2` 块算）**过量供给**，bank 继续写越过 TotalStoreSize=8（实测涨到 15）、越界写 row 9–15，越界数据撑满 StoreQueue → 触发 `stallRegRead` → 读写互相反压 → **卡死**（任务不退休、release 不发）。

- **分类**：RTL 功能 bug（C-store 写通路未按完成门控 + 非整块 M 读预算过量）
- **严重性**：高（store 越界写 + 死锁）
- **状态**：✅ **RTL 逐拍实锤**（BankStore `WriteRequest.fire`：`end:=true` 在 TotalStoreSize=8 触发，但 bank 0/1/2/4/5/6 继续写到 TotalStoreSize=15、`Major_DIM_Iter→8` 写到 row 15（越界 M=9）；`Max_Store_Memory_Time=72`、`MaxIncStoreScpRequestSize=32`）；✅ **VCS 交叉验证复现**（`make vcs-case`，同症状；`A tags [0:9,1:128,3:228]` = 9+128 load 与 228 store 写拍、`D tags [3:114]`，与 Verilator 逐项吻合）；未修改 RTL（待授权）

## 环境

DUT `CUTE@v2r2a-verify` HEAD `7abdd42`，`CUTE_8Tops_128SCP`；工具链 Mill 0.12.3 / Chisel 6.7.0 / firtool 1.56.1 / Verilator 5.048；`Matrix_MN=8`、`CMatrixRegNBanks=8`、`CollectTimes=2`。store 走 `CStore=bridge(2resp)` → `MultiChannelsCMemLoader`。

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
ctest --test-dir build/cmake -R '^sequence.coverage_fp16_m9_destination0$' --output-on-failure
```

## 用例语义

`cases/coverage_fp16_m9_destination0.json`：
1. `load A1`（target=a, 9×16, e16, stride 32，全 1）
2. `load B0`（target=b, 16×128, e16, stride 256，全 1）
3. `mzero C4`
4. `mma`（fp16, **m=9, n=128, k=16**, dest=0）— **M=9 奇数/非整块**
5. `store C0`（target=acc, matrix 0, **9×128 e32**, stride 512, addr 0xf60000，非转置）
6. `release 20`

**带 `memory_expect`**（0xf60000 = `[0,0,128,65]` = fp32 16.0）——本 case 会逐字节校验存出数据（但因 store 卡死、completion 未过，scoreboard 实际没跑到）。目的：验证 destination 选择号 0 + fp16 简单全 1 输入的可预测累加。

## 症状

```
completion condition for release mask 0x100000 was not satisfied within 120000 cycles
(observed 0x0, task busy seen true, task busy now true)
```
- 与前几个不同：**store 真的写了**（228 PUTF = 114 store-beat × 2，因 64B store beat 拆成 2 个 32B TL PutFull），但**越界多写后卡死**。

## 观测到的事实（RTL 逐请求日志）

C-store 启动配置（实打实值）：
```
MatrixRegTensor_M=09  MatrixRegTensor_N=80(128)
Max_Store_Memory_Time = 72        // 9*128*4/64，9 行的正确总量
MaxIncStoreScpRequestSize = 32    // 读预算，= ceil(9/8)=2 块 → 允许读 16 行
Per_LLC_Store_ReduceDim_Iter = 16
```
- `WriteRequest.fire` 共 **114** 个（应只 72）。
- `go StoreEnd`（`end:=true`）出现 **8 次**（每 bank 在 TotalStoreSize=8 时触发）。
- **但 bank 0/1/2/4/5/6 的 TotalStoreSize 继续涨到 15**（end 触发了却没停写）；bank 3/7 停在 8。
- `Major_DIM_Iter` 推进到 **8**（写到 row `Major+bank` ≤ 15），而 M=9 只有 row 0–8 → **越界写 row 9–15**。
- 末尾 `raise stallRegRead` + `WriteResponse CurrentCount=9` → 卡死。

## 根因（完全定位）

文件：`CUTE-verify/src/main/scala/MultiChannelsCML.scala`，`BankStore.mainLogic`。

```scala
// 行 676：WriteRequest.valid 只跟随 StoreQueue，不被 end/TotalStoreSize 门控
WriteRequest.valid := StoreQueue.io.deq.valid
...
// 行 710：end 仅用于状态转移(allWillEnd)，不停止本 bank 的写
when(TotalStoreSize === (Max_Store_Memory_Time / Matrix_MN.U - 1.U)) {   // 72/8-1 = 8
    end := true.B
}
// 行 738：读预算用 ceil(M/Matrix_MN) 块算 → M=9 时 =2 块(16行)，过量
MaxIncStoreScpRequestSize := M_Get_IteratorMax * Matrix_MN * StoreMatrixRegTensor_N * D_DataType / CMatrixReg_Total_Bandwidth
```

机制：
1. M=9 非 `Matrix_MN=8` 整数倍 → `M_Get_IteratorMax=ceil(9/8)=2` → `MaxIncStoreScpRequestSize=32` 允许读 **2 个完整行块（16 行）**的数据，而矩阵只有 9 行。
2. scratchpad 把这 16 行的数据喂进 StoreQueue；`WriteRequest.valid` 只看 StoreQueue 有没有数据、**不看 `end`** → 即便 TotalStoreSize 已到 8（`end:=true`），bank 继续把队列里越界的 row 9–15 数据写出去（TotalStoreSize 涨到 15）。
3. 越界写把多余数据灌入 StoreQueue → 队列撑满触发 `stallRegRead`（行 654，仅在 `mainLogic`/`s_store_working` 内置位）→ scratchpad 读停、写端亦被反压 → **读写循环反压、卡死**（RTL 末尾即 `raise stallRegRead` + `WriteResponse CurrentCount=9`），任务不退休、release 不发。

> **关于"卡在哪个状态"的诚实说明**：`stallRegRead` 只在 `s_store_working` 的 `mainLogic` 中置位、RTL 末尾出现它，证明卡死发生在 store 工作态的读写反压，**不是** s_store_end 退休计数不匹配（旧版报告那个说法无证据，已删）。要 100% 钉死卡死那一拍的 `memorystore_state` 取值，需补一条状态机 trace；目前"over-write → 反压卡死"已由 RTL 实锤，状态机精确停在点未额外 trace。

## 为什么整块 M 不暴露

M 为 `Matrix_MN=8` 整数倍时，`M_Get_IteratorMax = M/8`（恰好，无过量），读预算 = 实际需要，StoreQueue 不会多喂越界数据，故 `end` 触发时队列也恰好排空、看不出"写不被门控"。**只有 M 非 8 整数倍**（如 9）才把读预算过量供给、暴露写通路未门控的问题。

## 建议修复方向（未实施）

`AGENTS.md` 规定未授权不改 RTL，以下建议：
- **核心**：让 `WriteRequest.valid` 被 `!end`（或 `TotalStoreSize < Max_Store_Memory_Time/Matrix_MN`）门控（行 676），使每 bank 写够自己的份额即停，不再被 StoreQueue 里多余的越界数据驱动。
- 配套：`MaxIncStoreScpRequestSize`（行 738）对非整块 M 不应按 `ceil(M/8)` 整块过量供给——按真实 M 限制读预算，避免读出越界行。
- 全量检查 C-store 里所有"用 `M_Get_IteratorMax*Matrix_MN` 近似 M"的地方。

## 验证修复

1. 重跑 `coverage_fp16_m9_destination0`：store 应只写 72 beat（9 行）、`release 20` 在 12 万拍内拉起；且 `memory_expect`（0xf60000=fp32 16.0）能通过（真正校验到 fp16 m=9 destination0 的累加结果）。
2. 边界回归：M ∈ {8, 9, 15, 16, 17}，确认 store 不越界、不卡死。
