# Bug Report — `coverage_c_nonzero_tail`

## 摘要

C 矩阵 store 路径在**列数 N 不是 `Per_LLC_Store_ReduceDim_Iter` 整数倍**时死锁。根因在 `MultiChannelsCMemLoader.BankStore` 的列扫复位条件（`MultiChannelsCML.scala:700`）：`Reduce` 寄存器只取 `Per` 的整数倍，永远无法等于 `N - Per`，导致行块迭代器 `Major_DIM_Iter` 永不推进，store 只写完第一个行块（行 0–7）后无法完成，任务不退休，`release` 永不发出。

- **分类**：RTL 功能 bug（非验证框架问题、非功能未实现）
- **严重性**：高（设计死锁，任务永不完成）
- **状态**：✅ **RTL 逐拍实锤**（C-store `WriteRequest.fire`：`Major_DIM_Iter` 22 次全为 0、`Reduce_DIM_Iter` = 0/16/32 越过 N=17、`Max_BlockTensor_Request_Reduce_DIM=17`、`Per=16` → 复位目标 1 不可达）；✅ **VCS 交叉验证复现**（`make vcs-case`，同症状；A 握手 78 = 34 GET + 44 PUTF、matrix 34，与 Verilator 逐项吻合）；未修改 RTL（待授权）

## 环境

| 项 | 值 |
|---|---|
| DUT 仓库 | `OpenXiangShan/CUTE` 分支 `v2r2a-verify`（HEAD `7abdd42 bump XSAICache`），检出路径 `/nfs/home/xiaokaiyuan/Project/CUTE-verify` |
| 验证框架 | `OpenXiangShan/CUTE-Test`，`/nfs/home/xiaokaiyuan/Project/CUTE-Test` |
| TestTop 配置 | `CUTE_8Tops_128SCP`；`LoaderBridgeChannelConfig = "A1BLCL1CS2"`（CStore = 2-resp bridge → 走 `MultiChannelsCMemLoader`）|
| 工具链 | Mill 0.12.3 · Chisel 6.7.0 · firtool(CIRCT) 1.56.1 · Verilator 5.048 · Java 21 |
| 几何常量（精化日志确认）| `Matrix_MN = 8`，`CMatrixRegNBanks = 8`，`CollectTimes = 2`（CMatrixReg entry = 32B，2 个凑 64B/拍）|

## 复现

```bash
cd /nfs/home/xiaokaiyuan/Project/CUTE-Test
# 方式 A：随全量回归跑（本 case 会失败）
make CUTE_PATH=/nfs/home/xiaokaiyuan/Project/CUTE-verify test
# 方式 B：单独跑这一个 case
ctest --test-dir build/cmake -R '^sequence.coverage_c_nonzero_tail$' --output-on-failure
# 方式 C（带调试时间线，见“调试手段”）
CUTE_DEBUG_SEQ=1 build/cmake/cute_sequence_runner \
  --case "$(pwd)/cases/coverage_c_nonzero_tail.json"
```

## 用例语义

`cases/coverage_c_nonzero_tail.json`：把一个 **17×17、32 位**、stride=96、非零混合字节载荷的 C 矩阵载入 2 号累加器，再原样存到 `0x4a0000`，最后 `release 19`。**无 `memory_expect`**——只校验“load+store+release 在 20000 拍内完成、`msyncRd[19]` 拉起、任务回 idle”，不校验存出数值。`17×17` 的行/列都不是硬件块宽（8）的整数倍，专门逼出尾处理问题。

## 症状

```
coverage_c_nonzero_tail.json: completion condition for release mask 0x80000 was not
satisfied within 20000 cycles (observed 0x0, task busy seen true, task busy now true)
```
- 运行时间 ≈ 7.4 s（2 万拍超时跑满）。
- `observed 0x0`：32 根 `msyncRd` 一根都没拉起。
- `task busy seen true / task busy now true`：任务曾活跃且**一直未回 idle**。

## 调试手段（已加，可复用）

在验证框架中加入了受环境变量 `CUTE_DEBUG_SEQ` 门控的事件级日志（默认关闭，不影响 ctest；位于 `src/sequence.cpp` 与 `src/memory_model.cpp`）：
- 每条 AMU 命令的 `SEND`/`ACCEPTED` 时刻；
- completion 等待期间 `task_busy`/`mrelease_valid`/`observed_mask` 的变化（每 1000 拍或跳变时打印）；
- 每个被 DUT 接受的 TileLink A 通道 beat：`cycle + opcode(GET/PUTF/PUTP) + addr + mask`；
- load 读响应路径 `matrix-data-in ACCEPTED`。

## 观测到的事实

1. **3 条命令（load / store / release）在 cycle 6/7/8 即被 TaskController 全部接受** → 命令派发正常。
2. **Load 完整完成**：34 个 `GET`，地址 `0x1a0000 .. 0x1a0640`（覆盖全部 17 行），34 个 `matrix-data-in` 响应一一对应。
3. **Store 只写了第一个行块就死锁**：
   - 44 个 `PUTF`，地址 `0x4a0000 .. 0x4a02e0`；
   - **最大写地址 `0x4a02e0`（偏移 736）< 第 8 行基址 `0x4a0300`（偏移 768）** → 行 8–16 **一个写都没有**；
   - 全部 `mask = 0xffffffff`（没有任何尾拍发出）；
   - cycle ≈ 100 后 A 通道彻底静默，直到 2 万拍超时。

## 根因

文件：`CUTE-verify/src/main/scala/MultiChannelsCML.scala`，`BankStore.mainLogic` 内 `WriteRequest.fire` 分支。

```scala
// 行 698-703
CurrentStore_BlockTensor_Reduce_DIM_Iter := CurrentStore_BlockTensor_Reduce_DIM_Iter + Per_LLC_Store_ReduceDim_Iter   // Reduce += Per
when(CurrentStore_BlockTensor_Reduce_DIM_Iter === Max_BlockTensor_Request_Reduce_DIM - Per_LLC_Store_ReduceDim_Iter){ // 行 700：BUG
    CurrentStore_BlockTensor_Reduce_DIM_Iter := 0.U
    CurrentStore_BlockTensor_Major_DIM_Iter  := CurrentStore_BlockTensor_Major_DIM_Iter + Matrix_MN.U                 // 推进行块
}
```

- `Per_LLC_Store_ReduceDim_Iter`（e32）= `outsideDataWidthByte / D_DataType = 64 / 4 = 16`（列/拍）；
- `Max_BlockTensor_Request_Reduce_DIM`（非转置）= `StoreMatrixRegTensor_N = N = 17`（列）；
- `Reduce` 每拍 `+= 16`，取值恒为 **0, 16, 32, 48, …**；
- 复位目标 = `N - Per = 17 - 16 = 1`；
- **`Reduce` 永远不可能等于 1** → 复位条件结构性不可达 → `Reduce` 永不复位 → **`Major_DIM_Iter` 永不推进（停在 0）**。

后果：8 个 bank 全部卡在 `Major=0`（写行 0–7），各自 `Reduce` 一路 `0→16→32→48…` 越界写（行 0 的 `0x4a0080/0x4a00c0…` 即此类越界拍），永远写不到行 8+，store 无法满足完成条件，死锁；`release 19` 不发。

## 为什么整块对齐的尺寸不暴露

当 **N 是 Per 的整数倍**（如 N=16）时，`N - Per` 也是 Per 的倍数，`Reduce` 能取到该值 → 正常复位 → `Major` 正常推进 → store 完成。故常规对齐尺寸通过，**一旦 N（或转置时的 M）非 Per 整数倍即死锁**。

## 关键参数（RTL 实锤确认）

本 case C-store 启动配置（实打实值）：`Max_Store_Memory_Time = 18`（= ⌊17×17×4/64⌋）、`Per_LLC_Store_ReduceDim_Iter = 16`、`Max_BlockTensor_Request_Reduce_DIM = 17`、`Matrix_MN = 8`。

## 建议修复方向（未实施）

`AGENTS.md` 规定未经授权不得修改 CUTE RTL，以下仅作建议：
1. 将行 700 的判定改为“越过边界即复位”，例如：
   ```scala
   when(CurrentStore_BlockTensor_Reduce_DIM_Iter + Per_LLC_Store_ReduceDim_Iter >= Max_BlockTensor_Request_Reduce_DIM){
       CurrentStore_BlockTensor_Reduce_DIM_Iter := 0.U
       CurrentStore_BlockTensor_Major_DIM_Iter  := CurrentStore_BlockTensor_Major_DIM_Iter + Matrix_MN.U
   }
   ```
   或将 `Max_BlockTensor_Request_Reduce_DIM` 向上取整到 `Per` 的倍数。
2. 全量检查该文件内所有 `=== Max - Per` 形式的迭代终止条件（同类隐患，逐一改为"越过边界即复位"）。

## 验证修复

1. 重跑 `coverage_c_nonzero_tail`，应通过（`msyncRd[19]` 在 2 万拍内拉起、任务回 idle）。
2. 增加边界回归：N（及 M）取 `{Per-1, Per, Per+1, 2·Per-1, 2·Per, 2·Per+1}` 组合，确认行/列边界与尾拍都正确收口、无越界写。
3. **补一个带 `memory_expect` 的 17×17 case**：本 case 无 `memory_expect`，只验"不卡死"、没验"存得对"。观测到当前所有写拍 `mask=0xffffffff`（无尾掩码），故修复死锁后，需专门校验尾列（col 16）的字节掩码是否正确。
