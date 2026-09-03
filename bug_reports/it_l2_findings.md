# IT 环境发现记录：TestTopWithL2 首轮全量回归（2026-09-02）

## 结论速览

57 个旧用例在带 L2+CHI 的新 DUT（`TestTopWithL2`）上全量回归：

| 轮次 | 通过/总数 | 失败构成 |
|---|---|---|
| 第一轮（SN 模型只支持读/写 NoSnoop）| 30/63 | 29×SN 模型缺 opcode + 4×Bug B |
| 修复 SN 模型后（第二轮）| 31/63 | **32×completion 挂死**（opcode 错误清零）|

## 已确认的好消息

1. **3 个已知 RTL bug 全部在新 DUT 复现**（Bug B×4、Bug A×1、Bug C×1，signature 与老 DUT 一致）——CUTE 内部 bug 不受前置 L2 影响，符合预期。
2. **读路径（load）全通**：`int_mma` 的 1280 line 读（A128+B128+C1024）全部经 CHI 完成且数据正确（含奇校验）。
3. SN 模型补齐 L2 实际使用的完整 opcode 集后（权限类/CMO/WriteEvictOrEvict/合并式响应），协议层错误为零。

## 新问题：store 路径在 L2 处推进性停滞（未定位，下一步主线）

第二轮 32 个失败 = 老 6 个 bug case + **26 个新失败**，全部含 MMA/store 流量。

`coverage_int_mma` 深挖（CUTE_DEBUG_SEQ 全链路 trace）：
- 读：1280 line（= A+B+C 全量）✓ 全部完成
- store 阶段：L2 发出 **272 个 MakeUnique(0x0C)**，SN 全部回应 Comp（272↔272 逐条对应，最后一条 txn=1801 匹配）✓
- 之后：**tx_dat=0、WriteBack 类 opcode=0、请求流停止** → 任务挂死至超时
- tx_dat=0 本身合理（L2 容量 4096 line 装得下 store 区，无需写回）
- 对照 case `c_store_compute_overlap` 停在 **233**（≠272，非 16×MSHR 整数倍）→ **流量相关的推进性死锁**，不是固定资源池

**嫌疑方向**（按优先级）：
1. CUTE 的 C-store ↔ L2 的 TL 交互（xbar/GrantBuffer/MSHR 推进性，例如 Release/ReleaseAck 或 B/C 通道握手在特定交织下卡住）
2. L2 GrantBuffer 的 matrix 路径与 store 的相互反压
3. Cute2TL 客户端参数与 L2 manager 端的 TL-C 语义配合（TestTopWithL2 的 coreNode 支持 probe，cuteTl 侧待核）

**下一步**：打开 L2 侧 RTL 调试打印（`LogUtilsOptions` 目前在 TestTopWithL2 里全关）重新精化，抓 store 停滞那一拍的 L2 内部状态（MSHR/GrantBuffer/TL 通道）；必要时开 VCD 波形。

## P0 进展（2026-09-02 晚，双侧打印已开）

开 `YJPDebugEnable`+`YJPCMLDebugEnable`（CUTE 侧）与 `LogUtilsOptions(enableDebug=true)`（L2 侧）重精化后重跑 `int_mma`，时间线定案：

| 时刻 | 事件 |
|---|---|
| t≤3515 | L2 回出**最后一个 TL D 响应**（此后 D 通道静默）|
| t=3757 | CUTE 发出**第 607 个** store WriteRequest（同拍 CUTE2TL A 握手完成）|
| 之后 | 全链路（TL/CHI）静默至 30000 拍超时 |

账目与判定：
- CUTE store 共推 **607/1024** line 进 L2（A 握手全部成功）→ **CUTE 是受害者**（推到自己 outstanding 窗口满为止）
- L2 只消化 **272** 个 MakeUnique（SN 272 个 Comp 全部正确回应，无欠账）
- D 通道只回了 **64 个**写 AccessAck（+2560 拍读数据 = 2624 总 D）——**64 是个可疑的固定数**
- **判定：L2 内部推进性死锁**（收下 607 个 Put、消化 272、D 通道停摆），CUTE 侧被反压拖死
- coupledL2 源码中未发现显式 64 的信用池（grep sinkCredit/credit 无匹配），需波形确认卡死的具体队列/状态

**下一步（已就绪）**：当前 debug 版模型保留在 build-it；用 `CUTE_TEST_TRACE=ON` 重编一次，`wave_begin≈3400 / wave_end≈3800` 圈住停滞区间，VCD 里看 t=3515 前后 L2 的 MSHR/GrantBuffer/TL D 仲裁状态；或接 VCS 出 FSDB 用 Verdi 看。

## 本轮 SN 模型增量（已自测 18 断言全过）

- 权限/CMO 类 opcode：MakeUnique(0x0C)、CleanShared(0x08)、CleanInvalid(0x09)、MakeInvalid(0x0A) → 回 Comp；PCrdReturn(0x05) 静默接受
- 写类补充 WriteEvictOrEvict(0x42)；WriteBack/Clean/Evict 类默认**合并式 CompDBIDResp**（MSHR 响应表要求），NoSnoop/Unique 类保持 DBIDResp→数据→Comp 分离式
- 修复合并式下数据晚到的事务回收时序（先 grant 后数据，收齐才回收 DBID）
- 调试打印：`CUTE_DEBUG_SEQ=1` 时输出 CHI 请求（opcode/txn/addr）、响应（opcode/txn/dbid）、数据拍（dataID/校验）

## 新旧 DUT 对比表（63 项）

| 类别 | 数量 | 明细 |
|---|---|---|
| 两边都过 | 31 | 纯 load 类 + 框架自测 + policy 测试 |
| 两边都挂（=老 bug 复现）| 6 | full/lsu_tail/tf32/deep_transpose(BugB)、c_nonzero_tail(BugA)、fp16_m9(BugC) |
| 老过新挂（=本次新问题）| 26 | 全部含 MMA/store（int/fp8/fp16/bf16/tf32 全系、store overlap、e4_lsu 等）|
| 老挂新过 | 0 | — |

---

## P0 根因实锤（2026-09-03，VCD 波形分析，脚本直读）

**方法**：放弃 GUI，用 Python 直读 36MB `build-it/intmma.vcd`（`build-it/vcd_lastchange.py` + 窗口时序提取），对 l2 子树 53421 个信号做"最后变化时刻+终值"扫描，再对冻结窗口 #7420–7530 做逐拍事件提取。结论已完全定位到 RTL 行为级。

### 死锁链（VCD 实锤，8 个 slice 同 pattern、依次错开 4 个 VCD 单位）

```
PutFull(CUTE) → sinkA → putBuf(4项,存写数据) → mainPipe s2(读putBuf数据) → s3(分配MSHR)
                                        s3 卡死：a_mshrFull=1 → alloc 永不发出、任务不退出 s3
15/16 MSHR 被占用：各自 MakeUnique 已回 Comp、CompAck 已发(rcompack)，
                    卡在 pending_grant_valid=1 —— 等 mainPipe 接收 grant 任务
grant 任务必须过 mainPipe s1→s3 → 管道被 A 任务占住 → 永远进不来
→ MSHR 不释放 → a_mshrFull 永真 → 死锁闭环
→ putBuf 填满(4/4) → sinkA.io_a_ready=0 → CUTE store 停滞 → 用例超时
```

### 关键时间点（slices_0，其余 slice +4 依次）

- #7451 最后一个 grant D 任务（AccessAck）发出
- #7453–7457 倒数第二个 PutFull 正常分配——**第 15 个 MSHR 被占**，此后 `mshrCount=15`
- #7459–7461 最后一个 PutFull 挤进 s2（reqArb.block_A 反压晚了 2 拍没拦住）
- **#7463 该任务到 s3 后 `io_toMSHRCtl_mshr_alloc_s3_valid` 永远不再拉起**（alloc_ptr=b1111 指向唯一空闲的 15 号 MSHR）
- #7501 putBuf 4/4 满、freeMask=0000、a_ready=0；CHI 侧排空至 #7757（SN 零欠账，排除 SN 模型嫌疑）
- 终态：8×15=120 个 MSHR 卡在 pending_grant（`state_s_rcompack=1, pending_grant_valid=1, mp_grant_valid=1`），s4/s5 空、s2 空、reqBuf 有重试任务、TXDAT 窗口内全 0

### RTL 定位

1. **`XSAICache/src/main/scala/coupledL2/MSHRCtl.scala:111`**
   `a_mshrFull = pipeReqCount + mshrCount >= (mshrsAll-1).U` — 最后一个空闲 MSHR 不分配给 A 通道请求（有意设计）
2. **`XSAICache/src/main/scala/coupledL2/MainPipe.scala:313`**
   `alloc_s3_valid := task_s3.valid && !mshr_req_s3 && need_mshr_s3` — **a_mshrFull 时该任务无任何退出机制**：不分配、不退回 reqBuf、不放行 s3，整条 mainPipe 被单任务无限期占据
3. **`RequestArb.scala:158` 的 block_A 反压太晚**：只挡 s1 入口，挡不住已在 s2/s3 里的 A 任务

### 为什么 26+ 个 store 用例全挂 / "64"之谜

写事务前 64 个正常完成；之后 MSHR 占用常态逼近 15/16，CUTE 的 store 是成串突发 Put，必然有 PutFull 恰好在 a_mshrFull 边界挤进管道 → 触发死锁。竞态必然命中，非偶发。

### 修复建议（供 RTL 负责人参考，验证侧不改 RTL）

- 首选：`need_mshr_s3 && a_mshrFull` 时将 s3 任务退回 reqBuf（重试缓冲已存在，`io_toReqBuf_0/1` 端口在）并释放流水级，让 grant 任务过管道释放 MSHR
- 或：grant/mshr 任务在 mshrCount 高水位时对 sinkA 入口提高仲裁优先级（block_A 更早、更保守）
- 或：放宽 a_mshrFull（无 pending grant 任务时允许 A 用最后一个 MSHR）

### 复现/查看

- 波形：`build-it/intmma.vcd`（窗口 #6800–8000，病灶 #7420–7530）
- 脚本：`build-it/vcd_lastchange.py`（全信号终态扫描）、`build-it/lastchange_l2.txt`（l2 子树 53k 信号终态清单）
- Verdi 复核（可选）：nWave 打开 VCD 后跳 #7463，观察 slices_0 `mainPipe.io_toMSHRCtl_mshr_alloc_s3_valid` 拉低后不再拉起 + `mshrCtl.io_msInfo_*_valid` 15 个为 1
