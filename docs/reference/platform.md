# CUTE-TEST 平台核心组件简介

> 请先阅读 [JSON 用例](cases.md) 文档，熟悉各字段的作用；并且对硬件模块的接口有一定了解。

## 执行、完成与超时

1. **发出命令**：运行器预加载 `memory_init`，复位一次，再按顺序发出命令。每条 AMU 命令保持有效直至 DUT 握手接收。`command_timeout` 限制单条命令等待接收的周期数，默认为 `64`。命令之间不自动复位，也无需等待前一任务执行完毕。
2. **等待完成**：所有命令被接收后，若有 `completion`，运行器等待累计的 `mrelease` 包含 `release_mask` 指定的全部位。必填的 `release_mask` 是非零的 32 位掩码，`timeout` 是正数，表示最多等待多少周期。`task_idle` 默认 `true`，要求先观测到忙，再回到空闲，避免仅凭提前出现的释放信号结束用例。
3. **排空**：条件一满足就继续运行 `drain_cycles` 个周期。有 `completion` 时默认排空 `0` 周期，省略 `completion` 时在最后一条命令被接收后直接排空，默认 `128` 周期。
4. **检查结果**：排空后检查 `expect_release_mask` 和 `memory_expect`。`expect_release_mask` 只检查累计掩码是否包含指定位，不会延长等待。需要等待写回时应使用 `completion`。

## 内存与响应时序

- `memory_init` 是初始化条目数组。每项指定 `address`，再选 `bytes` 或 `pattern` 加 `size`。非空 `pattern` 会循环填充到恰好 `size` 字节，每项可展开 `1` 字节至 `16 MiB`。字节值范围为 `0..255`。
- `memory_expect` 的每项包含 `address` 和非空 `bytes` 数组。两个后端都逐字节检查最终内容，报告每个不匹配区域内首个差异的偏移、期望值和实际值。可用 [NEMU Golden](nemu.md) 补充所有存储行的检查。只等到任务结束并不能证明数值正确。

### TestTop：TileLink

默认序列中，`slave_port_0` 每拍传输 32 字节，A 通道在复位后保持就绪。Get 经矩阵入口返回 64 字节数据；PutFull 和 PutPartial 在最后一拍后经 D 通道返回一次 `AccessAck`。未初始化的稀疏内存读为零。

`memory_response_latency` 和 `memory_response_source_delay` 均默认为 `0`，范围为 `0..1000000`。默认响应延迟按 `memory_response_latency + a_source × memory_response_source_delay` 计算。增大前者可积累在途请求；增大后者可使不同源的响应重排，同时保持同源顺序。参见 [int_mma.json](../../stimuli/cases/shared/int_mma.json)。逐请求指定延迟、矩阵数据或复位见 [VCS 专用激励](vcs.md#专用激励)。

接入新顶层时，`A.user.AmeIndex`、`D.user.AmeIndex` 和矩阵入口的 `sourceId` 必须保留完整的 64 位 LocalMMU `RequestSourceID`。矩阵响应复制请求的 `A.user.AmeIndex`；若改用较窄的外部 `a_source`，会丢失加载器完成请求所需的分配标签。当前八组 `TestTop` 通过 TLXbar 反向编号的源 ID 前缀还原通道：`channel = 7 - (a_source >> 2)`。改变分组或前缀分配时需同步核对两个后端的映射。

### TestTopWithL2：CHI

矩阵数据在顶层内部传递。CHI 内存模型使用 `memory_response_latency`，忽略 TileLink 专用的 `memory_response_source_delay`。延迟字段为 `0` 或省略时，VCS 使用 8 周期，Verilator 序列使用 0 周期。跨后端对照时可显式指定相同的正数。

写回式 L2 可能在用例结束时仍持有脏数据。两个后端的记分板会用 `io.l2Write` 探针上按掩码观测到的写入字节覆盖后备内存中的对应字节，再检查期望值。
