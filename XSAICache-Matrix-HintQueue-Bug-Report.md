# XSAICache Matrix AccessAckData / HintQueue 同步错误分析报告

## 1. 问题摘要

在 XSAI RTL 仿真中运行矩阵负载 `ame-gemm-i8tof32` 时，仿真在约 3.1 万 cycle 触发 `CustomL1Hint` 断言并停止：

```text
Assertion failed at CustomL1Hint_7.sv:217
Core-0 instrCnt = 1,201, cycleCnt = 31,095
at CustomL1Hint.scala:149 assert(enq_s3.ready || !enq_s3.valid)
```

断言表示 MainPipe s3 正在产生一个必须写入 HintQueue 的响应记录，但该 bank 的 HintQueue 已满，无法接收新记录。ChiselDB 显示，出错点为 bank 7、cycle 31096，队列深度已经达到 16。

根因不是 Matrix AccessAckData 不应进入 HintQueue，而是它的“真实返回”与 HintQueue 的“记账出队”使用了两个互相独立的握手通路：

- Matrix AccessAckData 的真实数据由 GrantBuffer 通过 `matrixDataOut` 返回 CUTE。
- 对应 HintQueue 项却按照普通 `l1Hint.ready` 出队。
- 多个 bank 的普通 L1 hint 需要按 client 仲裁，每个 client 每 cycle 最多接收一个 hint；`matrixDataOut` 则是逐 bank 的独立接口。
- 两个通路的带宽和 `fire` 时刻不同，导致 GrantBuffer 已经返回的数据与 HintQueue 中的对应记录逐渐失去同步，最终 HintQueue 堆满。

修复原则是：Matrix AccessAckData 仍然进入 HintQueue，但只有当该项到达队头且对应 `matrixDataOut.fire` 真实发生时才出队。

相关修复：

- commit: `6932416167a26ef9028bc544119e1d00038a3075`
- PR: <https://github.com/OpenXiangShan/XSAICache/pull/6>

## 2. 相关模块和正常设计约束

### 2.1 GrantBuffer

GrantBuffer 保存 MainPipe 产生的返回任务和数据。普通请求通过 TL-D 返回；当任务满足：

```scala
matrixTask && opcode === AccessAckData
```

时，GrantBuffer 将其送到独立的单拍 `matrixDataOut` 接口，而不是普通 TL-D 接口。

### 2.2 CustomL1Hint 和 HintQueue

CustomL1Hint 在主响应真正返回前维护一条与 GrantBuffer 响应顺序对应的 HintQueue。其作用不只是产生 `hasData=true` 的可见 L1 refill hint，还用于记录和约束经过 GrantBuffer 的响应次序。

因此，Matrix AccessAckData 虽然不需要向普通 L1 发出 refill hint，但仍必须进入 HintQueue。直接删除 Matrix AccessAckData 的入队记录会破坏 HintQueue 与 GrantBuffer 的顺序对应关系，不符合设计要求。

### 2.3 普通 hint 的仲裁限制

各 bank 的 `l1Hint` 在 CoupledL2 顶层按照 TileLink client/sourceId 范围进行仲裁：

```scala
assert(PopCount(fires) <= 1.U, "At most one hint per client may fire per cycle")
```

因此同一 client 下，即使多个 bank 同时有 hint，也只能选择一个 bank 的 hint fire。这个带宽限制适合普通 L1 hint，但不等价于逐 bank 并行的 `matrixDataOut` 返回能力。

## 3. 出错前的数据通路

修复前，两个事件互不约束：

```text
                         +--> matrixDataOut.fire --> CUTE
MainPipe --> GrantBuffer |
                         +--> actual response leaves GrantBuffer

MainPipe --> HintQueue --> global l1Hint arbitration --> HintQueue dequeue
```

Matrix AccessAckData 入队时已经将 `hasData` 设为 `false`，但这只会阻止产生可见的 `io.l2_hint.valid`，并不会改变以下行为：

```scala
hintQueue.io.deq.ready := io.l1Hint.ready && !RegNext(respWithDataFire, false.B)
io.l1Hint.valid := hintQueue.io.deq.valid && ...
```

也就是说，Matrix 项仍被当成普通 l1Hint 项参加 client/bank 仲裁，并依赖 `l1Hint.ready` 退休。`hasData=false` 不是“绕过 l1Hint 通路”，只是“发出一个不携带 refill-data 含义的 hint 记录”。

## 4. 根因分析

### 4.1 直接原因

HintQueue 的 Matrix 项出队条件选错了。它应当跟随对应的真实 Matrix 返回事件 `matrixDataOut.fire`，而不是普通 `l1Hint.ready`。

### 4.2 队列为什么会堆满

在多 bank 矩阵流量下：

1. 多个 bank 可以连续产生 Matrix AccessAckData。
2. 每个响应都会在相应 bank 的 HintQueue 中入队。
3. 真实 Matrix 数据经各 bank 的 `matrixDataOut` 返回。
4. HintQueue 中的 Matrix 项却要等待共享的、按 client 仲裁的普通 l1Hint 通路。
5. Matrix 项的平均入队速度可以持续高于其错误出队通路的服务速度。
6. 队列占用逐步增加到 `mshrsAll = 16`，新的 s3 项无法入队，触发保护断言。

### 4.3 为什么改成八通道有时看起来能运行更久

改变 CUTE 通道数会改变 sourceId、bank 访问分布和返回流量的瞬时压力，可能延迟或暂时避开某个 bank 的队列溢出。但是它没有建立 `matrixDataOut.fire` 与 HintQueue 出队之间的对应关系，所以不是语义上的修复。

同理，“client 数小于 bank 数”会放大普通 hint 仲裁压力，但它不是根因。根因是让 Matrix 项通过了不属于它的普通 l1Hint 退休通路。

## 5. Debug 方法

### 5.1 固定最小复现条件

首先关闭 Matrix 预取，只保留矩阵访存和返回路径。这样可以证明断言不是预取器发包或预取队列导致的。

复现日志：

```text
/tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.log
```

对应 ChiselDB：

```text
/tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.db
```

### 5.2 从第一个有效断言反向定位

日志末尾的关键断言为：

```scala
assert(enq_s3.ready || !enq_s3.valid)
```

该断言不是说 s3 请求本身非法，而是说明设计假设“HintQueue 永远不会阻塞 s3”已经被打破。排查重点因此应放在：

- 哪个 bank 满了；
- 入队的任务类型是什么；
- 出队为什么跟不上；
- HintQueue 的入队、出队是否与 GrantBuffer 的真实返回一一对应。

### 5.3 给 HintQueue 和 MainPipe 增加 ChiselDB

调试版增加了两张表：

- `L2CustomL1HintTrace`：记录每个 bank 的 queue count/full、s1/s3 入队、队头、l1Hint valid/ready/fire 和阻塞状态。
- `L2MainPipeTrace`：记录 MainPipe 的 opcode、response opcode、sourceId、matrixTask、是否走 GrantBuffer 等信息。

建议至少记录以下字段：

```text
BANK, CYCLE, QUEUECOUNT, QUEUEFULL
S3VALID, S3READY, S3FIRE, S3OPCODE, S3SOURCE, S3MATRIXTASK
QUEUEENQVALID, QUEUEENQREADY, QUEUEENQFIRE
QUEUEDEQVALID, QUEUEDEQREADY, QUEUEDEQFIRE
L1HINTVALID, L1HINTREADY, L1HINTFIRE
MATRIXDATAOUTREADY, MATRIXDATAOUTFIRE
```

查看表结构：

```sh
sqlite3 /tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.db '.tables'
sqlite3 /tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.db \
  '.schema L2CustomL1HintTrace'
```

按 bank 查找溢出位置：

```sh
sqlite3 -header -column /tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.db '
SELECT BANK,
       MAX(QUEUECOUNT) AS max_queue,
       SUM(S3BLOCKED) AS blocked_rows,
       SUM(QUEUEENQFIRE) AS enq,
       SUM(QUEUEDEQFIRE) AS deq
FROM L2CustomL1HintTrace
GROUP BY BANK
ORDER BY BANK;'
```

实测结果只有 bank 7 出现阻塞：

| Bank | 最大队列占用 | S3 阻塞次数 | 入队 | 出队 |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 12 | 0 | 1209 | 1209 |
| 1 | 14 | 0 | 1197 | 1197 |
| 2 | 13 | 0 | 1206 | 1206 |
| 3 | 13 | 0 | 1201 | 1201 |
| 4 | 13 | 0 | 1233 | 1229 |
| 5 | 12 | 0 | 1233 | 1226 |
| 6 | 12 | 0 | 1233 | 1222 |
| 7 | 16 | 1 | 1232 | 1217 |

查看出错前的窗口：

```sh
sqlite3 -header -column /tmp/xsai-ame-gemm-i8tof32-hintdiag-1ch-off.db '
SELECT CYCLE, BANK, QUEUECOUNT, QUEUEFULL,
       S3VALID, S3READY, S3OPCODE, S3SOURCE, S3MATRIXTASK,
       QUEUEENQFIRE, QUEUEDEQFIRE,
       L1HINTVALID, L1HINTREADY, L1HINTFIRE,
       S3BLOCKED
FROM L2CustomL1HintTrace
WHERE BANK = 7 AND CYCLE BETWEEN 31081 AND 31096
ORDER BY CYCLE;'
```

关键变化为：

```text
cycle 31081: queueCount = 4
cycle 31095: queueCount = 15
cycle 31096: queueCount = 16, queueFull = 1,
             s3Valid = 1, s3Ready = 0, s3Blocked = 1,
             s3MatrixTask = 1, s3Opcode = AccessAckData
```

### 5.4 对照 GrantBuffer 的真实返回通路

代码检查显示 GrantBuffer 对 Matrix AccessAckData 使用：

```scala
grantQueue.io.deq.ready := io.matrixDataOut.get.ready && !grantBufValid
io.matrixDataOut.get.valid := deqValid && routeMatrix
```

而旧 HintQueue 使用 `io.l1Hint.ready` 出队。由此可以直接证明，两边没有共享同一个 completion event。

### 5.5 用守恒关系验证修复

修复后应检查每个 bank 是否满足：

```text
Matrix HintQueue enqueue
= matrixDataOut.fire
= Matrix HintQueue dequeue
```

查询示例：

```sh
sqlite3 -header -column /tmp/xsai-ame-gemm-i8tof32-hintfix-gated-off.db '
SELECT BANK,
       SUM(QUEUEENQFIRE AND QUEUEENQISMATRIXDATA) AS matrix_enq,
       SUM(MATRIXDATAOUTFIRE) AS matrix_out,
       SUM(QUEUEDEQFIRE AND QUEUEDEQISMATRIXDATA) AS matrix_deq,
       MAX(QUEUECOUNT) AS max_queue,
       SUM(S3BLOCKED) AS blocked
FROM L2CustomL1HintTrace
GROUP BY BANK
ORDER BY BANK;'
```

在 4-tile 回归中，每个 bank 均得到：

```text
matrix_enq = matrix_out = matrix_deq = 2560
blocked = 0
```

八个 bank 合计 20480 条 Matrix AccessAckData，入队、实际返回和出队完全守恒。

## 6. 修复方案

### 6.1 标记 Matrix 队列项

在 `HintQueueEntry` 中增加：

```scala
val isMatrixData = Bool()
```

在 s1 和 s3 生成 AccessAckData 记录时，根据 `matrixTask` 设置该标记。

### 6.2 Matrix 项不再走普通 l1Hint 输出

```scala
io.l1Hint.valid := hintQueue.io.deq.valid &&
  !hintQueue.io.deq.bits.isMatrixData && ...
```

这不是把 Matrix 项移出 HintQueue，而是避免把它错误地送入普通 L1 hint 仲裁器。

### 6.3 绑定 HintQueue 队头和 matrixDataOut

当 HintQueue 队头是 Matrix 项时，向 Slice 输出 `matrixDataOutHintReady`。Slice 只有在该条件成立时才允许 GrantBuffer 的 Matrix 返回握手：

```scala
matrixDataOut.valid := grantMatrixDataOut.valid && hintReady
grantMatrixDataOut.ready := matrixDataOut.ready && hintReady
```

Matrix 项的 HintQueue 出队条件改为：

```scala
hintQueue.io.deq.ready := Mux(
  deqIsMatrixData,
  matrixDataOutFire,
  normalHintReady
)
```

修复后的时序关系为：

```text
HintQueue head is Matrix
          |
          v
matrixDataOutHintReady
          |
          v
GrantBuffer matrixDataOut.fire
          |
          +--> Matrix data returned to CUTE
          +--> matching HintQueue entry dequeued in the same event
```

### 6.4 增加一致性断言

```scala
when(matrixDataOutFire) {
  assert(deqIsMatrixData,
    "MatrixDataOut fired without a matching Matrix AccessAckData hint entry")
}
```

该断言可以在以后修改 GrantBuffer、HintQueue 或 Matrix 返回路径时及时发现再次失配。

## 7. 验证结果

### 7.1 构建验证

以下命令通过：

```sh
make compile
make test-top-matrix \
  WITH_CHISELDB=0 WITH_TLLOG=0 \
  NUM_CORE=1 NUM_M_AGENT=1 NUM_SLICE=8
git diff --check
```

### 7.2 RTL 工作负载回归

| 工作负载 | 配置 | 结果 | Core cycles |
| --- | --- | --- | ---: |
| `ame-gemm-i8tof32` 4-tile | 预取关闭 | HIT GOOD TRAP，无 HintQueue 断言 | 74732 |
| `ame-gemm-i8tof32` 4-tile | 预取开启 | HIT GOOD TRAP，无 HintQueue 断言 | 74732 |
| `xiangshan_mul_full` 串行版 | 预取关闭 | HIT GOOD TRAP，无 HintQueue 断言 | 35588 |
| `xiangshan_mul_full` 串行版 | 预取开启 | HIT GOOD TRAP，无 HintQueue 断言 | 35108 |

对应日志：

```text
/tmp/xsai-ame-gemm-i8tof32-hintfix-gated-off.log
/tmp/xsai-ame-gemm-i8tof32-hintfix-gated-on.log
/tmp/xsai-xiangshan-mul-serial-hintfix-gated-off.log
/tmp/xsai-xiangshan-mul-serial-hintfix-gated-on.log
```

### 7.3 守恒检查

4-tile 负载：每 bank 2560 条，八 bank 共 20480 条，`matrix_enq = matrix_out = matrix_deq`，`blocked = 0`。

串行负载：每 bank 1024 条，八 bank 共 8192 条，`matrix_enq = matrix_out = matrix_deq`，`blocked = 0`。

这些结果证明修复后 HintQueue 不只是“不再报错”，而且其 Matrix 项与 GrantBuffer 的真实 Matrix 返回保持了一一对应。

## 8. 结论

本问题是一个旁路返回接口引入后的完成事件不一致问题。Matrix AccessAckData 虽然绕过普通 TL-D/L1 hint 返回通路，但仍属于 GrantBuffer 主响应序列，因此必须保留 HintQueue 记账；同时，它又不能依赖普通 l1Hint 仲裁退休。

最终修复没有删除 Matrix AccessAckData 的 HintQueue 项，而是将该项的退休事件绑定到真实的 `matrixDataOut.fire`。这同时满足了“所有经过 GrantBuffer 的请求都进入 HintQueue”的设计原则，以及“HintQueue 与实际主流水线返回严格同步”的正确性要求。
