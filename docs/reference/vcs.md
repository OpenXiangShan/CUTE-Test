# VCS 后端

使用 Makefile 进行构建时指定 `BACKEND=vcs` 即可启用。构建系统从当前环境查找 `vcs`，覆盖率测试额外需要 `urg` 和 `awk`。DPI 使用 CMake 选定的 C++ 编译器，可在首次配置时用 `CXX=/path/to/g++` 指定与本机 VCS 兼容的版本。

```bash
make CUTE_PATH=/path/to/CUTE BACKEND=vcs build
make CUTE_PATH=/path/to/CUTE BACKEND=vcs SUITE="shared vcs" test JOBS=8
make CUTE_PATH=/path/to/CUTE BACKEND=vcs case CASE=/path/to/case.json
make CUTE_PATH=/path/to/CUTE BACKEND=vcs SUITE="shared vcs" coverage
```

VCS 的编译日志为 `compile.log`，单例日志在相应构建目录的 `runs/<CTest 名称>/simulation.log`。

## 覆盖率

VCS 和 URG 共用 `src/vcs/policy/cute_coverage.hier`，统计 CUTE 核心和 TileLink 适配器。构建程序会在私有 RTL 副本中给“非综合块”添加覆盖率 pragma，保留其中的断言。每个 CTest 用例生成独立的覆盖率数据库，最终报告为 `build/vcs-coverage/report/dashboard.html`。

默认应用“FSM 排除项”功能，会验证生成 RTL 的 SHA-256，并检查 URG 报告中的 FSM 及转换计数。可加 `CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=OFF` 关闭此功能。

## NEMU 接口

`TestTop` 支持 `make BACKEND=vcs test NEMU=golden`、`make BACKEND=vcs case NEMU=golden CASE=/path/to/case.json` 和 `make BACKEND=vcs ctrl-workloads` 等测试。控制模式使用默认构建生成的独立 DPI 二进制，也可直接调用：

```bash
build/vcs/nemu-ctrl/simv +CUTE_NEMU_CTRL=/absolute/path/to/ctrl.so \
  +CUTE_WORKLOAD=/absolute/path/to/nemu_ctrl_smoke.bin
```
