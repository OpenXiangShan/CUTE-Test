# 随机激励生成

`stimuli/randgen/` 用 Python 标准库按 profile 生成 CUTE JSON 序列，支持批量仿真、结果分类和失败归档。生成的用例不进入 `stimuli/cases/`，因此不会自动加入 CTest。

```bash
python3 stimuli/randgen/randgen.py selftest
python3 stimuli/randgen/randgen.py gen --profile default
python3 stimuli/randgen/randgen.py validate
python3 stimuli/randgen/randgen.py from-manifest --strict

# 本地批跑需要先构建 Verilator runner。
make CUTE_PATH=/path/to/CUTE build
python3 stimuli/randgen/randgen.py run --jobs 8
```

启用 `BUILD_TESTING` 时，生成器自测也会注册为 CTest 的 `randgen_selftest`（需要 Python 3.7 或更高版本）。可用 `ctest --test-dir build/verilator -R '^randgen_selftest$' --output-on-failure` 单独运行。

默认输出目录为 `build/randgen/<profile>-m<seed>/`，包含 `gen/`、`logs/`、`manifest.json`、`results.<engine>.tsv` 和 `summary.<engine>.md`。默认使用最近的生成批次；用 `--run-dir` 指定其他批次，用 `gen --out-root` 把产物放在 `make clean` 的清理范围之外。

`run` 从 randgen 脚本所在的仓库查找仿真器。Verilator 运行器取自 `build/verilator/cute_sequence_runner`。使用 VCS 时，先用 `make CUTE_PATH=/path/to/CUTE BACKEND=vcs build` 构建 `build/vcs/simv`，再执行 `run --engine vcs`；可加 `--sample 8` 抽查前 8 例。如需复现旧版 L2 profile，请构建时加 `TOP=TestTopWithL2`。

## Profile

| Profile | 激励 |
| --- | --- |
| `default` | 25 个一到两路并发加载、25 个独立 load–MMA 链，每例最多一次写回。 |
| `hintq_stress` | 20 个三到四路并发加载、10 个 MMA 链，重点观察加载队列压力。 |
| `store_focus` | MMA 链均带写回，另有少量加载序列。 |
| `shape_stress` | 引入非整块 M/K 形状，定向复现旧 RTL 的边界行为；单独校验时加 `--design-lenient`。 |

这些 profile 沿用旧版形状、寄存器和数据类型采样，以便复现历史用例。约束检查只覆盖生成器支持的子集；通过 `validate` 不保证某个 RTL 配置支持该用例，也不代表支持 NEMU 数值比对。若要把整批当作通过/失败回归，使用 `run --strict`；默认模式将 RTL 断言和进展超时分类记录，解析错误、比对失败及仿真进程超时仍返回失败。`report` 可以重新整理已有日志，`--baseline` 可以对比同名用例的分类。

## 复现与归档

生成器使用 SplitMix64，每例种子由 master seed、模板名和索引派生。`manifest.json` 保存 profile 快照、生成器指纹及每例 SHA-256；`from-manifest` 重新生成并比对哈希。迁移后生成器指纹会变化，旧 manifest 可省略 `--strict` 后逐例校验。

```bash
python3 stimuli/randgen/randgen.py promote --case <filename.json>
```

`promote` 将 JSON、已有的仿真日志和生成参数归档到 `stimuli/repro/randgen/`，并生成待填写分析的 `report.md`。
