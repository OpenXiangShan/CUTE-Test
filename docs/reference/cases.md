# CUTE RTL 用例

## 套件目录

- `stimuli/cases/shared/`：普通 RTL 序列，两个后端均可运行，默认注册。
- `stimuli/cases/vcs/`：接口控制、自检查事件或复位注入，需要 `BACKEND=vcs` 和 `TOP=TestTop`。
- `stimuli/cases/mxfp4/`：需要支持 MXFP4 的 `TestTop` RTL。
- `stimuli/cases/mxfp8/`：需要启用 `enableMxfp8Fp32` 的 RTL。

按[快速开始](../../README.md#快速开始)设置 `CUTE_PATH` 后，用 `SUITE` 选择要注册的套件，多个名称用空格分隔。直接配置 CMake 时可用 `-DCUTE_SUITE="shared;mxfp4"`。框架自测由 `BUILD_TESTING` 单独控制。

```bash
make test SUITE="shared mxfp4"
make BACKEND=vcs test SUITE="shared vcs"
make BACKEND=vcs coverage SUITE="shared vcs mxfp4 mxfp8" JOBS=8
make case CASE=stimuli/cases/shared/int_mma.json
```

`stimuli/repro/` 保存缺陷复现归档，不属于 CTest 套件。`tools/randgen/randgen.py promote` 会将随机测试复现写入 `stimuli/repro/randgen/`；可用 `make case CASE=...` 单独运行归档中的 JSON 文件。随机测试的生成和归档流程见[随机测试文档](randgen.md)。`make case` 按 `BACKEND` 和 `TOP` 选择仿真器，不会根据文件目录自动切换后端。

## JSON v1 示例

下面的序列加载全 1 的 A 和全 2 的 B，清零累加器后执行 `u8 × u8 → i32`，再写回并等待 release。每个点积结果为 `64 × 1 × 2 = 128`。`memory_expect` 只检查首个 i32 的四个小端字节。将内容保存为 `example.json`，运行 `make case CASE=example.json`。

```json
{
  "version": 1,
  "name": "u8-mma-writeback",
  "command_timeout": 2048,
  "completion": {"release_mask": "0x8", "timeout": 10000},
  "memory_init": [
    {"address": "0x800000", "pattern": [1], "size": 512},
    {"address": "0x801000", "pattern": [2], "size": 8192}
  ],
  "operations": [
    {"type": "lsu", "target": "a", "matrix": 0, "address": "0x800000",
     "stride": 64, "rows": 8, "columns": 64},
    {"type": "lsu", "target": "b", "matrix": 1, "address": "0x801000",
     "stride": 64, "rows": 64, "columns": 128},
    {"type": "mzero", "matrix": 4},
    {"type": "mma", "label": "u8-u8-i32", "source_a": 0, "source_b": 1,
     "destination": 0, "destination_type": 2, "m": 8, "n": 128, "k": 64},
    {"type": "lsu", "store": true, "target": "acc", "matrix": 0,
     "address": "0x804000", "stride": 512, "rows": 8, "columns": 128, "element_width": 2},
    {"type": "release", "sync_read": 3}
  ],
  "memory_expect": [{"address": "0x804000", "bytes": [128, 0, 0, 0]}]
}
```

## 字段与操作

根对象必须包含 `version`（固定为 `1`）、非空字符串 `name` 和非空数组 `operations`。其他字段可选。数值使用非负 JSON 整数，也可用 `0x` 前缀的字符串表示地址、掩码等数值。布尔值使用 `true` 或 `false`。[解析器](../../src/core/sequence_format.cpp)会拒绝未知字段、缺少必填项、无效枚举和超出编码范围的数值。

每条操作都要指定 `type`，可加 `label` 方便定位失败步骤。下表给出编码范围和默认值；具体指令和形状还需所用 RTL 支持。

| `type` | 其他必填字段 | 说明 |
| --- | --- | --- |
| `lsu` | `target`（`a`、`b`、`acc`）、`matrix`、`address` | 默认加载，`store: true` 改为存储，`transpose: true` 启用转置。`rows`、`columns`、`stride` 默认分别为 `128`、`64`、`32`。地址和行步长以字节计，均为 48 位。`element_width` 默认 `0`，编码 `0..3` 对应 e8/e16/e32/e64。 |
| `mzero` | `matrix` | 低两位选择物理寄存器，位 2 选择操作数寄存器或累加器。例中 `4` 清零的是累加器 `0`。 |
| `mma` | `source_a`、`source_b`、`destination` | `m`、`n`、`k` 默认分别为 `128`、`128`、`64`。`source_a_type`、`source_b_type`、`destination_type` 和 `rounding_mode` 默认 `0`；`is_fp`、`saturate` 默认 `false`。 |
| `release` | `sync_read`（`0..31`） | 指定释放位的编号，例如 `3` 对应掩码 `0x8`。 |
| `raw_amu_ctrl` | `op`（`0..3`）、`words`（恰好 5 个 32 位无符号整数） | 用于缺少语义操作的原始编码。[Golden](nemu.md) 对原始操作的支持有限。 |

矩阵编号为 `0..15`，维度为 `0..511`，元素宽度、类型和舍入编码为 `0..7`。MXFP4 和 MXFP8 可在 `lsu` 中设置 `scale_load`（默认 `false`），在 `lsu` 和 `mma` 中设置 `scale_compute_type`（`0..15`，默认 `0`）。[partial_k33.json](../../stimuli/cases/mxfp4/partial_k33.json) 展示了缩放值的加载和输出边界检查。

[MXFP8 示例](../../stimuli/cases/mxfp8/precision_cancellation.json)中，`(scale_compute_type, source_a_type, source_b_type)` 对 E4M3 为 `(7, 4, 4)`，对 E5M2 为 `(8, 0, 0)`。A、B 的缩放加载均使用与 MMA 一致的 `scale_compute_type`，`rows` 分别为 M、N，`columns` 为 `ceil(K / 32)`，每个缩放值为一个 E8M0 字节。

### Stride, rows, columes 三者关系

- 若为 A 矩阵，则 rows 表示 M，columes 表示 K，默认沿 M 行逐行填满 K 个数，每行行首对应的内存地址相差 stride 个字节。
- 若为 B 矩阵，则 rows 表示 K， columes 表示 N，默认沿 N 行逐行填满 K 个数，每行行首对应的内存地址相差 stride 个字节。
- M、N、K 表示元素个数，受 `element_width` 影响；`transpose` 将 “默认沿 M/N 行逐行填满 K 个数” 改为 “沿 K 列逐列填满 M/N 个数”。

## MXFP4 预期写回参考计算

[`tools/mxfp4_expected_memory/`](../../tools/mxfp4_expected_memory/) 中的 `reference.py` 按 CUTE 的 E2M1/E8M0 规则计算 FP32 结果位型；`test_reference.py` 按操作顺序重算 `stimuli/cases/mxfp4/` 中的预期写回，并与每个 JSON 的 `memory_expect` 比较。
