# CUTE Test

CUTE Test 是 CUTE 矩阵加速器的 RTL 仿真与验证框架。它使用 Verilator 或 Synopsys VCS 运行 JSON 指令序列并收集覆盖率，提供随机激励生成工具，也可接入 NEMU 进行结果比对或运行裸机工作负载。

## 快速构建

需要 GNU Make、CMake 3.27 或更新版本、JDK、Mill、C++ 编译器，以及所选仿真器。Verilator 构建需要支持 C++17 的编译器；使用 VCS 需要可用的许可证。默认启用框架自测，需要 Python 3.7 或更新版本。

在本仓库根目录执行。`CUTE_PATH` 指向单独检出的 CUTE 源码目录，其中应包含 `build.sc` 和 `src/test/scala/TestTop.scala`。

```bash
# 构建 Verilator 仿真器（默认后端）
make CUTE_PATH=/path/to/CUTE build

# 或构建 VCS 仿真器
make CUTE_PATH=/path/to/CUTE BACKEND=vcs build
```

`build` 会按需生成 RTL 到 `build/rtl/`，然后调用 CMake 配置并编译。仿真器分别输出到 `build/verilator/` 和 `build/vcs/`。

- `TOP=TestTopWithL2`：使用带 L2 的顶层，默认为 `TestTop`。
- `JOBS=8`：设置构建并行度，默认值为 `8`。
- `BUILD_TESTING=OFF`：只构建仿真器，跳过框架自测。

构建后，可以用 `make CUTE_PATH=/path/to/CUTE case CASE=/path/to/case.json` 运行单个 JSON 用例，无需注册到 CTest。其他目标和选项见 `make help`。
