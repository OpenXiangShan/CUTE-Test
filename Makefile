.DEFAULT_GOAL := test

# User settings. Set CUTE_PATH to the checkout that provides the test top.
CUTE_PATH		?=
BACKEND			?= verilator
TOP 			?= TestTop
JOBS 			?= 8
TRACE 			?= OFF
BUILD_TESTING	?= OFF
BUILD_TYPE		?= Release
SUITE			?= shared

# Optional tool settings.
MILL_HOME 		?= $(HOME)
RTL_PRINTF 		?= OFF
CMAKE_ARGS 		?=
CASE			?=

# Golden comparisons run under test and case; ctrl-workloads always uses Control.
NEMU            ?= off
NEMU_DIR        ?= $(root)/third_party/NEMU
NEMU_GOLDEN_LIB ?= $(root)/third_party/riscv64-nemu-golden-so
NEMU_CTRL_LIB   ?= $(nemu_dir)/build/riscv64-nemu-interpreter-so

# Build paths.
root 			:= $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
build_dir 		:= $(root)/build
rtl_dir 		:= $(build_dir)/rtl
nemu_dir        := $(abspath $(NEMU_DIR))
nemu_stamp      := $(build_dir)/.nemu-config
cute_dir 		:= $(if $(strip $(CUTE_PATH)),$(abspath $(CUTE_PATH)))
top_sv 			:= $(rtl_dir)/$(TOP).sv
coverage_mode	:= $(if $(filter coverage,$(MAKECMDGOALS)),ON,OFF)
sim_dir         := $(build_dir)/$(BACKEND)$(if $(filter ON,$(coverage_mode)),-coverage)

# A different checkout, top, or Mill home invalidates the generated RTL.
rtl_id 			:= $(shell printf '%s\n' "$(cute_dir)" "$(TOP)" "$(MILL_HOME)" | cksum | cut -d ' ' -f 1)
rtl_stamp   	:= $(rtl_dir)/.generated-$(rtl_id)
scala_dirs 		:= $(addprefix $(cute_dir)/,src coupledL2/src XSAICache/src rocket-chip/src utility/src)
# Track directories as well as Scala files so additions and removals are picked up.
rtl_inputs 		:= $(shell find $(scala_dirs) \( -type d -o -name '*.scala' -type f \) 2>/dev/null)
rtl_inputs 		+= $(wildcard $(addprefix $(cute_dir)/,build.sc common.sc .mill-version \
	scripts/gen_sep_mem.sh scripts/vlsi_mem_gen))

# Derived settings.
backend_args    := -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
sequence_runner := $(sim_dir)/cute_sequence_runner
ctrl_runner     := $(sim_dir)/cute_nemu_ctrl_runner
ifeq ($(BACKEND),vcs)
backend_args    := -DCUTE_VCS_JOBS="$(JOBS)"
sequence_runner := $(sim_dir)/simv
ctrl_runner     := $(sim_dir)/nemu-ctrl/simv
endif
nemu_test_env   := NEMU_TEST_MODE="$(NEMU)" NEMU_GOLDEN_LIB="$(NEMU_GOLDEN_LIB)" NEMU_BASE_DIR="$(CURDIR)"

.PHONY: init rtl rtl-force check-cute force-rtl build check-test-mode test case coverage \
	clean help nemu-golden nemu-ctrl ctrl-workloads

init:
	git submodule update --init --recursive

# Serialize the modes because they share NEMU's .config and build directory.
nemu-golden nemu-ctrl: nemu-%:
	@mkdir -p "$(build_dir)"
	@set -eu; { \
		flock 9; \
		export NEMU_HOME="$(nemu_dir)" CCACHE_DIR="$(build_dir)/nemu-ccache"; \
		unset MAKEFLAGS MFLAGS; \
		defconfig=riscv64-matrix-xs-$*_defconfig; \
		if [ "$$(cat "$(nemu_stamp)" 2>/dev/null)" != "$(nemu_dir):$*" ] || \
		   [ ! -f "$(nemu_dir)/.config" ] || [ "$(nemu_dir)/.config" -nt "$(nemu_stamp)" ] || \
		   [ ! -f "$(nemu_dir)/configs/$$defconfig" ] || \
		   [ "$(nemu_dir)/configs/$$defconfig" -nt "$(nemu_stamp)" ]; then \
			rm -f "$(nemu_stamp)"; \
			$(MAKE) -C "$(nemu_dir)" git_commit= "$$defconfig"; \
			printf '%s\n' '$(nemu_dir):$*' > "$(nemu_stamp)"; \
		fi; \
		$(MAKE) -C "$(nemu_dir)" git_commit= -j$(JOBS); \
	} 9>"$(build_dir)/.nemu.lock"

# RTL generation
rtl rtl-force: $(rtl_stamp)

ifneq ($(filter rtl-force,$(MAKECMDGOALS)),)
$(rtl_stamp): force-rtl
endif

check-cute:
	@test -n "$(cute_dir)" || { echo 'error: set CUTE_PATH to a CUTE checkout' >&2; exit 2; }
	@test -f "$(cute_dir)/build.sc" || { echo 'error: build.sc not found in $(cute_dir)' >&2; exit 2; }
	@test -f "$(cute_dir)/src/test/scala/$(TOP).scala" || { \
		echo 'error: $(TOP).scala not found under $(cute_dir)/src/test/scala' >&2; exit 2; }
	@test -x "$(cute_dir)/scripts/gen_sep_mem.sh" && test -x "$(cute_dir)/scripts/vlsi_mem_gen" || { \
		echo 'error: CUTE memory generators are missing or not executable' >&2; exit 2; }

$(rtl_stamp): $(rtl_inputs) | check-cute
	cmake -E remove_directory "$(rtl_dir)"
	mkdir -p "$(rtl_dir)"
	cd "$(cute_dir)" && \
		JAVA_TOOL_OPTIONS="$${JAVA_TOOL_OPTIONS:+$$JAVA_TOOL_OPTIONS }-Duser.home=$(MILL_HOME)" \
		mill -i --home "$(MILL_HOME)" CUTE.test.runMain "cute.$(TOP)" \
		-td "$(rtl_dir)" --target systemverilog --split-verilog
	"$(cute_dir)/scripts/gen_sep_mem.sh" "$(cute_dir)/scripts/vlsi_mem_gen" \
		"$(top_sv).conf" "$(rtl_dir)"
	@touch "$@"

# Simulator build and regression
build: rtl
	cmake -S "$(root)" -B "$(sim_dir)" \
		$(backend_args) -DCMAKE_BUILD_TYPE="$(BUILD_TYPE)" $(CMAKE_ARGS) \
		-DCUTE_BACKEND="$(BACKEND)" -DBUILD_TESTING="$(BUILD_TESTING)" \
		-DCUTE_TEST_TOP="$(TOP)" 	-DCUTE_RTL_DIR="$(rtl_dir)" \
		-DCUTE_TRACE="$(TRACE)"  	-DCUTE_RTL_PRINTF="$(RTL_PRINTF)" \
		-DCUTE_SUITE="$(SUITE)" 	-DCUTE_COVERAGE="$(coverage_mode)"
	cmake --build "$(sim_dir)" --parallel $(JOBS)

check-test-mode:
	@case "$(NEMU)" in off|golden) ;; *) echo 'error: test, case, and coverage accept NEMU=off or NEMU=golden' >&2; exit 2;; esac
	@if [ "$(NEMU):$(BACKEND):$(TOP)" = golden:vcs:TestTopWithL2 ]; then \
		echo 'error: NEMU=golden with VCS requires TestTop' >&2; exit 2; fi

case: check-test-mode build
	@test -f "$(CASE)" || { echo 'error: set CASE to an existing JSON file' >&2; exit 2; }
	$(nemu_test_env) \
		cmake "-DBUILD_DIR=$(sim_dir)" "-DBACKEND=$(BACKEND)" "-DSIMULATOR=$(sequence_runner)" \
			"-DCOVERAGE=$(coverage_mode)" "-DCASE_FILE=$(CASE)" -DTEST_NAME=case \
			-P "$(root)/cmake/run_test.cmake"

test: check-test-mode build
	$(nemu_test_env) \
		ctest --test-dir "$(sim_dir)" --output-on-failure --no-tests=error --parallel $(JOBS)

coverage: check-test-mode build
	cmake --build "$(sim_dir)" --target cute_coverage_clean
	@set +e; \
	$(nemu_test_env) \
		ctest --test-dir "$(sim_dir)" --output-on-failure --no-tests=error --parallel $(JOBS); test_status=$$?; \
	cmake --build "$(sim_dir)" --target cute_coverage; report_status=$$?; \
	if [ "$$test_status" -ne 0 ]; then exit "$$test_status"; fi; \
	exit "$$report_status"

ifeq ($(TOP),TestTop)
ctrl-workloads: build
	$(MAKE) -C "$(root)/stimuli/workloads" "OUT_DIR=$(build_dir)/workloads"
	NEMU_CTRL_LIB="$(NEMU_CTRL_LIB)" NEMU_BASE_DIR="$(CURDIR)" \
		cmake "-DBUILD_DIR=$(sim_dir)" "-DBACKEND=$(BACKEND)" -DMODE=ctrl \
			"-DSIMULATOR=$(ctrl_runner)" "-DWORKLOAD=$(build_dir)/workloads/nemu_ctrl_smoke.bin" \
			-DTEST_NAME=nemu.ctrl.smoke -P "$(root)/cmake/run_test.cmake"
else
ctrl-workloads:
	@echo 'error: ctrl-workloads requires TOP=TestTop' >&2; exit 2
endif

clean:
	cmake -E remove_directory "$(build_dir)"

help:
	@printf '%s\n' \
		'Usage: make CUTE_PATH=/path/to/CUTE [target] [NAME=value ...]' \
		'' \
		'  rtl          Generate split SystemVerilog when needed' \
		'  rtl-force    Regenerate RTL even if it is current' \
		'  build        Generate RTL, configure, and build the selected simulator' \
		'  test         Build and run the local tests (default)' \
		'  case         Build and run one JSON file (CASE=path/to/case.json)' \
		'  coverage     Run local tests and generate a coverage report' \
		'  nemu-golden  Build the golden provider with the NEMU Makefile' \
		'  nemu-ctrl    Build the control provider with the NEMU Makefile' \
		'  ctrl-workloads  Build the RISC-V smoke workload and run it with NEMU Control' \
		'  clean        Remove generated files under build/' \
		'' \
		'  BACKEND=verilator (or vcs), TOP=TestTop (or TestTopWithL2), JOBS=8' \
		'  NEMU=golden enables golden comparisons for test, case, and coverage' \
		'  TRACE=OFF, RTL_PRINTF=OFF (set to ON to enable)' \
		'  NEMU_DIR selects the NEMU checkout (default: third_party/NEMU)' \
		'  SUITE=shared selects RTL suites: shared, vcs, int4, scale' \
		'  Select multiple suites with SUITE="shared scale"' \
		'  BUILD_TESTING=OFF disables harness self-tests; SUITE still selects RTL tests' \
		'  BUILD_TYPE=Release by default; use BUILD_TYPE=Debug for debugging' \
		'  MILL_HOME defaults to HOME; CMAKE_ARGS passes extra CMake options'
