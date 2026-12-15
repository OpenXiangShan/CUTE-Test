# 随机激励生成

`tools/randgen/` 使用 Python 标准库按 profile 和种子生成 CUTE JSON 序列，并提供批量仿真、结果分类、合法性校验和失败归档。生成的用例保存在 `build/randgen/`，不进入 `stimuli/cases/`，因此不会自动加入 CTest。

## 快速开始

按[快速开始](../../README.md#快速开始)设置 `CUTE_PATH`，构建 Verilator runner，然后生成、检查并运行一批用例：

```bash
make CUTE_PATH=/path/to/CUTE build
python3 tools/randgen/randgen.py gen --profile default --master-seed 123
python3 tools/randgen/randgen.py validate
python3 tools/randgen/randgen.py from-manifest --strict
python3 tools/randgen/randgen.py run --jobs 8 --strict
```

`gen` 会打印运行目录。生成的 JSON 位于其中的 `gen/`，profile 快照、master seed、生成器指纹和每例 SHA-256 保存在 `manifest.json`。目录名为 `build/randgen/<profile>-m<seed 的十六进制表示>/`；例如上面的命令生成 `build/randgen/default-m0000007b/`。相同 profile 和 seed 会复用该目录。要保留多批结果，请使用不同 seed。

默认情况下，`validate`、`from-manifest`、`run` 和 `report` 选择 `build/randgen/` 下最近生成的批次；可通过 `--run-dir PATH` 指定其他批次。仿真后，日志和结果分别保存在 `logs/`、`results.<engine>.tsv` 和 `summary.<engine>.md`。

生成产物默认放在 `build/`，会被 `make clean` 删除。`gen --out-root PATH` 可将其放在其他目录；使用自定义输出根目录时，后续命令需通过 `--run-dir` 指定完整运行目录。

## 仿真器

Verilator runner 位于 `build/verilator/cute_sequence_runner`。VCS 使用 `build/vcs/simv`，需先构建：

```bash
make CUTE_PATH=/path/to/CUTE BACKEND=vcs build
python3 tools/randgen/randgen.py run --engine vcs --sample 8
```

`run` 从仓库构建目录中按 engine 查找仿真器。`--engine` 可选 `verilator`（默认）或 `vcs`。`--sample N` 只对 VCS 生效，抽查按文件名排序后的前 N 个用例。`--filter REGEX` 按文件名筛选；`--timeout SECONDS` 设置单例墙钟超时，默认 Verilator 为 900 秒、VCS 为 1800 秒。Verilator 可用 `--jobs N` 并行运行；VCS 按顺序运行以控制许可证占用。

如果要运行 `TestTopWithL2`，先用相同的 `TOP=TestTopWithL2` 构建所选后端，再运行对应 engine。randgen 本身不选择 RTL top，仿真结果取决于当前构建目录中的 runner。

## Profile 和约束

内置 profile 位于 `tools/randgen/profiles/`：

| Profile | 激励 | 用例数 |
| --- | --- | ---: |
| `default` | 25 个一到两路并发加载用例，25 个 load–MMA 链；每例最多一次写回 | 50 |
| `hintq_stress` | 20 个三到四路并发加载用例，10 个 MMA 链，重点观察加载队列压力 | 30 |
| `store_focus` | 20 个每条 MMA 链都写回的用例，另有 5 个加载压力用例 | 25 |
| `shape_stress` | 20 个包含已知问题 M/K 形状的 MMA 链 | 20 |

省略 `--master-seed` 时使用 profile 中的默认种子。`--profile` 也可接收自定义 JSON 文件路径；profile 通过 `templates` 指定模板、数量和参数。随机流使用 SplitMix64；每例 seed 由 master seed、模板名和索引派生。相同 profile、seed 和生成器源码会生成内容一致的 JSON，文件名与 manifest 可用于定位和复现。

这些 profile 沿用已验证用例中的形状、寄存器和数据类型采样。约束池按 `tools/randgen/constraints.py` 中记录的 CUTE 配置校准；切换到不同 RTL 配置时，`validate` 通过不代表该配置一定支持相应用例。`validate` 只覆盖生成器支持的序列子集，不执行 RTL 仿真，也不进行 NEMU 数值比对。`shape_stress` 定向包含设计形状约束外的已知问题形状。

## 自测和结果判断

生成器自测可直接运行：

```bash
python3 tools/randgen/randgen.py selftest
```

启用 `BUILD_TESTING` 时，自测也会注册为 CTest 的 `randgen_selftest`，需要 Python 3.7 或更高版本：

```bash
make BUILD_TESTING=ON build
ctest --test-dir build/verilator -R '^randgen_selftest$' --output-on-failure
```

若构建 VCS，则将 CTest 目录换成 `build/vcs`。默认 `run` 会分类记录 RTL 断言、命令拒绝、完成超时和进展超时；解析错误、记分板不匹配、仿真进程墙钟超时和未知失败会返回非零状态。`run --strict` 要求所有用例均为 `PASS`。`run` 和 `report` 可用 `--baseline PATH.tsv` 与先前结果比较；非 strict 模式下，没有其他故障且同名用例分类变化时返回状态码 3。

## 检查、复现和归档

`validate --path PATH.json` 可单独校验文件；默认还会检查 NEMU 安全规则和设计形状约束。`--lenient` 跳过 NEMU 安全规则，`--design-lenient` 跳过设计形状约束；单独校验 `shape_stress` 用例时应加 `--design-lenient`。

`report` 可从已有日志重新生成分类和汇总，例如 `python3 tools/randgen/randgen.py report --engine vcs`。`from-manifest` 会重新生成每例 JSON 并核对 SHA-256。生成器或 profile 改动会改变 manifest 指纹；加 `--strict` 时指纹不同会直接返回状态码 2，不加时会先警告，再继续逐例校验。源码迁移或更新后的旧 manifest 可省略 `--strict` 检查 JSON 内容是否仍一致。

归档失败用例时，`--case` 必须是 manifest 中 `cases[].filename` 的完整文件名：

```bash
python3 tools/randgen/randgen.py promote --case CASE_FILENAME --bucket ASSERT
```

将 `CASE_FILENAME` 替换为要归档的文件名；`--bucket` 可省略。归档写入 `stimuli/repro/randgen/<日期>-<用例名>/`，包含 JSON、可用的仿真日志、manifest 和待填写分析的 `report.md`。归档不会自动注册到 CTest，可用 `make case CASE=...` 单独重跑。完整参数可通过 `python3 tools/randgen/randgen.py --help` 或子命令的 `--help` 查看。
