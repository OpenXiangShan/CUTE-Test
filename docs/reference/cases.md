# CUTE RTL 用例

`stimuli/cases/` 存放驱动 CUTE RTL 的 JSON 用例。每个文件开头的 `description` 简述它要覆盖的行为、关键输入和实际检查范围。这个可选字符串只供阅读，不参与执行。

| 类别 | 测试重点 |
| --- | --- |
| 矩阵访存 | A/B/C 加载、累加矩阵写回、转置、元素宽度、非整块尾部和高地址。用最小尺寸或非整块尺寸分离边界条件，用全尺寸矩阵加深请求队列。 |
| 矩阵乘加 | 整数符号组合、浮点格式与舍入切换、非规格化数、溢出、NaN/Inf，以及尺寸和寄存器选择。带 `memory_expect` 的用例会逐字节比对指定的输出区域。 |
| 任务控制与并发 | 检查 release 位、发射年龄、任务窗口槽位与回绕、读写依赖、加载/计算/存储重叠，以及队列压力下能否继续推进。 |
| 外部接口 | 通过 VCS 注入 TileLink A 通道反压、跨 source 响应乱序、matrix ingress 竞争或带未完成请求的运行时复位。`coverage_goals` 指定必须实际观测到的事件。 |
| MXFP4 | 分别加载 E2M1 数据和 E8M0 缩放值，覆盖缩放块选择、部分 K 块和缩放值重载。用例比较 FP32 结果；部分用例也检查写回范围两侧的哨兵字节。 |

## 套件目录

- `stimuli/cases/shared/`：普通 RTL 序列，两个后端均可运行，默认注册。
- `stimuli/cases/vcs/`：接口控制、自检查事件或复位注入，需要 `BACKEND=vcs` 和 `TOP=TestTop`。
- `stimuli/cases/mxfp4/`：需要支持 MXFP4 的 `TestTop` RTL。
- `stimuli/cases/repro/`：加入 CTest 的缺陷复现用例，可用 `SUITE=repro` 单独选择。

`SUITE` 指定要注册到 CTest 的 RTL 套件，默认为 `shared`。多个套件用空格分隔，例如 `make CUTE_PATH=/path/to/CUTE BACKEND=vcs SUITE="shared vcs" test`。直接配置 CMake 时可用 `-DCUTE_SUITE="shared;mxfp4"`。框架自测由 `BUILD_TESTING` 单独控制。

随机测试的复现归档在 `stimuli/repro/`。任意 JSON 都可用 `make CUTE_PATH=/path/to/CUTE case CASE=<JSON 路径>` 单独执行；加 `BACKEND=vcs` 切换后端，加 `NEMU=golden` 启用 Golden 比对。
