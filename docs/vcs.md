# VCS 后端

在已配置 VCS 工具和许可证的机器上直接执行 Make。构建系统从当前环境查找 `vcs`，覆盖率还需要 `urg` 和 `awk`。DPI 使用 CMake 选定的 C++ 编译器；可在首次配置时用 `CXX=/path/to/g++` 指定与本机 VCS 兼容的版本。

```bash
make CUTE_PATH=/path/to/CUTE BACKEND=vcs build
make CUTE_PATH=/path/to/CUTE BACKEND=vcs test JOBS=8
ctest --test-dir build/vcs -R '^vcs\.coverage_transport_a_backpressure$' --output-on-failure
make CUTE_PATH=/path/to/CUTE BACKEND=vcs case CASE=/path/to/case.json
make CUTE_PATH=/path/to/CUTE BACKEND=vcs coverage
```

`BACKEND=verilator` 是默认值。两个后端共用 `build/rtl/`，常规构建分别使用 `build/verilator/` 和 `build/vcs/`，覆盖率构建分别使用 `build/verilator-coverage/` 和 `build/vcs-coverage/`。CTest 负责并行运行，`JOBS` 也用于 VCS 编译并行度。VCS 的编译日志为 `compile.log`，单例日志在相应构建目录的 `runs/<CTest 名称>/simulation.log`。

`TestTop` 运行共享和 VCS 专用用例；`MXFP4=ON` 还需支持 MXFP4 的 RTL。`TOP=TestTopWithL2` 切换至 CHI 测试台，运行共享用例。VCS 的 `coverage` 目前仅支持 `TestTop`；`TRACE=ON` 是 Verilator 的 VCD 构建选项。可通过 `ctest --test-dir build/vcs -L '^vcs$' --output-on-failure` 只运行已经构建好的 VCS 专用套件。

## 覆盖率

VCS 和 URG 共用 `src/vcs/policy/cute_coverage.hier`，统计 CUTE 核心和 TileLink 适配器。构建在私有 RTL 副本中给非综合块加覆盖率 pragma，保留其中的断言。每个 CTest 用例生成独立的覆盖率数据库，最终报告为 `build/vcs-coverage/report/dashboard.html`。

默认不应用历史 FSM 排除项。如需使用已审核的规则，可加 `CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=ON`；启用后会验证生成 RTL 的 SHA-256，并检查 URG 报告中的 FSM 及转换计数。

## NEMU 接口

`TestTop` 支持 `make BACKEND=vcs test NEMU=golden`、`make BACKEND=vcs case NEMU=golden CASE=/path/to/case.json` 和 `make BACKEND=vcs ctrl-workloads`。控制模式使用默认构建生成的独立 DPI 二进制，也可直接调用：

```bash
build/vcs/nemu-ctrl/simv +CUTE_NEMU_CTRL=/absolute/path/to/ctrl.so \
  +CUTE_WORKLOAD=/absolute/path/to/nemu_ctrl_smoke.bin
```

provider 构建、外部库覆盖和用例选择见 `docs/nemu.md`。
