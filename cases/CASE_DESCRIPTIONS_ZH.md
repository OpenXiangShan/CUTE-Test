# CUTE 验证框架 JSON Case 说明

本文档覆盖当前仓库中的全部 JSON sequence case：`cases/` 下 57 个后端通用 case，以及 `vcs/cases/` 下 6 个 VCS 专用 case。C++ GoogleTest 单元测试不在本文档范围内。

## 阅读约定

- `A`、`B` 表示乘法输入矩阵寄存器，`C` 或 `acc` 表示累加矩阵寄存器。`matrix`、`source_a`、`source_b` 和 `destination` 是逻辑矩阵选择号。
- `lsu` 负责矩阵加载或存储，`mzero` 清零矩阵，`mma` 执行矩阵乘加，`release` 在 `mrelease` 上产生 `sync_read` 对应的位。除特别说明外，`completion.task_idle` 使用默认值 `true`。
- 带 `completion` 的 case 必须在超时前观察到指定的累计 release mask，并且任务窗口曾进入 busy 后重新回到 idle。`drain_cycles` 非零时，还会在完成后继续运行相应周期。
- 只有包含 `memory_expect` 的 case 才会对最终内存做逐字节数值检查。其他 case 的预期结果是序列正常退休、完成条件成立，并且仿真中无超时、协议错误、断言失败或 scoreboard 错误；它们主要用于覆盖结构路径，不等价于完整的数值正确性证明。
- `memory_response_latency` 和 `memory_response_source_delay` 用于制造多笔 outstanding 请求与合法的跨 source 返回乱序。`vcs/cases/` 中的 `coverage_goals` 是额外的自检查条件，未命中就会直接判定 case 失败。
- 当前 `TestTop` 的 A/B 寄存器沿 K 维容纳 64 字节（`Tensor_K=64`，`ReduceWidthByte=32`）。MMA 的 `k` 以元素数计，满宽配置分别为 i8/FP8 的 `k=64`、FP16/BF16 的 `k=32` 和 TF32 的 `k=16`。

## 后端通用 Case（`cases/`）

### `coverage_ab_load_compute_overlap.json`

- **语义：** 先向 A0（矩阵形状 `MxK=128x64`）、B1（矩阵形状 `KxN=64x128`）加载全 1 的 i8 矩阵并清零 C4，同时向 A2 和 B3 发起两个同尺寸的独立矩阵加载，再用 A0、B1、C4 执行一次 `128x128x64` 整数 MMA。随后存出 C4 并发出 release 19，完成后额外 drain 512 周期。
- **加载布局：** A 侧按 `M` 行、`K` 字节/行加载，A0/A2 使用 `stride=64`；B 侧按 `N` 行、`K` 字节/行加载，B1/B3 的 JSON 形状是 `KxN=64x128`，但内存行宽是 `K=64` 字节，因此 `stride=64`，不是 `128`。B1/B3 的 `memory_init` 都是 8192 字节。
- **测试目的：** 构造 A/B 两条加载通路与计算通路的并行活动，覆盖独立矩阵之间的调度、资源仲裁和 load/compute overlap，而不引入真实数据依赖。K=64 是当前 `CUTE_8Tops_128SCP`（`Tensor_K=64`、`ReduceWidthByte=32`）下 i8 MMA 的合法上限。
- **预期结果：** 所有加载、MMA 和存储正常退休，在 120000 周期内累计观察到 `0x80000` 且任务窗口回到 idle；C4 的首尾 i32 元素均为 64（64 个 i8 全 1 的乘积和），并通过 `memory_expect` 检查。该数值 oracle 验证计算数据路径，但 load/compute 的周期级重叠仍属于结构覆盖目标。

### `coverage_all_release_bits.json`

- **语义：** 连续发送 `sync_read=0..31` 的 32 条 release，逐一激活 32 位 `mrelease` 总线中的每一位。
- **测试目的：** 覆盖 release 编码、任务控制器释放路径以及所有输出位，检查高位和边界位不会被截断或错误译码。
- **预期结果：** 4096 周期内累计 release mask 必须恰好覆盖 `0xffffffff`，任务窗口最终 idle；无内存访问和数值检查。

### `coverage_aml_config_toggle_threshold.json`

- **语义：** 对 A0 连续发送两个最小 `1x1`、32 位元素加载配置：第一个使用接近 48 位上限的地址和 stride，第二个切换到低地址 `0x00100000` 和 stride 4，然后 release 14。
- **测试目的：** 让 A Matrix Load（AML）配置寄存器的大量位从高值翻转到低值，提升地址、步长和配置控制字段的 toggle 覆盖，并验证极值配置可被接受。
- **预期结果：** 两条加载均能完成，在 120000 周期内观察到 `0x4000` 并回到 idle；不检查加载后的矩阵数值。

### `coverage_bf16_overflow.json`

- **语义：** A1 加载 BF16 最大有限数 `0x7f7f`，B0 加载 BF16 的 2.0，C0 清零后执行 `8x128x16` BF16 到 FP32 的 MMA，并把 C0 存到 `0xe70000`。
- **测试目的：** 验证 BF16 乘加结果超出 FP32 有限范围时的溢出处理，以及目的寄存器 0 的浮点特殊值选择路径。
- **预期结果：** release 25 对应的 `0x02000000` 在 60000 周期内出现；`0xe70000` 的首个 FP32 元素必须为字节 `00 00 80 7f`，即正无穷 `0x7f800000`。

### `coverage_bf16_subnormal.json`

- **语义：** A1 加载 BF16 最小非规格化数 `0x0001`，B0 加载 BF16 1.0，C0 清零后执行 `8x128x16` BF16 MMA，再存储 FP32 结果。
- **测试目的：** 检查 BF16 非规格化输入不会被错误地提前清零，并覆盖很小但仍可由 FP32 表示的累加结果。
- **预期结果：** 在 60000 周期内观察到 release mask `0x01000000`；`0xea0000` 首元素必须为 `00 00 10 00`（FP32 位型 `0x00100000`）。

### `coverage_bf16_underflow_zero.json`

- **语义：** A1、B0 都加载 BF16 最小非规格化数，C0 清零后执行 `8x128x16` BF16 MMA，并存出 FP32 结果。
- **测试目的：** 覆盖极小 BF16 乘积及累加的下溢到零路径，检查异常分类、规格化和舍入逻辑。
- **预期结果：** 在 60000 周期内观察到 `0x00800000`；`0xed0000` 首元素必须为四字节全零，即正零 FP32。

### `coverage_bml_config_toggle_threshold.json`

- **语义：** 对 B1 连续发送高地址/高 stride 与低地址/stride 4 的两个 `1x1`、32 位加载配置，然后 release 13。
- **测试目的：** 覆盖 B Matrix Load（BML）配置寄存器的高低值翻转、48 位地址和 stride 边界，以及 B 路最小加载流程。
- **预期结果：** 两条 B 加载均正常退休，在 120000 周期内得到 `0x2000` 并回到 idle；不做数值 golden 比对。

### `coverage_c_load_compute_overlap.json`

- **语义：** 清零 A0、B1，向 C3 发起 `128x128` 的 32 位加载，并用 A0、B1 执行独立的 `128x128x64` i8 MMA 写入 C4。最后 release 20，完成后 drain 512 周期。
- **测试目的：** 覆盖 C/acc 加载通路与 MMA 计算并行运行时的资源仲裁，确认独立目的寄存器不会产生伪相关。
- **预期结果：** C3 加载和写 C4 的计算都完成，120000 周期内观察到 `0x00100000` 且任务窗口 idle；无固定结果数据检查。

### `coverage_cml_load_config_toggle_threshold.json`

- **语义：** 对 C2 发送两个 `1x1` 的 32 位加载。第一条使用 48 位范围内最高的 64 字节对齐地址 `0xffffffffffc0` 和步长 `0xffffffffffff`，第二条使用地址 `0x00300000` 和步长 4，随后 release 12。两条都只访问一行，C Load 对基地址做对齐检查。
- **测试目的：** 覆盖 C Matrix Load（CML）配置字段的大幅翻转与边界译码，补足 C/acc 加载配置的 toggle 覆盖。
- **预期结果：** 两条配置均被正确执行，在 120000 周期内观察到 `0x1000` 并回到 idle；不检查矩阵内容。

### `coverage_c_nonzero_tail.json`

- **语义：** 将带非零混合字节模式的 `17x17`、32 位矩阵以 stride 96 加载到 C2，再按相同形状存到 `0x4a0000`，最后 release 19。
- **测试目的：** 覆盖 C 路行列都不是硬件整块宽度时的尾块、尾掩码与非零有效载荷，避免全零数据掩盖 lane 或 byte-enable 问题。
- **预期结果：** 加载和存储在 20000 周期内完成并产生 `0x80000`，任务窗口回到 idle。该 case 没有 `memory_expect`，因此不逐字节比较存出数据。

### `coverage_compute_then_fill_pressure.json`

- **语义：** 清零 A0、B1、C4 后发出四条 `128x128x64` 整数 MMA，遍历有符号和无符号输入组合，其中一条开启饱和。随后发出 A2 `128x64`、B3 `64x128` 的 e8 加载和 C3 `128x128` 的 32 位加载，最后 release 27，完成后 drain 512 周期。A/B 每个内存行的有效载荷为 64 字节，行距为 128 字节。
- **测试目的：** 先用计算波填充任务窗口和计算资源，再叠加三条大矩阵 fill，覆盖 compute-to-fill 的反压、队列深度、跨操作类仲裁及依赖追踪。
- **预期结果：** 所有四条 MMA 和三条加载均无死锁地退休，180000 周期内观察到 `0x08000000` 并回到 idle；无数值 golden 检查。

### `coverage_c_store_compute_overlap.json`

- **语义：** 清零 A0、B1、C3，发起 C3 的 `128x128` 32 位转置存储，再用 A0、B1 执行独立的 `128x128x64` i8 MMA 写入 C4。最后 release 18，完成后 drain 512 周期。
- **测试目的：** 覆盖 C store/transpose 数据通路与计算通路的并行活动，验证对不同 C 寄存器的读写能正确仲裁而不会形成伪依赖。
- **预期结果：** 转置存储和 MMA 均完成，120000 周期内观察到 `0x40000` 且窗口 idle；存储内容未配置逐字节期望。

### `coverage_c_transpose_store_widths.json`

- **语义：** 清零 C4，先按 8 位元素完整转置存储到 `0x7a0000`，再按 16 位元素完整转置存储到 `0x7b0000`，最后 release 29。
- **测试目的：** 覆盖 C 转置存储在 e8、e16 两种元素宽度下的打包、地址步进、byte mask 和转置选择路径。
- **预期结果：** 两次存储都在 40000 周期内退休并产生 `0x20000000`，无协议错误；由于源为清零矩阵但未设置 `memory_expect`，框架不做最终内存比对。

### `coverage_deep_transpose_queue.json`

- **语义：** 以 1024 周期基础响应延迟和 `source × 7` 周期附加延迟，发起 A3 `128x64`、B0 `64x128` 的 e8 转置加载和 C2 `128x128` 的 32 位转置加载，然后 release 28。A/B 转置前各从内存读取 64 行，每行 128 字节，行距也是 128 字节。
- **测试目的：** 制造大量 outstanding TileLink 请求和跨 source 返回次序变化，压深转置队列，覆盖转置 fill 的排队、返回路由与最终 drain。
- **预期结果：** 三个大矩阵转置加载都必须正确退休，250000 周期内观察到 `0x10000000` 且任务窗口 idle；不能发生 source 混淆、数据通道卡死或断言失败。

### `coverage_element_width_e4.json`

- **语义：** 使用 `element_width=3` 对 A1、B2、C3 各执行 `17x17` 加载，再把 C3 以相同编码存出；没有 release，发送完成后固定 drain 1024 周期。
- **测试目的：** 覆盖元素宽度编码 3 所对应的窄元素 LSU 配置、非整块 `17x17` 尾部处理，以及 A/B/C 三类目标和 C store 路径。
- **预期结果：** 四条命令均在各自超时内握手并执行，随后 1024 周期内无协议或 RTL 错误。该 case 没有 completion 和内存期望，不验证最终数值。

### `coverage_fp16_bf16_mma.json`

- **语义：** 加载 `128x32` 的 16 位 A0、`32x128` 的 16 位 B1 和 FP32 C2，依次按 FP16 和 BF16 对 C2 执行两次 `128x128x32` MMA，存出 C2 后 release 13。A/B 的内存行有效载荷均为 64 字节，行距分别为 128 和 256 字节。
- **测试目的：** 在同一序列中切换 FP16/BF16 源类型，覆盖 16 位浮点译码、共享计算数据通路、类型切换和 FP32 累加目的路径。
- **预期结果：** 两次 MMA 和最终存储在 30000 周期内完成，观察到 `0x2000` 并回到 idle；该覆盖 case 不检查存出矩阵的具体数值。

### `coverage_fp16_finite_destination0.json`

- **语义：** A1、B0 都加载 FP16 的 1.0，C0 清零后执行 `8x128x16` MMA，并把目的寄存器 0 存到 `0xd20000`。
- **测试目的：** 验证 destination 选择号 0 的正常有限数路径，并用简单的全 1 输入提供可精确预测的 FP32 累加结果。
- **预期结果：** release 30 对应 `0x40000000` 在 60000 周期内出现；首个存储元素必须为 `00 00 80 41`，即 FP32 的 16.0。

### `coverage_fp16_high_address_destination0.json`

- **语义：** 与有限数 destination-0 case 相同，但 A、B、C 存储均放在 `0x800000000000` 附近的高 48 位地址空间。
- **测试目的：** 同时验证 destination 0 的 FP16 计算和 LSU 高地址位的保留、TileLink 地址传递及稀疏内存模型寻址，防止地址被错误截断。
- **预期结果：** 60000 周期内观察到 `0x00400000`；`0x800000200000` 首元素必须为 `00 00 80 41`（16.0）。

### `coverage_fp16_k128_destination0.json`

- **语义：** A1 和 B0 加载全 1 的 FP16 数据，逻辑形状分别为 `8x32` 和 `32x128`，行距均为 256 字节。C0 清零后执行 `8x128x32` MMA 并存出。文件名和命令标签中的 `k128` 沿用历史命名。
- **测试目的：** 覆盖 destination 0 下当前 FP16 的满宽归约，32 个元素占满 K 维的 64 字节。
- **预期结果：** 120000 周期内观察到 `0x00200000`，并通过 `memory_expect` 验证 `0xf30000` 首元素为 `00 00 00 42`，即 FP32 的 32.0。

### `coverage_fp16_m9_destination0.json`

- **语义：** 以 FP16 全 1 输入执行 `m=9,n=128,k=16` 的 MMA 到 C0，并按 9 行存出。
- **测试目的：** 覆盖 M 维跨越常见 8 行边界后的尾行有效掩码，同时继续检查 destination 0 的正常有限结果。
- **预期结果：** 120000 周期内观察到 `0x00100000`；`0xf60000` 首元素必须为 `00 00 80 41`（16.0），且尾行执行不得导致超时或断言失败。

### `coverage_fp16_negative_infinity_destination0.json`

- **语义：** A1 加载 FP16 负无穷 `0xfc00`，B0 加载 1.0，C0 清零后执行 `8x128x16` MMA 并存出。
- **测试目的：** 覆盖 FP16 负无穷的分类、符号传播及 destination 0 的浮点异常结果选择路径。
- **预期结果：** 60000 周期内观察到最高 release 位 `0x80000000`；`0xd50000` 首元素为 `00 00 80 ff`，即 FP32 负无穷 `0xff800000`。

### `coverage_fp8_e5m2_infinity.json`

- **语义：** A0、B1 均加载统一的 FP8 E5M2 无穷编码 `0x7c`，C4 清零后以 rounding mode 5 执行完整浮点 MMA，再存出并 release 27。
- **测试目的：** 覆盖 E5M2 无穷输入的异常分类、FP8 计算路径和较少使用的舍入模式控制位。
- **预期结果：** 30000 周期内观察到 `0x08000000` 且任务窗口 idle，无浮点协议/RTL 错误；没有 `memory_expect`，因此不对 NaN/Inf 的最终存储位型作自动断言。

### `coverage_fp8_e5m2_nan.json`

- **语义：** A0、B1 均加载统一的 FP8 E5M2 NaN 编码 `0x7d`，C4 清零后以 rounding mode 6 执行完整浮点 MMA，再存出并 release 28。
- **测试目的：** 覆盖 E5M2 NaN 识别与传播、FP8 异常选择逻辑及 rounding mode 6 的配置位。
- **预期结果：** 30000 周期内观察到 `0x10000000` 并回到 idle，无断言失败；该 case 只覆盖路径，不逐字节检查最终 NaN payload。

### `coverage_fp8_mma.json`

- **语义：** 加载 8 位 A0、B1 和 FP32 C2，先按 FP8 E5M2、再按 FP8 E4M3 对 C2 连续执行两次 `128x128x64` MMA，随后存储并 release 14。
- **测试目的：** 覆盖两种 FP8 格式之间的类型切换、共同的 FP32 累加通路以及同一 destination 的连续写依赖。
- **预期结果：** 两次 FP8 MMA 和存储在 30000 周期内正常退休，产生 `0x4000`；无固定内存数值检查。

### `coverage_full_transpose.json`

- **语义：** 对 A0、B1 执行 e8 转置加载，所得逻辑形状分别为 `128x64` 和 `64x128`。两组转置前的数据在内存中各有 64 行，每行 128 字节，行距也是 128 字节。C4 清零后执行 `128x128x64` i8 MMA，再存出结果。
- **测试目的：** 覆盖 A/B 两路全尺寸转置、转置后矩阵参与计算的依赖关系，以及转置 fill 到 MMA 的端到端调度路径。
- **预期结果：** 30000 周期内完成加载、计算、存储并观察到 `0x00800000`；不做结果矩阵的数值 golden 比对。

### `coverage_int_mixed_mma.json`

- **语义：** 加载 8 位 A0、B1 和 i32 C2，依次执行 i8×u8、u8×i8、u8×u8 三种 `128x128x64` MMA 到同一 C2，再存出。
- **测试目的：** 覆盖整数源操作数的三种混合符号组合、符号扩展选择以及连续累加到同一目的寄存器的依赖处理。
- **预期结果：** 三次 MMA 和存储在 30000 周期内退休，观察到 release mask `0x8000`；该 case 不验证最终数值。

### `coverage_int_mma.json`

- **语义：** 从非平凡字节模式加载 i8 A0、i8 B1 和 i32 C2，在 128 周期基础响应延迟及 source 相关延迟下执行 `128x128x64` i8×i8 MMA，再存出。
- **测试目的：** 覆盖标准整数 load-compute-store 流程，同时用多个 outstanding 和跨 source 返回时序压力验证 TileLink source 路由、队列和依赖控制。
- **预期结果：** 30000 周期内观察到 `0x10000` 并回到 idle，不能发生响应错配或死锁；无 `memory_expect`，不做结果矩阵逐字节检查。

### `coverage_loaded_fp_specials.json`

- **语义：** A0、B1 加载包含正负有限数、零、非规格化数、无穷和 NaN 的 16 位模式，C4 清零后依次执行 FP16/RNE、BF16/RTZ、FP8-E5M2/RDN、FP8-E4M3/RUP 四次 MMA，再存出。
- **测试目的：** 用真实 LSU 数据同时覆盖多种浮点格式的特殊值分类、四种舍入模式、类型切换和连续累加路径。
- **预期结果：** 20000 周期内所有四次计算完成并观察到 `0x400`，无异常处理相关断言失败；不自动检查最终 NaN payload 或完整数值矩阵。

### `coverage_load_minimal_drain.json`

- **语义：** 分别对 A0、B1、C2 执行 `1x1`、32 位最小加载，随后 release 25，并在完成后额外 drain 512 周期。
- **测试目的：** 覆盖三类矩阵加载的最小合法尺寸、很短事务的收尾状态，以及 release 后 drain 阶段的状态稳定性。
- **预期结果：** 20000 周期内观察到 `0x02000000` 且任务窗口 idle，后续 512 周期不得出现迟到错误、额外事务或断言失败。

### `coverage_lsu_tail_transpose.json`

- **语义：** A0 以 `17x128` e16 转置加载，B1 以 `128x17` e16 转置加载，C4 清零后执行 `k=17` 的 FP16 MMA，再存出完整 FP32 C。
- **测试目的：** 覆盖 e16 转置时 K 维非整块尾部、A/B 两种相反矩阵形状、尾掩码以及转置数据参与浮点计算的依赖。
- **预期结果：** 10000 周期内观察到 `0x20000` 且所有任务退休；无数值 golden 比对，但尾部不得导致越界访问、卡死或断言失败。

### `coverage_matrix_selectors.json`

- **语义：** 第一组加载 A2、B1、C1，计算到 C1 并存出；第二组加载 A0、B2、C3，计算到 C3 并存出。内存响应延迟为 32 周期。
- **测试目的：** 覆盖不同 A/B/C 逻辑选择号、同一 C 的先加载后写回依赖、两组任务在窗口中的相关性，以及物理寄存器选择/回绕路径。
- **预期结果：** 两组 load-MMA-store 均在 20000 周期内完成，观察到 `0x00200000` 并回到 idle；不比较两个输出矩阵的具体内容。

### `coverage_memory_fill_depth.json`

- **语义：** 在 1024 周期固定响应延迟和 source 相关延迟下，连续向 A2、B3、C3 发起三个完整矩阵加载，最后 release 24。
- **测试目的：** 最大化并发 outstanding 读请求，压测 memory fill 队列、TileLink source ID 表、响应重排和三条矩阵加载通路的深度。
- **预期结果：** 30000 周期内所有响应都被正确归属并完成三个加载，观察到 `0x01000000`；不得出现队列溢出、source 错配或死锁。

### `coverage_mma_config_extremes.json`

- **语义：** 直接向 C7 发出两条使用 A3、B2 的 MMA。TF32 使用 `128x128x16`、饱和和 rounding mode 7，BF16 使用 `128x128x32` 和 rounding mode 3。两条归约都占满 K 维的 64 字节，最后 release 10。
- **测试目的：** 重点翻转 MMA 配置寄存器中的类型、维度、矩阵选择、饱和和舍入字段，覆盖控制面极值译码；该 case 不是数值功能测试。
- **预期结果：** 两条配置命令能被调度并在 60000 周期内退休，观察到 `0x400` 且无非法配置或断言错误；不检查结果数据。

### `coverage_same_bank_fill_pressure.json`

- **语义：** 以 128 周期基础响应延迟加载 `1x16` 的 TF32 A2、`16x1` 的 TF32 B3 和 `1x128` 的 C3，再执行 `128x128x16` TF32 MMA 并存出 C3。A2 和 B3 在各自的内存布局中都只有一个 64 字节的行。
- **测试目的：** 以集中在少数行列的加载和随后发出的整块计算覆盖 bank 访问、仲裁和 rounding mode 4。
- **预期结果：** 60000 周期内完成并产生 `0x04000000`，任务窗口最终 idle；无存储数值检查。

### `coverage_same_matrix_load_contention.json`

- **语义：** 在 128 周期基础响应延迟和 `source × 2` 周期附加延迟下，向相同逻辑选择号的 A0、B0、C0 分别加载 `128x64` 的 e8、`64x128` 的 e8 和 `128x128` 的 32 位矩阵。A/B 内存行距分别为 64 和 128 字节。命令发送后固定 drain 4096 周期。
- **测试目的：** 构造相同矩阵选择号上的 A/B/C fill 竞争，覆盖矩阵号译码、不同矩阵文件之间的资源独立性以及长时间 outstanding 压力。
- **预期结果：** 三条加载命令均被接受，4096 周期 drain 内无进展看门狗、内存协议或 RTL 断言报错。该 case 只使用固定观察窗口。

### `coverage_tail_masks_1_2_4_7.json`

- **语义：** 对 A、B、C 三类加载分别构造有效尾长 1、2、4、7：A/C 改变列数，B 改变行数，共 12 个 e8 小矩阵加载，然后 release 29。
- **测试目的：** 系统覆盖常见稀疏尾字节掩码，检查 TileLink 请求大小、byte enable、lane 有效位及 A/B/C 不同布局下的尾部生成逻辑。
- **预期结果：** 12 个加载在 120000 周期内全部退休并产生 `0x20000000`；尾部不能多读、少读或导致协议错误，但不比较矩阵内容。

### `coverage_task_issue_age6.json`

- **语义：** 先连续发送 6 条访问 A 矩阵的完整加载，使后续任务形成等待链；第 7 个位置发送原始 `op=3` 空 payload，再用一组旋转后的同类序列重复一次，最后 release 21。内存响应延迟为 16 周期。
- **测试目的：** 定向构造任务在窗口中等待到 age 6 才具备发射机会的场景，并通过第二轮旋转覆盖环形槽位映射和 age-based issue 选择逻辑。
- **预期结果：** 两轮压力序列均能取得进展，120000 周期内观察到 `0x00200000` 并回到 idle；不能出现老任务饥饿、窗口锁死或错误发射。

### `coverage_task_payload_toggle_threshold.json`

- **语义：** 先向 8 个任务窗口槽位各发送一条 payload 全 1 的原始 `op=3` 命令，再向 8 个槽位各发送 payload 全 0 的命令，最后 release 16。
- **测试目的：** 让每个任务槽位保存的 160 位 AMU payload 经历大范围 1→0 翻转，提升任务窗口 payload 寄存器的 toggle 覆盖并检查环形槽位写入。
- **预期结果：** 16 条原始命令均正常接受和退休，60000 周期内产生 `0x10000`；无功能数值检查，但所有槽位不得因极端 payload 而卡死或触发断言。

### `coverage_task_read_masks.json`

- **语义：** 清零 A0 和 C4，发一条读取 A0/B1、写 C4 的 `128x128x64` i8 MMA，紧接着再发清零 A0 和 B1 的写任务，最后 release 30。
- **测试目的：** 让 MMA 的 A/B 读集合与后继 mzero 的写集合发生 RAW/WAR 相关，覆盖任务窗口的矩阵 read mask 生成和依赖阻塞解除。
- **预期结果：** 后继重写不能破坏在先 MMA 的读依赖，最终所有任务正确退休，60000 周期内观察到 `0x40000000`；不检查 MMA 数值。

### `coverage_task_read_mask_slot0.json`

- **语义：** 首条命令是读取 A0/B1、写 C4 的 `128x128x64` i8 MMA，进入窗口槽 0。随后用两个 mzero 重写 A0、B1，再 release 27。
- **测试目的：** 定向覆盖槽 0 上 MMA 的 A/B read mask 及跨槽依赖阻塞。
- **预期结果：** mzero 必须等待相关读取安全完成，60000 周期内观察到 `0x08000000` 且窗口 idle，无错误越过依赖。

### `coverage_task_read_mask_slot1.json`

- **语义：** 先用一条原始空 `op=3` 命令占据槽 0，使 `128x128x64` i8 MMA 落在槽 1，随后重写 A0、B1 并 release 27。
- **测试目的：** 覆盖任务窗口槽 1 的 read mask 存储、查询和依赖传播，排除只在固定槽位正确的实现。
- **预期结果：** MMA 与后继重写保持正确次序，60000 周期内得到 `0x08000000` 并回到 idle。

### `coverage_task_read_mask_slot3.json`

- **语义：** 用三条原始空命令使 `128x128x64` i8 MMA 进入槽 3，再发送 A0/B1 重写和 release 27。
- **测试目的：** 定向覆盖槽 3 的 A/B read mask 和环形窗口索引译码。
- **预期结果：** 相关任务不得乱序越过，60000 周期内观察到 `0x08000000`，最终窗口为空。

### `coverage_task_read_mask_slot4.json`

- **语义：** 用四条原始空命令使 `128x128x64` i8 MMA 进入槽 4，随后重写 A0、B1 并 release 27。
- **测试目的：** 覆盖窗口后半区起始槽 4 的 read mask、依赖比较和发射逻辑。
- **预期结果：** 依赖约束保持正确，60000 周期内产生 `0x08000000` 且所有任务退休。

### `coverage_task_read_mask_slot5.json`

- **语义：** 用五条原始空命令使 `128x128x64` i8 MMA 进入槽 5，随后重写 A0、B1 并 release 27。
- **测试目的：** 覆盖槽 5 的 read mask 位、后继写冲突检测及环形年龄关系。
- **预期结果：** 后继 mzero 不能提前破坏 MMA 输入，60000 周期内观察到 `0x08000000` 并回到 idle。

### `coverage_task_read_mask_slot6.json`

- **语义：** 用六条原始空命令使 `128x128x64` i8 MMA 进入槽 6。之后的 A0、B1 重写跨越槽 7 到槽 0，最后 release 27。
- **测试目的：** 同时覆盖槽 6 read mask 和窗口尾部回绕时的依赖比较，重点检查跨 7→0 边界的索引逻辑。
- **预期结果：** 回绕后仍保持正确的先读后写顺序，60000 周期内产生 `0x08000000`，无窗口锁死。

### `coverage_task_read_mask_slot7.json`

- **语义：** 用七条原始空命令使 `128x128x64` i8 MMA 进入槽 7。A0、B1 重写分别进入回绕后的槽 0、1，再 release 27。
- **测试目的：** 覆盖末槽 read mask 和最直接的窗口回绕依赖场景，检查槽 7 与槽 0/1 之间的年龄和冲突判断。
- **预期结果：** 依赖顺序正确，60000 周期内观察到 `0x08000000` 且窗口最终 idle。

### `coverage_task_window_pressure.json`

- **语义：** 清零 A0、B1 和 C4-C7 后，连续发出 16 条 `128x128x64` 整数 MMA，轮换 C4-C7、A/B 有无符号组合和饱和配置，最后 release 22。
- **测试目的：** 长时间填满任务窗口和计算队列，覆盖多波次目的寄存器相关、窗口回绕、反压、issue/retire 流程以及类型/饱和控制翻转。
- **预期结果：** 16 条计算不能丢失、重复或死锁，60000 周期内观察到 `0x00400000` 并回到 idle；不做结果矩阵数值检查。

### `coverage_tf32_specials.json`

- **语义：** A0、B1 分别加载 `128x16` 和 `16x128` 的 TF32 数据，预置模式包含正负数、零、非规格化数、无穷和 NaN。C4 清零后分别用 RNE（0）和 RMM（4）执行两次 `128x128x16` MMA，再存出。B1 每个内存行的有效载荷为 64 字节，行距为 512 字节，其中前 32 行读到预置模式，后 96 行读到稀疏内存的默认零值。
- **测试目的：** 覆盖 TF32 特殊值分类、符号和 NaN/Inf 路径，以及两种舍入模式之间的切换和连续累加。
- **预期结果：** 20000 周期内两次计算和存储完成，观察到 `0x40000`；没有固定内存期望，因此只要求无异常处理断言或协议错误。

### `coverage_tf32_transpose_exceptions.json`

- **语义：** A0 转置加载正无穷，B1 转置加载 NaN，所得逻辑形状分别为 `128x16` 和 `16x128`。A/B 转置前在内存中各有 16 行，每行 512 字节，行距也是 512 字节。C4 清零后以 TF32、rounding mode 3 执行 `128x128x16` MMA 并存出。
- **测试目的：** 把转置 LSU 和 TF32 异常值传播组合起来，覆盖转置后的 Inf/NaN 分类、矩阵路由及浮点异常选择。
- **预期结果：** 30000 周期内观察到 `0x02000000` 并回到 idle，无转置或异常路径断言失败；不检查最终 NaN 位型。

### `coverage_tf32_uniform_exceptions.json`

- **语义：** A0 加载 `128x16` 的 TF32 负无穷数据，B1 加载 `16x128` 的 TF32 数据。B1 每个内存行的有效载荷为 64 字节，行距为 512 字节，前 32 行读到预置的负 NaN，后 96 行读到默认零值。C4 清零后以 rounding mode 2 执行 `128x128x16` TF32 MMA 并存出。
- **测试目的：** 定向覆盖带负号的 TF32 Inf/NaN 输入、异常传播和向下舍入控制路径。
- **预期结果：** 20000 周期内完成并观察到 `0x00100000`，无浮点异常相关错误；不逐字节检查输出。

### `coverage_transpose_latency_mix.json`

- **语义：** 依次对 A0、B1、C2 发起三个 `17x17` e16 转置加载，不发 release，命令结束后固定 drain 320 周期。
- **测试目的：** 覆盖三类目标的中小尺寸转置延迟差异、非整块尾部和多个转置任务连续进入流水线时的收尾行为。
- **预期结果：** 三条命令均正常握手，320 周期 drain 内不得出现协议错误、迟到断言或死锁；该 case 不检查 completion 和矩阵数值。

### `coverage_transpose_minimal_drain.json`

- **语义：** 分别对 A0、B1 发起 `1x1`、32 位转置加载，随后 release 26，并额外 drain 512 周期。
- **测试目的：** 覆盖转置 LSU 的最小合法尺寸、短任务完成路径及 release 后内部转置流水线的完全排空。
- **预期结果：** 20000 周期内观察到 `0x04000000`，任务窗口 idle；后续 512 周期不得产生迟到事务或断言失败。

### `coverage_true_e4_lsu.json`

- **语义：** 使用 `element_width=7` 的真实 e4 编码，对 A1、B2、C3 执行 `17x17` 加载，再把 C3 存到 `0xe40000`；响应带 64 周期基础延迟和 source×3 延迟。
- **测试目的：** 覆盖真实 4-bit 元素的打包/拆包、奇数行列尾 nibble、A/B/C 路由、C store，以及 outstanding 返回重排。
- **预期结果：** 120000 周期内四条 LSU 操作全部退休并观察到 `0x04000000`，无 source 错配或尾部断言；未设置内存逐字节期望。

### `coverage_zero_seeded_fp_mma.json`

- **语义：** 用 mzero 将 A0、B1、C4 全部清零。FP16 和 BF16 各执行一次 `128x128x32` MMA，随后 FP8 E5M2 和 FP8 E4M3 各执行一次 `128x128x64` MMA。存出 C4 后 release 12。
- **测试目的：** 在确定为零的输入上覆盖四种浮点数据类型的计算译码、流水线选择和连续写依赖，同时避免 LSU 数据不确定性。
- **预期结果：** 20000 周期内四次 MMA 与存储正常完成并产生 `0x1000`；逻辑上结果应保持为零，但 JSON 未配置 `memory_expect`，框架不做字节断言。

### `coverage_zero_seeded_int_mma.json`

- **语义：** 清零 A0、B1、C4 后，依次执行 i8×i8、带饱和的 i8×u8、u8×i8、u8×u8 四次 `128x128x64` MMA，再存出并 release 11。
- **测试目的：** 覆盖整数符号组合、饱和控制和连续目的依赖，使用零输入让所有路径在无溢出噪声下稳定执行。
- **预期结果：** 20000 周期内所有操作完成并观察到 `0x800`；逻辑结果应为零，但该 case 没有 `memory_expect`，不自动比较输出字节。

### `nemu_golden_smoke.json`

- **语义：** 加载 `8x64` 的 u8 A0 和 `64x128` 的 u8 B1，清零 C0，执行 `8x128x64` u8×u8→i32 MMA，存到 `0x804000`，最后 release 3。
- **测试目的：** 为可选 NEMU golden provider 提供最小但完整的整数 load-zero-MMA-store 序列，验证 decoded operation 能被参考模型消费并生成 store 行期望。
- **预期结果：** 普通运行时只要求 10000 周期内观察到 `0x8` 并回到 idle；使用 `--nemu-golden-library` 时，NEMU 生成的每个存储行会转成 byte-exact scoreboard 期望，DUT 在 `0x804000` 开始的结果必须与参考模型完全一致。

### `task_controller_operation_classes.json`

- **语义：** 顺序执行 A load、B load、C load、C store、普通矩阵 mzero（matrix 3）、累加矩阵 mzero（matrix 6）、MMA 和 release 9，集中包含所有语义操作类别。
- **测试目的：** 作为任务控制器的操作分类 smoke case，验证四类 LSU 方向/目标、两类清零选择、计算和释放命令都能被译码、入窗、发射并退休。
- **预期结果：** 在 20000 周期内累计观察到 release mask `0x200`，且窗口经历 busy 后回到 idle；无固定内存数值检查。

## VCS 专用 Case（`vcs/cases/`）

以下 case 使用外部 TileLink 时序、matrix ingress 或运行时 reset，只由 VCS DPI runner 执行。除统一的 completion 条件外，列出的 `coverage_goals` 也是强制通过条件。

### `coverage_transport_a_backpressure.json`

- **语义：** 在第一笔 TileLink A 请求之前将外部 `a_ready` 拉低 4 周期，然后执行 A0、B1、C2 三个 `1x1` 最小加载和 release 25，完成后 drain 256 周期。
- **测试目的：** 验证 DUT 在 A 通道反压期间保持请求有效载荷稳定，并在 ready 恢复后只握手一次；定向命中外部 A backpressure 路径。
- **预期结果：** 自检查目标 `a_stalled` 必须命中，20000 周期内观察到 `0x02000000` 并回到 idle，三笔请求不得丢失或重复。

### `coverage_transport_ab_matrix_payload_sweep.json`

- **语义：** 交替对 A、B 发起 16 个 `1x1` e8 加载，矩阵号按 0-3 循环；每笔真实 Get 不走普通 D 返回，而通过 matrix ingress 立即返回 64 字节全 0/全 1 交替 payload，最后 release 26。
- **测试目的：** 覆盖 A/B matrix ingress 的 source 派生、目标矩阵选择、连续 payload 大幅翻转和多次响应握手，提升 A/B 相关 matrix data/channel 的 toggle 覆盖。
- **预期结果：** `matrix_response_seen` 必须命中，16 个 matrix response 均能被消费；80000 周期内观察到 `0x04000000` 且无普通 D/matrix 双重响应或 source 路由错误。

### `coverage_transport_cross_source_reorder.json`

- **语义：** 执行三个最小 A/B/C 加载；强制第 0 笔请求延迟 128 周期、第 1 笔仅延迟 4 周期，使不同 TileLink source 的响应次序与请求次序相反，最后 release 25。
- **测试目的：** 验证外部 D 响应合法跨 source 乱序时，DUT 能按 source ID 正确归属数据和完成状态，而不是依赖全局 FIFO 顺序。
- **预期结果：** `cross_source_reordered` 必须命中，20000 周期内得到 `0x02000000` 并回到 idle；不得发生响应串线、任务提前完成或丢请求。

### `coverage_transport_matrix_payload_sweep.json`

- **语义：** 对 C0 连续发起 20 个 `1x1`、32 位加载；所有 Get 都通过 matrix ingress 返回，64 字节 payload 在全 0 和全 1 之间交替，最后 release 27。
- **测试目的：** 对 C/acc matrix ingress 数据寄存器进行高强度 payload 翻转，覆盖连续 20 次请求的 source/channel 派生、响应接收和 C fill 路径。
- **预期结果：** `matrix_response_seen` 必须命中且所有 matrix response 被正确消费，80000 周期内观察到 `0x08000000`；不得出现响应遗漏、重复或通道冲突。

### `coverage_transport_matrix_priority.json`

- **语义：** 第 0 笔 A load 在延迟 128 周期后通过 matrix ingress 返回；第 1 笔 B load 的普通 D 响应延迟 127 周期，使两类响应在同一时段竞争，之后还有 C load 和 release 25。
- **测试目的：** 定向制造 matrix response 与普通 D response 的 race，验证 TestTop/CUTE 接口在同时有效时的优先级、握手保持和两条返回路径都不会丢数据。
- **预期结果：** `matrix_response_seen` 与 `matrix_response_raced` 两个目标都必须命中；20000 周期内观察到 `0x02000000`，完成后 drain 256 周期且无响应冲突错误。

### `coverage_transport_runtime_reset.json`

- **语义：** 连续发送多条 A 最小加载；第一笔 A 请求握手后，两个 TestTop reset 输入被拉高 3 周期并取消 outstanding 响应，reset 后继续发送 B0 加载和 release 26。
- **测试目的：** 覆盖存在未完成 TileLink 事务时的运行时 reset，验证 outstanding 状态被清理、接口恢复后可重新接受任务，并检查 reset 前后的任务/响应不会混淆。
- **预期结果：** `runtime_reset_seen` 和 `reset_with_outstanding_seen` 必须同时命中；reset 后序列能继续前进，在 30000 周期内观察到 `0x04000000` 并最终 idle，不能收到被取消的旧响应或发生状态污染。
