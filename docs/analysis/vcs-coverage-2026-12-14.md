# VCS 覆盖率分析（2026-12-14，TestTop）

**线覆盖率 96.47%，条件覆盖率 88.74%。优先补测 A/B 矩阵寄存器写回（TR Store）。** 本轮 51 条存储指令全部写回累加器 C，TR Store 未收到命令，状态机的 21 个转换均未命中。

| 统计口径 | LINE | COND | TOGGLE | FSM | SCORE |
| --- | ---: | ---: | ---: | ---: | ---: |
| 全部实例 | **96.47%** | **88.74%** | 79.16% | 40.71% | 76.27% |
| 同一模块的实例合并后 | 88.58% | 75.30% | 58.81% | 40.71% | 65.85% |

**回归：73 例通过，2 例失败。** [c_nonzero_tail](../reports/c_nonzero_tail.md) 和 [c_store_16x16](../reports/c_store_16x16.md) 均为 C Store 写回错误，两例数据也计入覆盖率。

## 主要覆盖缺口

- **行：** 3,452 个未命中点中，TR Store 和 `LocalMMU` 合计占 **83.63%**。
- **条件：** 14,900 个未命中点中，**55.84%** 来自 64 个 `FReducePE` 重复统计的 MXFP8 分支。按模块定义合并后，缺口最大的是 `LocalMMU`，占 **56.53%**。

下表按实例统计，行号对应 `build/vcs-coverage/rtl/` 下的 `.sv` 文件。

| RTL 模块 | 未覆盖行点 | 未覆盖条件点 | 主要位置 |
| --- | ---: | ---: | --- |
| `MultiChannelTrStorer_trStorer0` | 1,604 | 44 | 1715–10793：`Store_Data_Buffer` 写入占 1,536 个行点 |
| `LocalMMU` | 1,283 | 1,156 | 5309–9741：响应通道选择与忙位更新；10011–10777：`allocatedTag` 写入 |
| `AScaleLoader`、`BScaleLoader` | 207 | 198 | 826–1303：源 ID 表和跨步填充 |
| `TaskController` | 136 | 81 | 5919–6795：任务槽的 scale bank 选择与元数据更新 |
| `FReducePE` | 0 | 8,320 | 2169、2269：A/B 向量的 `mx8` 选择与 `LiveK` 掩码 |
| `FReduceMACPipe2` | 无计分项 | 1,416 | 266、302：归一化；601、616：特殊值符号 |
| `AddRawFN` | 无计分项 | 1,228 | 139：相近数相减后的 `close_sigSum` 高位判断 |

## 补测顺序

1. **A/B 写回**：先用 64 字节对齐的基址、步长和整块行宽，逐行写入不同数据，校验写回值与保护区；再覆盖转置和多行组。
2. **Scale 加载**：交错加载不同 A/B 寄存器的缩放因子，改变行数、步长和在途任务数，检查 bank 分配与跨步填充。
3. **浮点运算**：让各 PE 使用不同符号和幅值的输入，重点检查相近数抵消后的归一化及特殊值符号。

## 当前配置的限制

- **MXFP8**：缩放运算仅启用 MXFP4（`TaskController.sv:3407–3409`）。普通 FP8 用例无法触发 `mx8`。
- **响应通道**：LLC 请求通道 2–7 的 `valid` 固定为 0，通道 1 仅接 C Store（`CollisionAwareLocalMMUScheduler.sv:1074、1133–1162`）。因此调整响应延迟也无法覆盖 `Cute2TL.sv:461–497` 的 7 个矩阵源 ID 选择条件。

原始报告：`build/vcs-coverage/report/dashboard.html`（`shared` 55 例、`vcs` 6 例、`mxfp4` 14 例）。按[白名单](../../src/vcs/policy/cute_coverage.hier)仅统计 `CUTEV2Top` 和 `Cute2TL` 子树，已过滤非综合块，[FSM 排除规则](../reference/vcs.md#可选的-fsm-排除规则)关闭。
