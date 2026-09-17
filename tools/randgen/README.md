# randgen — constrained random 测试激励生成

按模板 + 约束动态生成 CUTE case JSON，批量执行并按 bucket 归类。产物是
标准 case JSON（严格解析器是唯一合法性闸门），双引擎（Verilator / VCS）
消费同一文件，零改动。为 NEMU 参考模型预留：默认生成物全部 NEMU 兼容
（e8/e16/e32、无 raw_amu_ctrl、mma 编码取自语料 VETTED 表），RM 落地后
直接开数据比对，无需重新生成。

## 快速开始

```bash
cd <CUTE-Test 根目录>
python3 tools/randgen/randgen.py selftest                 # 单元测试
python3 tools/randgen/randgen.py gen --profile default    # 生成 50 例
python3 tools/randgen/randgen.py run                      # Verilator 批跑
python3 tools/randgen/randgen.py run --engine vcs --sample 8   # VCS 抽查
python3 tools/randgen/randgen.py from-manifest            # 复现校验
```

生成物在 `out/randgen/<profile>-m<seed:08x>/`（gitignored）：`gen/` 用例、
`logs/` 日志、`results.<engine>.tsv`、`summary.<engine>.md`、`manifest.json`。
目录名里的 m 十六进制数是 master seed（`default.json` 的 20260915 →
`m01352833`）。

## 可复现性契约

- RNG 是自研 SplitMix64（`rng.py`），不用 `random.Random`（CPython 跨版本
  流稳定性无保证）；全整数采样、固定 key 序 → **同种子字节级相同**。
- 每例种子 = `sha256("{master}|{template}|{index}")[:8]`，文件名内嵌种子：
  `{template}_{index:04d}_{seed:016x}.json`。文件名即可独立复现。
- `manifest.json` 记录 profile 快照、master seed、生成器指纹（全部
  `*.py` + `profiles/*.json` 的 sha256）与每例 sha256；
  `from-manifest` 重建并逐例比对，指纹变化会告警。
- 改任何生成器源码都会改指纹 → 旧 run 无法静默"复现"，必须显式重生成。

## profile

| profile | master_seed | 内容 | 预期（当前 RTL 1681c85） |
|---|---|---|---|
| default | 20260915 | load_pressure×25（1-2 流）+ mma_chain×25（≤1 store） | T1 全 PASS；T2 无 store 全 PASS、有 store 走 P0 超时族 |
| hintq_stress | 20260916 | load_pressure×20（**3-4 流**）+ mma_chain×10 | 修复版全 PASS（回归绊线：修复退化即红） |
| store_focus | 20260917 | mma_chain×20（`store_policy:all`）+ load_pressure×5 | store 地形为主 |
| shape_stress | 20260918 | mma_chain×20（m/k 混入 9/17/33 已知 bug 形状，n 恒 128） | 已知 bug 形状腿 |

## 模板

- **load_pressure（T1）**：N 条并发 loader × 2-8 轮。每流一次采形全轮复用
  （稳态调度是阈值扫描证明的一阶变量），slot pair 按轮奇偶轮转解除
  TaskController 依赖，地址 1MiB 间隔天然不相交。
- **mma_chain（T2）**：独立"load A/B → 播种 dest（acc-load 或 mzero）→
  mma →（可选）store"链。每链 3 个全局不相交 slot（0-15 单池）。mma 编码
  从语料逐字拷贝（VETTED 表），默认 4 个 int 组合，fp 组合 opt-in。
- **op_soup（T3 桩）**：有意制造 RAW/WAW 交错，需 fence-aware 分配器 +
  看门狗（任务 #7）配合分诊，v1 未启用。

## DUT 形状约束（实测标定，2026-09-15）

探针网格（n=128，m×k 各 4 档 ×4，16 例，TestTopWithL2 Verilator）：

- **n 必须恒等于 `Tensor_MN` = 128**：`CDataController.scala:204` 在 mma
  init 断言 `MatrixRegWorkingTensor_N === Tensor_MN`（生成 RTL `8'h80`）。
  语料 mma 全部 n=128 是硬约束不是风格。
- **k ∈ {32,64,128}**：k=16（< ReduceWidthByte）令 DUT 永久 task-busy
  （completion timeout，非 assert）。
- **m ∈ {16,32,64,128} 任意**（Matrix_MN=8 倍数即可）。
- slot 编号 0-15 对 a/b/acc 三种 target 均可用（a:8/b:9/acc:10 并发探针
  通过）；生成沿用语料"全局不相交"惯例，统一/分文件两种编号语义下都安全。

## bucket 与退出码

| bucket | 含义 | 退出码 |
|---|---|---|
| PASS | accepted N ops in M cycles | 0 |
| COMPLETION_TIMEOUT | completion 条件超时（P0 store 族等） | 0 |
| WATCHDOG | 卡死看门狗：N 拍无完成类进展（`watchdog: no progress for`；cycles = 触发拍）。命令级 8192 超时与看门狗地板同为 8192，个别原 CMD_NOT_ACCEPTED 用例可能改归本桶——两者都是已知地形，退出码不变 | 0 |
| ASSERT / HINTQ_ASSERT | Verilator/VCS 断言（CustomL1Hint 子标） | 0 |
| DBID_EXHAUSTED / TXNID_REUSE | SN 模型写事务建模限制（真实 SN 会排队） | 0 |
| CMD_NOT_ACCEPTED | 命令在 command_timeout 内未被接收 | 0 |
| PARSE_ERROR / SCOREBOARD_MISMATCH / WALL_TIMEOUT / UNKNOWN_FAIL | **生成器/基础设施故障** | 1 |

`--strict`：任何非 PASS → 1。`--baseline <results.tsv>`：同名用例 bucket
变化 → 3（稳定性检测）。

## 失败用例晋级

发现新 bug 形状时：

```bash
python3 tools/randgen/randgen.py promote --case <文件名>   # case+日志+快照 → failures/
# 人工填 failures/<date>-<case>/report.md 的 analysis 段
```

晋级件进 `tools/randgen/failures/`（提交）。**生成用例绝不进 `cases/`**——
`file(GLOB CONFIGURE_DEPENDS)` 会把 cases/*.json 自动注册成 ctest 测试，
57 例的已知地形会把 CI 打红。

## 首轮实测（2026-09-15，XSAICache 1681c85）

125 例（4 profile）全部归入已知 bucket，0 PARSE_ERROR / 0 UNKNOWN_FAIL：

- default：T1 25/25 PASS；T2 无 store 全 PASS、有 store 14 超时 + 3
  TXNID_REUSE + 1 DBID（P0 store 地形）；无 store 5 链大 footprint 也会
  DBID（L2 脏驱逐产生写类事务，SN 模型限制）。
- hintq_stress：3-4 流 20/20 PASS（修复版回归绊线）。
- store_focus：store 地形 20/20 全_fail（预期）+ T1 5/5 PASS。
- shape_stress：18/20 已知 bucket（bug 形状 + store 混合）。

## 不做什么（v1）

- C++ 框架内生成（gcc4.8/C++11 约束、迭代慢）。
- 随机用例进 cases/（ctest 爆炸）。
- 闭环自适应随机 / 覆盖率反馈（等看门狗 #7 与 NEMU RM #8 落地后重估）。
- transpose 形状（AML group_size bug 族，待 shape_stress v2）。
