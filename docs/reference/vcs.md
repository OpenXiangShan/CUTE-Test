# VCS 后端

在有许可证的 EDA 主机上按[快速开始](../../README.md#快速开始)设置 `CUTE_PATH`。`BACKEND=vcs` 使用当前环境中的 64 位 VCS，覆盖率测试额外需要 `urg` 和 `awk`。DPI 使用 CMake 选定的 C++ 编译器，可在首次配置时用 `CXX=/path/to/g++` 指定与本机 VCS 兼容的版本。

```bash
make BACKEND=vcs build
make BACKEND=vcs test SUITE="shared vcs" JOBS=8
make BACKEND=vcs case CASE=stimuli/cases/vcs/transport_matrix_priority.json
make BACKEND=vcs TOP=TestTopWithL2 test SUITE=shared
make BACKEND=vcs coverage SUITE="shared vcs"
```

常规构建目录是 `build/vcs/`，覆盖率构建目录是 `build/vcs-coverage/`。编译失败先查 `compile.log`。回归日志为 `runs/<CTest 名称>/simulation.log`，`make case` 的日志为 `runs/case/simulation.log`。

## 专用激励

在 [JSON v1](cases.md#json-v1-示例) 的根对象中加入 `transport`、`events` 或 `coverage_goals`。这些字段只由 VCS 的 `TestTop` DPI 运行器执行。Verilator 单例虽能解析这些字段，却不会施加激励或检查目标。因此专用用例应放在 [`stimuli/cases/vcs/`](../../stimuli/cases/vcs/)，单跑时也要指定 `BACKEND=vcs`。

例如，[用例](../../stimuli/cases/vcs/transport_matrix_priority.json)包含以下字段。它让首个 Get 的矩阵数据和第二个请求的 D 响应在同一周期有效，并要求实际观察到竞争：

```json
{
  "transport": {
    "responses": [{"request_index": 1, "delay": 127}],
    "matrix_responses": [
      {"request_index": 0, "delay": 128, "data": {"pattern": [0, 0, 0, 0], "size": 64}}
    ]
  },
  "coverage_goals": ["matrix_response_seen", "matrix_response_raced"]
}
```

索引按实际发生的 TileLink A 通道握手从 `0` 计数，每个传输拍占一个索引。响应的源 ID 来自已接收的请求。

| 字段（均为数组） | 规则 |
| --- | --- |
| `transport.a_stalls` | 如 `{"before_request": 0, "cycles": 4}`，在首个请求握手前拉低 `a_ready`，累计阻塞 4 个 `a_valid` 周期。[反压示例](../../stimuli/cases/vcs/transport_a_backpressure.json) |
| `transport.responses` | 指定 `request_index` 和 `delay`，使用普通 D 通道响应。Get 从内存取数并经 D 返回，替代默认的矩阵入口；Put 仍按协议确认。可用不同延迟制造[跨源重排](../../stimuli/cases/vcs/transport_cross_source_reorder.json)。 |
| `transport.matrix_responses` | 只允许指向 Get。按 `delay` 延迟，从矩阵入口返回 `data`，不再发送 D 响应。`data` 用 `bytes` 或 `pattern size` 描述恰好 64 字节。`sourceId` 和通道按 [TestTop 映射](platform.md#内存与响应时序)还原。 |
| `events.reset` | 如 `{"after_a_fire": 1, "cycles": 3}`，在第 1 次 A 握手后同时拉高两个复位输入 3 周期。默认取消在途响应，设置 `cancel_outstanding_responses: false` 可保留。[运行时复位示例](../../stimuli/cases/vcs/transport_runtime_reset.json) |

同一请求只能指定一条响应规则，普通响应和矩阵响应互斥。复位的 `after_a_fire` 是已握手的**数量**，区别于请求索引。

`coverage_goals` 是用例的通过条件。任一目标未命中即失败，成功日志会列出已命中的目标。

| 目标 | 必须观察到的事件 |
| --- | --- |
| `a_stalled` | A 通道 `valid` 为高、`ready` 为低。 |
| `cross_source_reordered` | 不同源的普通 D 响应相对请求顺序发生重排。 |
| `matrix_response_seen` | 矩阵入口完成握手。 |
| `matrix_response_raced` | 矩阵入口和 D 通道同周期有效，无需两者同时握手。 |
| `runtime_reset_seen` | 注入的运行时复位已结束。 |
| `reset_with_outstanding_seen` | 触发运行时复位时仍有在途响应。 |

扩展检查时，优先用端口握手、完成条件和最终内存结果判断。若必须观测内部条件，可通过 VCS `bind` 添加只读监视器，并在 [JSON 解析器](../../src/core/sequence_format.cpp)和 [DPI 运行器](../../src/vcs/cute_vcs_dpi.cpp)中增加对应的目标与检查。

## 覆盖率

`make BACKEND=vcs coverage` 启用行、条件、FSM 和翻转覆盖率（`line+cond+fsm+tgl`）。每个 RTL 用例会复制出独立的 `runs/<CTest 名称>/test.vdb`。回归结束后 URG 会合并本轮已生成的 VDB；即使部分用例失败，也会尝试生成首页 **`build/vcs-coverage/report/dashboard.html`**，而 `make` 仍以非零状态报告回归失败。

VCS 的 `-cm_hier` 和 URG 的 `-hier` 共用[层次白名单](../../src/vcs/policy/cute_coverage.hier)。只统计 `cute_vcs_tb.dut.cute`（`CUTEV2Top`）和 `cute_vcs_tb.dut.cute_tl`（`Cute2TL`）两棵子树。外围模块和测试平台均在统计范围之外。

编译前，[过滤脚本](../../src/vcs/policy/exclude_nonsynth_coverage.awk)只在 `build/vcs-coverage/rtl/` 的副本中给 firtool 生成的 `` `ifndef SYNTHESIS `` 块添加成对的 `//VCS coverage off` 和 `//VCS coverage on`。断言和诊断仍参与仿真，非综合块从四项统计中排除。

### 可选的 FSM 排除规则

`CUTE_VCS_FSM_EXCLUSIONS` **默认关闭**。要复现已审查 RTL 的统计口径，可在覆盖率构建时启用：

```bash
make BACKEND=vcs coverage SUITE="shared vcs" CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=ON
```

[排除规则](../../src/vcs/policy/fsm_exclusions.el)剔除两类转换：一类只有运行时复位才能触发；另一类从活动态直接跳到任务初始化，因控制器只在空闲时接受新任务而不可达。任务正常完成后返回空闲的转换仍计入。规则只在 URG 报告阶段通过 `-elfile` 应用，原始 VDB 保留。

为防止 URG 静默忽略过期规则，[校验脚本](../../cmake/vcs_fsm_policy.cmake)在编译和合并前用 [SHA-256 清单](../../src/vcs/policy/fsm_exclusions.sha256)核对全部 6 个相关 RTL 模块，结果不符时目标失败。**RTL 更新后需重新审查规则和校验值**。

### 更新 FSM 排除规则

更新 RTL 后，先在已配置 VCS 和许可证的主机上运行一次不带 FSM 排除的覆盖率，取得当前 RTL 的 FSM 信息和完整 VDB：

```bash
make rtl-force
make BACKEND=vcs coverage SUITE="shared vcs" \
  CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=OFF
```

根据这次运行生成的 `build/vcs-coverage/` 数据，在 VCS/Verdi 中导出新的 FSM exclusion 模板，再对照 `template.vdb/snps/coverage/db/shape/fsm.verilog.generated_config.txt` 和 URG 报告，人工确认哪些跳转确实不属于目标工作负载。保留工具生成的模块和 FSM 校验字段，只在 `.el` 中填写经过审查的跳转；不要把未命中的跳转自动全部排除。`generated_config.txt` 用来查看当前识别出的 FSM 和跳转，本身不是 URG 使用的 `.el` 文件。

`.el` 中模块对应的 VCS/URG `CHECKSUM` 由新模板提供；`fsm_exclusions.sha256` 则从 `build/rtl/` 中对应的生成 RTL 计算：

```bash
(
  cd build/rtl
  awk '/^MODULE: / { print $2 ".sv" }' \
    ../../src/vcs/policy/fsm_exclusions.el |
    sort -u |
    xargs sha256sum
) > src/vcs/policy/fsm_exclusions.sha256
```

确认清单中的模块和 `.el` 完全一致后，启用规则重新运行覆盖率：

```bash
make BACKEND=vcs coverage SUITE="shared vcs" \
  CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=ON
```

若模块、FSM 或排除跳转数量变化，还需同步更新 FSM 策略测试和报告中的数量检查。

## NEMU 接口

JSON 序列用 `make BACKEND=vcs case NEMU=golden CASE=tests/data/nemu_golden_smoke.json` 启用 [Golden 比对](nemu.md)。常规 `TestTop` 构建还会生成独立的 `build/vcs/nemu-ctrl/simv`，供 `make BACKEND=vcs ctrl-workloads` [自定义裸机镜像](workloads.md)使用。
