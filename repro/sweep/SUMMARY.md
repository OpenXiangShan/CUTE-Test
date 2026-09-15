# PR#6 Matrix/HintQueue 参数化阈值扫描（2026-09-15）

对 `repro_matrix_hintqueue_v3.json` 做参数化扩展，回答三个问题：多大的负载会触发
bug（死亡边界）、日常 57 用例离边界多远（安全裕量）、修复是否对任意负载成立
（鲁棒性）。方法：把流数（1/2/3 条并发 loader）× C 流规模（128/256/512/1024 行/轮）
× 轮数（8/32）组成 12 配置网格，地址沿用 v3 的固定布局（第二轮起全 L2 命中，
避开 SN 模型 DBID 池限制），Verilator 双腿各跑一遍（VCS 抽查）。

## 结果

修复前（XSAICache `4071c3b`）与修复后（`1681c85`）逐配置对照，完整数据见
`results.verilator.{prefix,fixed}.tsv` 与 `logs/`：

| 配置 | 流数 | r8 修复前 | r32 修复前 | 修复后 |
|---|---|---|---|---|
| s1_c1024/512/256/128 | 1 | PASS | PASS | PASS，周期与修复前逐位一致 |
| s2_c1024_a/c512_a/c256_a/ab | 2 | PASS | PASS | PASS，同上 |
| s3_c1024（=v3） | 3 | **死 @5205** | **死 @5205** | PASS 10485 / 37917 |
| s3_c512 | 3 | **死 @3211** | **死 @3211** | PASS 5604 / 19668 |
| s3_c256 | 3 | **死 @2267** | **死 @2267** | PASS 3766 / 13198 |
| s3_c128 | 3 | PASS | PASS | PASS，周期与修复前逐位一致 |

VCS 抽查（修复版）：s1_c1024 9395 / s3_c512 5605，与 Verilator 差 1 拍
（采样边界，与既有两引擎对齐结论一致）。

## 结论

1. **流数是一阶变量**：1~2 流任何规模、任何轮数都不死；3 流才进入死区。
   死亡需要"持续并发的多流重载"，单次爆发（1 波）即使 3 target 也在安全区。
2. **死亡时间与总轮数无关**（r8/r32 死在同一拍）：死不死是稳态调度的性质，
   不是累积量性质。
3. **对 C 规模不单调**：c256 死得最早（2267），c128 反而存活；且不同配置死于
   不同 slice（c512→slices_0，c1024/c256→slices_2）。等效净堆积率仅
   16/T ≈ 0.3%~0.7%/拍——各 slice 收支在 99% 平衡附近运行，千拍尺度累积微小
   失衡即死。**聚合负载率预测不了死亡，per-slice 地址哈希局部压力才是关键**。
4. **相位转变极陡**：所有存活配置修复前后周期逐位一致（队列从未构成瓶颈），
   死区配置是唯一差异；端口外观察不到渐变退化。⇒ 通用卡死看门狗
   （N 拍无进展事件）比速率/水位类检测更对症；本扫描数据即看门狗阈值 N
   与"正常活动间隔"基线的标定输入。
5. **修复的量化收益**：修复后 24 配置全通过，且多流吞吐 1.09~1.13 行/拍
   **超过 1/拍**——matrix 表项改走 bank 并行 matrixDataOut 出队，出队容量
   从 ≤1/拍（全走 l1Hint 轮转）恢复到并行。

## 日常套件裕量

57 用例中 40 例为单波加载（安全区深处）；最重的 `coverage_matrix_selectors`
（3 target × 4 波、4352 行）修复前实测 PASS。套件整体在安全区内，但已有用例
摸到"多波×3 流"的形状——新增压力用例时以本表为界。

## 复跑方法

```bash
python3 repro/sweep/sweep.py gen                       # 生成 cases/
python3 repro/sweep/sweep.py run --engine verilator --tag fixed   # 修复版腿
# 切子模块到 4071c3b 并 make ... CUTE_TEST_TOP=TestTopWithL2 build 后:
python3 repro/sweep/sweep.py run --engine verilator --tag prefix  # 修复前腿
python3 repro/sweep/sweep.py run --engine vcs --filter '<name>'   # VCS 抽查
```

注意：切换 XSAICache 子模块 commit 后必须重生成 `build/rtl`（Makefile 的
GEN_INPUTS 已含 XSAICache/src，会自动触发）；`build-it/`（VCS 树）本扫描未动。
