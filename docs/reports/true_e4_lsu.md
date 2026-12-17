# 17×17 e4 C Store 触发整拍断言

**A、B、C 三条 Load 均可完成，写回 17 列 C 矩阵时触发断言。** [原用例](../../stimuli/cases/shared/true_e4_lsu.json)在 Verilator `TestTop` 上复现（CUTE `9daeab6`，Legacy ACC）。

```bash
make case CASE=stimuli/cases/shared/true_e4_lsu.json
```

## 失败特征

- `store-c-e4` 在 `AccMemoryLS.scala:947` 触发 `ACC store needs nonempty full beats`。仅将 Store 步长从 64 字节增至 128 字节，仍触发同一断言。
- 移除 Store，或仅将 Store 从 17 列改为 16 列，任务均可正常释放。用例只检查任务完成，无法据此确认 e4 数据打包正确。

## 原因与修复建议

外部 CUTE 的 `src/main/scala/AccMemoryLS.scala:946–947` 按 e32 计算，每个 64 字节请求容纳 16 个元素。由于没有尾拍写掩码，Store 要求 `cols % 16 == 0`，17 列无法通过检查。

打包 e4 每行 17 个元素只占 9 字节，末字节仅 4 位有效。建议按指令位宽计算行长和尾拍掩码，逐行核对末尾半字节及填充区。
