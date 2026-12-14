# 16×16 e32 C Store 从第 9 行起读错累加器地址

**非转置 C Store 写齐了 16 行，但后 8 行写入的是前 8 行右侧相邻 16 列的旧值。** 在 CUTE `9dde3ae` 的本地 `TestTop`（`A1BLCL1CS2`）上，两个用例在 Verilator 各连续复现 5 次，VCS 的报错地址和数值一致。

```bash
CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/c_store_16x16.json
make case CASE=stimuli/repro/c_store_16x16.json
```

## 失败特征

两例均以 64 字节步长加载并写回 C0，目标区预填 `0xa5`。任务正常释放并回到空闲，TileLink 的 16 个 PutFull 地址均正确。Verilator 额外逐字节比对确认：前 512 字节全对，后 512 字节全错，首错为 `C[8,0]`（`0x4b0000 + 8×64 = 0x4b0200`）。

| 用例 | 后 8 行期望字节 | 后 8 行实际字节 |
| --- | --- | --- |
| [回归：先清零 C0，再逐行加载不同值](../../stimuli/cases/shared/c_store_16x16.json) | `0x09`–`0x10` | 全为 `0x00` |
| [定位：先用 8×32 Load 标记前 8 行的列 16–31](../../stimuli/repro/c_store_16x16.json) | 全为 `0x22` | 逐行命中标记 `0x80`–`0x87` |

保持 16×16 Load 不变，仅将 Store 扩为 16×128（步长 512 字节），每行前 16 列全部正确，说明后 8 行已正确加载。8×16 同尺寸读写也通过。

## 原因与修复建议

外部 CUTE 的 `src/main/scala/MultiChannelAccMLS.scala` 对同一行组使用了两种 bank 内地址：

- **Load（518–519、675 行）**：每 8 行换组，组间距为 16 个条目。每行 64 字节占两个 32 字节条目，因此各 bank 先写 `0,1`，再写 `16,17`。
- **Store（880–886、998 行）**：非转置时直接用 `TotalScpReadCount` 作读地址，依次读 `0,1,2,3`。条目 `2,3` 对应前 8 行的列 16–31，恰好是标记所在位置。

建议让 Store 复用 Load 的地址映射：`行组 × (Tensor_MN / Matrix_MN) + 组内条目偏移`。每读完当前行的有效条目就切到下一行组的基址，读次数仍按实际行宽计算。修复后应同时通过上述两例及 8×16、16×128 对照。
