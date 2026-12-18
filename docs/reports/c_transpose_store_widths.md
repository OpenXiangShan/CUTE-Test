# 128×128 e8、e16 转置 C Store 按 e32 写回

**按实际行长设置步长会触发断言，增至 512 字节后任务正常释放，但 128 行的填充区全部被覆盖。** [原用例](../../stimuli/cases/shared/c_transpose_store_widths.json)在 Verilator `TestTop` 上复现（CUTE `9daeab6`，Legacy ACC）。

```bash
CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/c_transpose_store_widths.json
```

## 失败特征

分别单跑 e8 和 e16 转置写回，步长 128 和 256 字节均满足 64 字节对齐，却都在 `AccMemoryLS.scala:952` 触发 `Unaligned or overlapping ACC store rows`。

将步长改为 512 字节，目标区预填 `0xa5`，再写回清零后的 C4。三种位宽每行都发出 8 个 64 字节 PutFull，关闭转置后结果相同。

| 位宽 | 每行应写 / 实写字节 | 总计多写字节 | 首个被覆盖的填充字节 |
| --- | ---: | ---: | --- |
| e8 | 128 / 512 | 49,152 | `0x7a0080`：`a5 → 00` |
| e16 | 256 / 512 | 32,768 | `0x7b0100`：`a5 → 00` |
| e32 对照 | 512 / 512 | 0 | 全部匹配 |

## 原因与修复建议

外部 CUTE 的 `TaskController.scala:1065–1074` 已译出指令位宽，但 `AccMemoryLS.scala:229–238,814–818` 未将其传给 `driveAccStore`。该函数固定按 `ResultWidthByte=4` 计算行长，要求步长至少为 `128 × 4 = 512` 字节，写掩码全开（929–969 行）。

建议将指令位宽传入 `driveAccStore`，据此计算行长、转置粒度、请求数和写掩码。若仅支持 e32，应在发出写请求前拒绝窄位宽。
