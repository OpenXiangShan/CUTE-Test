SHELL := /bin/bash
.DEFAULT_GOAL := test

PROJECT_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))

# Required: path to the CUTE checkout that provides cute.TestTop.
CUTE_PATH ?=
CUTE_PATH_ABS := $(if $(strip $(CUTE_PATH)),$(abspath $(CUTE_PATH)))
CUTE_TEST_TOP ?= TestTop
CUTE_TEST_MAIN ?= cute.$(CUTE_TEST_TOP)
CUTE_TEST_MILL_HOME ?= $(HOME)

CUTE_TEST_BUILD_ROOT ?= $(PROJECT_ROOT)/build
CUTE_TEST_RTL_DIR ?= $(CUTE_TEST_BUILD_ROOT)/rtl
CUTE_TEST_CMAKE_BUILD ?= $(CUTE_TEST_BUILD_ROOT)/cmake
CUTE_TEST_CONFIG_ID := $(shell \
	printf '%s\n' '$(CUTE_PATH_ABS)|$(CUTE_TEST_MAIN)' | cksum | awk '{print $$1}')
CUTE_TEST_RTL_STAMP := $(CUTE_TEST_RTL_DIR)/.generated-$(CUTE_TEST_CONFIG_ID)

CUTE_TEST_MAX_BUILD_JOBS ?= 64
CUTE_TEST_JOBS ?= 64

CUTE_TEST_MAX_RUN_JOBS ?= 128
CUTE_TEST_RUN_JOBS ?= $(shell \
	jobs=$$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1); \
	if [ "$$jobs" -gt "$(CUTE_TEST_MAX_RUN_JOBS)" ]; then jobs=$(CUTE_TEST_MAX_RUN_JOBS); fi; \
	printf '%s' "$$jobs")

CUTE_MXFP4 ?= OFF
CUTE_TEST_TRACE ?= OFF
CUTE_TEST_COVERAGE ?= OFF
CUTE_TEST_RTL_PRINTF ?= OFF
CUTE_TEST_THREADS ?= 1
CUTE_TEST_BUILD_TESTS ?= ON
CUTE_BUILD_NEMU_GOLDEN_PROVIDER ?= OFF
BACKEND ?= verilator
BACKEND_VCS ?= 0

NEMU_DIR := $(PROJECT_ROOT)/third_party/NEMU
NEMU_GOLDEN_DIR := $(NEMU_DIR)
NEMU_CTRL_DIR := $(NEMU_DIR)
NEMU_BUILD_JOBS ?= 8
NEMU_GOLDEN_BUILD_JOBS ?= $(NEMU_BUILD_JOBS)
NEMU_CTRL_BUILD_JOBS ?= $(NEMU_BUILD_JOBS)
NEMU_CCACHE_DIR ?= $(CUTE_TEST_BUILD_ROOT)/nemu-ccache
NEMU_GOLDEN_CCACHE_DIR ?= $(NEMU_CCACHE_DIR)
NEMU_CTRL_CCACHE_DIR ?= $(NEMU_CCACHE_DIR)
NEMU_CTRL_WORKLOAD ?= $(PROJECT_ROOT)/workloads/nemu_ctrl_smoke.bin
NEMU_CTRL_COMMAND_TIMEOUT ?= 4096
NEMU_CTRL_RELEASE_TIMEOUT ?= 10000
NEMU_CTRL_LOG ?=
NEMU_CTRL_LOG_ARG := $(if $(strip $(NEMU_CTRL_LOG)),--log "$(abspath $(NEMU_CTRL_LOG))")
NEMU_CTRL_SO ?= $(NEMU_CTRL_DIR)/build/riscv64-nemu-interpreter-so
NEMU_CTRL_VCS_TOOLSET ?= devtoolset-11
NEMU_CTRL_VCS_BUILD_DIR ?= $(NEMU_CTRL_DIR)/build/vcs-ctrl-$(NEMU_CTRL_VCS_TOOLSET)
NEMU_CTRL_VCS_SO ?= $(NEMU_CTRL_VCS_BUILD_DIR)/riscv64-nemu-interpreter-so
NEMU_CTRL_VCS_TOOLS_DIR ?= $(NEMU_CTRL_DIR)/build/vcs-tools-$(NEMU_CTRL_VCS_TOOLSET)
NEMU_CTRL_VCS_FIXDEP ?= $(NEMU_CTRL_VCS_TOOLS_DIR)/fixdep/fixdep
NEMU_CTRL_DEFCONFIG := $(NEMU_CTRL_DIR)/configs/riscv64-matrix-xs-ctrl_defconfig
NEMU_GOLDEN_SO ?= $(NEMU_GOLDEN_DIR)/build/riscv64-nemu-golden-so
NEMU_GOLDEN_DEFCONFIG := $(NEMU_GOLDEN_DIR)/configs/riscv64-matrix-xs-golden_defconfig
NEMU_ACTIVE_CONFIG := $(CUTE_TEST_BUILD_ROOT)/.nemu-active-config

# VCS runs on the shared remote EDA host. VCS itself is not required locally.
# Use USER explicitly because some containerized environments cannot resolve
# their effective UID to a login name, which makes `ssh host` fail before login.
CUTE_VCS_USER ?= $(or $(USER),$(LOGNAME))
CUTE_VCS_REMOTE ?= $(if $(CUTE_VCS_USER),$(CUTE_VCS_USER)@)172.28.10.101
CUTE_VCS_RUN_JOBS ?= 64

CMAKE_EXPORT_COMPILE_COMMANDS ?= TRUE
CMAKE_CXX_COMPILER_ARG := -DCMAKE_EXPORT_COMPILE_COMMANDS=$(CMAKE_EXPORT_COMPILE_COMMANDS)
ifneq ($(origin CXX_COMPILER), undefined)
CMAKE_CXX_COMPILER_ARG += -DCMAKE_CXX_COMPILER=$(CXX_COMPILER)
endif
ifneq ($(origin CXX_GENERATOR), undefined)
CMAKE_CXX_COMPILER_ARG += -G Ninja
endif
ifneq ($(origin CMAKE_MAKE_PROGRAM), undefined)
CMAKE_CXX_COMPILER_ARG += -DCMAKE_MAKE_PROGRAM=$(CMAKE_MAKE_PROGRAM)
endif

CUTE_TEST_CMAKE_CONFIG_ID := $(shell \
	printf '%s\n' \
		'$(CUTE_TEST_TOP)|$(CUTE_TEST_RTL_DIR)|$(CUTE_MXFP4)|$(CUTE_TEST_TRACE)|$(CUTE_TEST_COVERAGE)|$(CUTE_TEST_RTL_PRINTF)|$(CUTE_TEST_THREADS)|$(CUTE_TEST_BUILD_TESTS)|$(CUTE_BUILD_NEMU_GOLDEN_PROVIDER)|$(CMAKE_CXX_COMPILER_ARG)' \
		| cksum | awk '{print $$1}')
CUTE_TEST_CMAKE_STAMP := $(CUTE_TEST_CMAKE_BUILD)/.configured-$(CUTE_TEST_CMAKE_CONFIG_ID)
CUTE_TEST_CMAKE_INPUTS := \
	$(PROJECT_ROOT)/CMakeLists.txt \
	$(wildcard $(PROJECT_ROOT)/cmake/*.cmake)

ifneq ($(strip $(CUTE_PATH_ABS)),)
CUTE_TEST_GEN_INPUTS := $(shell \
	find "$(CUTE_PATH_ABS)/src" \
		"$(CUTE_PATH_ABS)/coupledL2/src" \
		"$(CUTE_PATH_ABS)/XSAICache/src" \
		"$(CUTE_PATH_ABS)/rocket-chip/src" \
		"$(CUTE_PATH_ABS)/utility/src" \
		-type f -name '*.scala' 2>/dev/null) \
	$(wildcard $(CUTE_PATH_ABS)/build.sc) \
	$(wildcard $(CUTE_PATH_ABS)/common.sc) \
	$(wildcard $(CUTE_PATH_ABS)/.mill-version)
endif

.PHONY: init check-cute rtl rtl-force configure build test coverage \
	nemu-golden nemu-golden-smoke nemu-golden-smoke-run \
	nemu-golden-test nemu-golden-test-run \
	nemu-ctrl nemu-ctrl-workload nemu-ctrl-run nemu-ctrl-smoke \
	vcs-build vcs-test vcs-mxfp4-test vcs-case vcs-coverage vcs-coverage-baseline clean help

init:
	git submodule update --init --recursive

check-cute:
	@test -n "$(strip $(CUTE_PATH))" || { \
		echo "error: CUTE_PATH is required (for example: make CUTE_PATH=/path/to/CUTE test)" >&2; \
		exit 2; \
	}
	@test -f "$(CUTE_PATH_ABS)/build.sc" || { \
		echo "error: $(CUTE_PATH_ABS) is not a CUTE project (build.sc not found)" >&2; \
		exit 2; \
	}
	@test -f "$(CUTE_PATH_ABS)/src/test/scala/$(CUTE_TEST_TOP).scala" || { \
		echo "error: CUTE TestTop source not found: $(CUTE_PATH_ABS)/src/test/scala/$(CUTE_TEST_TOP).scala" >&2; \
		exit 2; \
	}
	@test -x "$(CUTE_PATH_ABS)/scripts/gen_sep_mem.sh" || { \
		echo "error: CUTE memory generator wrapper is missing or not executable" >&2; \
		exit 2; \
	}

$(CUTE_TEST_RTL_STAMP): $(CUTE_TEST_GEN_INPUTS) | check-cute
	cmake -E remove_directory "$(CUTE_TEST_RTL_DIR)"
	@mkdir -p "$(CUTE_TEST_RTL_DIR)"
	cd "$(CUTE_PATH_ABS)" && \
		JAVA_TOOL_OPTIONS="$${JAVA_TOOL_OPTIONS:-} -Duser.home=$(CUTE_TEST_MILL_HOME)" \
		mill -i --home "$(CUTE_TEST_MILL_HOME)" CUTE.test.runMain \
		"$(CUTE_TEST_MAIN)" -td "$(CUTE_TEST_RTL_DIR)" \
		--target systemverilog --split-verilog
	"$(CUTE_PATH_ABS)/scripts/gen_sep_mem.sh" \
		"$(CUTE_PATH_ABS)/scripts/vlsi_mem_gen" \
		"$(CUTE_TEST_RTL_DIR)/$(CUTE_TEST_TOP).sv.conf" \
		"$(CUTE_TEST_RTL_DIR)"
	@touch "$@"

rtl: $(CUTE_TEST_RTL_STAMP)

rtl-force: check-cute
	$(MAKE) --no-print-directory -B CUTE_PATH="$(CUTE_PATH_ABS)" rtl

$(CUTE_TEST_CMAKE_STAMP): $(CUTE_TEST_RTL_STAMP) $(CUTE_TEST_CMAKE_INPUTS)
	@rm -f "$(CUTE_TEST_CMAKE_BUILD)"/.configured-*
	@mkdir -p "$(CUTE_TEST_CMAKE_BUILD)"
	cmake -S "$(PROJECT_ROOT)" -B "$(CUTE_TEST_CMAKE_BUILD)" \
		-DCUTE_TEST_TOP=$(CUTE_TEST_TOP) \
		-DCUTE_RTL_DIR="$(CUTE_TEST_RTL_DIR)" \
		-DCUTE_MXFP4=$(CUTE_MXFP4) \
		-DCUTE_TRACE=$(CUTE_TEST_TRACE) \
		-DCUTE_COVERAGE=$(CUTE_TEST_COVERAGE) \
		-DCUTE_RTL_PRINTF=$(CUTE_TEST_RTL_PRINTF) \
		-DCUTE_THREADS=$(CUTE_TEST_THREADS) \
		-DCUTE_BUILD_TESTS=$(CUTE_TEST_BUILD_TESTS) \
		-DCUTE_BUILD_NEMU_GOLDEN_PROVIDER=$(CUTE_BUILD_NEMU_GOLDEN_PROVIDER) \
		$(CMAKE_CXX_COMPILER_ARG)
	@touch "$@"

configure: $(CUTE_TEST_CMAKE_STAMP)

build: configure
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --parallel $(CUTE_TEST_JOBS)

test: build
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		--parallel $(CUTE_TEST_RUN_JOBS)

# NEMU golden/ctrl share one build tree; only re-run defconfig when the active
# config changes or the defconfig file itself is newer.
define nemu-ensure-config
	@mkdir -p "$(CUTE_TEST_BUILD_ROOT)"
	@if [ "$$(cat "$(NEMU_ACTIVE_CONFIG)" 2>/dev/null)" != "$(1)" ] || \
		[ ! -f "$(NEMU_ACTIVE_CONFIG)" ] || \
		[ "$(2)" -nt "$(NEMU_ACTIVE_CONFIG)" ]; then \
		env NEMU_HOME="$(3)" CCACHE_DIR="$(4)" \
			$(MAKE) -C "$(3)" $(5); \
		printf '%s\n' "$(1)" > "$(NEMU_ACTIVE_CONFIG)"; \
	fi
endef

nemu-golden:
	$(call nemu-ensure-config,golden,$(NEMU_GOLDEN_DEFCONFIG),$(NEMU_GOLDEN_DIR),$(NEMU_GOLDEN_CCACHE_DIR),riscv64-matrix-xs-golden_defconfig)
	env NEMU_HOME="$(NEMU_GOLDEN_DIR)" \
		CCACHE_DIR="$(NEMU_GOLDEN_CCACHE_DIR)" \
		$(MAKE) -C "$(NEMU_GOLDEN_DIR)" -j$(NEMU_GOLDEN_BUILD_JOBS)

nemu-ctrl:
	$(call nemu-ensure-config,ctrl,$(NEMU_CTRL_DEFCONFIG),$(NEMU_CTRL_DIR),$(NEMU_CTRL_CCACHE_DIR),riscv64-matrix-xs-ctrl_defconfig)
	env NEMU_HOME="$(NEMU_CTRL_DIR)" \
		CCACHE_DIR="$(NEMU_CTRL_CCACHE_DIR)" \
		$(MAKE) -C "$(NEMU_CTRL_DIR)" -j$(NEMU_CTRL_BUILD_JOBS)

nemu-ctrl-workload:
	$(MAKE) -C "$(PROJECT_ROOT)/workloads" all

# Drive DUT from a SHARE_CTRL NEMU guest image.
# Default workload is workloads/nemu_ctrl_smoke.bin; override with
#   make CUTE_PATH=... NEMU_CTRL_WORKLOAD=/path/to.bin nemu-ctrl-run
ifeq ($(CUTE_TEST_TOP),TestTopWithL2)
nemu-ctrl-run:
	@echo "error: nemu-ctrl-run does not support TestTopWithL2; use CUTE_TEST_TOP=TestTop" >&2
	@exit 2
else
ifeq ($(BACKEND_VCS),1)
nemu-ctrl-run: rtl
	$(call nemu-ensure-config,ctrl,$(NEMU_CTRL_DEFCONFIG),$(NEMU_CTRL_DIR),$(NEMU_CTRL_CCACHE_DIR),riscv64-matrix-xs-ctrl_defconfig)
	@test -f "$(NEMU_CTRL_WORKLOAD)" || { \
		echo "error: workload not found: $(NEMU_CTRL_WORKLOAD)" >&2; \
		echo "  build the default smoke with 'make nemu-ctrl-workload', or set NEMU_CTRL_WORKLOAD=" >&2; \
		exit 2; \
	}
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && scl enable \"$(NEMU_CTRL_VCS_TOOLSET)\" -- env NEMU_HOME=\"$(NEMU_CTRL_DIR)\" $(MAKE) -C \"$(NEMU_CTRL_DIR)/tools/fixdep\" BUILD_DIR=\"$(NEMU_CTRL_VCS_TOOLS_DIR)/fixdep\" && scl enable \"$(NEMU_CTRL_VCS_TOOLSET)\" -- env NEMU_HOME=\"$(NEMU_CTRL_DIR)\" CCACHE_DIR=\"$(NEMU_CTRL_CCACHE_DIR)-vcs\" $(MAKE) -C \"$(NEMU_CTRL_DIR)\" BUILD_DIR=\"$(NEMU_CTRL_VCS_BUILD_DIR)\" FIXDEP=\"$(NEMU_CTRL_VCS_FIXDEP)\" -j$(NEMU_CTRL_BUILD_JOBS) && CUTE_TEST_TOP=\"$(CUTE_TEST_TOP)\" CUTE_NEMU_CTRL_LIBRARY=\"$(NEMU_CTRL_VCS_SO)\" CUTE_NEMU_CTRL_WORKLOAD=\"$(abspath $(NEMU_CTRL_WORKLOAD))\" CUTE_NEMU_CTRL_COMMAND_TIMEOUT=\"$(NEMU_CTRL_COMMAND_TIMEOUT)\" CUTE_NEMU_CTRL_RELEASE_TIMEOUT=\"$(NEMU_CTRL_RELEASE_TIMEOUT)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" nemu-ctrl'"
else
nemu-ctrl-run: nemu-ctrl $(CUTE_TEST_CMAKE_STAMP)
	@test -f "$(NEMU_CTRL_WORKLOAD)" || { \
		echo "error: workload not found: $(NEMU_CTRL_WORKLOAD)" >&2; \
		echo "  build the default smoke with 'make nemu-ctrl-workload', or set NEMU_CTRL_WORKLOAD=" >&2; \
		exit 2; \
	}
	@test -f "$(NEMU_CTRL_SO)" || { \
		echo "error: NEMU ctrl SO not found: $(NEMU_CTRL_SO) (run 'make nemu-ctrl' first)" >&2; \
		exit 2; \
	}
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --parallel $(CUTE_TEST_JOBS) \
		--target cute_nemu_ctrl_runner
	"$(CUTE_TEST_CMAKE_BUILD)/cute_nemu_ctrl_runner" \
		--nemu-ctrl "$(NEMU_CTRL_SO)" \
		--workload "$(abspath $(NEMU_CTRL_WORKLOAD))" \
		--command-timeout "$(NEMU_CTRL_COMMAND_TIMEOUT)" \
		--release-timeout "$(NEMU_CTRL_RELEASE_TIMEOUT)" \
		$(NEMU_CTRL_LOG_ARG)
endif
endif

nemu-ctrl-smoke: nemu-ctrl-workload
	$(MAKE) --no-print-directory CUTE_PATH="$(CUTE_PATH)" \
		NEMU_CTRL_WORKLOAD="$(PROJECT_ROOT)/workloads/nemu_ctrl_smoke.bin" \
		nemu-ctrl-run

nemu-golden-smoke:
	$(MAKE) --no-print-directory CUTE_PATH="$(CUTE_PATH)" \
		CUTE_BUILD_NEMU_GOLDEN_PROVIDER=ON nemu-golden-smoke-run

nemu-golden-smoke-run: nemu-golden $(CUTE_TEST_CMAKE_STAMP)
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --parallel $(CUTE_TEST_JOBS) \
		--target cute_sequence_runner cute_golden_wrapper_tests
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		-R '^(sequence\.nemu_golden_smoke|gtest\.golden\.NemuGoldenReference\.GeneratesIntegerStoreExpectationsWithRealNemu)$$'

ifeq ($(BACKEND),verilator)
nemu-golden-test:
	$(MAKE) --no-print-directory CUTE_PATH="$(CUTE_PATH)" \
		CUTE_BUILD_NEMU_GOLDEN_PROVIDER=ON nemu-golden-test-run

nemu-golden-test-run: nemu-golden $(CUTE_TEST_CMAKE_STAMP)
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --parallel $(CUTE_TEST_JOBS) \
		--target cute_sequence_runner
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		--parallel $(CUTE_TEST_RUN_JOBS) -R '^sequence\.'
else ifeq ($(BACKEND),vcs)
nemu-golden-test: nemu-golden rtl
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_VCS_RUN_JOBS=\"$(CUTE_VCS_RUN_JOBS)\" CUTE_NEMU_GOLDEN_LIBRARY=\"$(NEMU_GOLDEN_SO)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" nemu-golden'"
else
nemu-golden-test:
	@echo "error: BACKEND must be 'verilator' or 'vcs' (got '$(BACKEND)')" >&2
	@exit 2
endif

coverage:
	$(MAKE) --no-print-directory CUTE_PATH="$(CUTE_PATH_ABS)" \
		CUTE_TEST_COVERAGE=ON build
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --target cute_coverage_clean
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		--parallel $(CUTE_TEST_RUN_JOBS)
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --target cute_coverage

vcs-build:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_TEST_TOP=\"$(CUTE_TEST_TOP)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" build'"

vcs-test vcs-mxfp4-test:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_TEST_TOP=\"$(CUTE_TEST_TOP)\" CUTE_VCS_RUN_JOBS=\"$(CUTE_VCS_RUN_JOBS)\" CUTE_MXFP4=\"$(CUTE_MXFP4)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" $(@:vcs-%=%)'"

vcs-case:
	@test -n "$(strip $(CUTE_VCS_CASE))" || { echo "error: set CUTE_VCS_CASE=cases/name.json" >&2; exit 2; }
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_TEST_TOP=\"$(CUTE_TEST_TOP)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" case \"$(abspath $(CUTE_VCS_CASE))\"'"

vcs-coverage vcs-coverage-baseline:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_TEST_TOP=\"$(CUTE_TEST_TOP)\" CUTE_VCS_RUN_JOBS=\"$(CUTE_VCS_RUN_JOBS)\" CUTE_MXFP4=\"$(CUTE_MXFP4)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" $(@:vcs-%=%)'"

clean:
	cmake -E remove_directory "$(CUTE_TEST_BUILD_ROOT)"

help:
	@echo "cute-test targets:"
	@echo "  make init                              Initialize and update all Git submodules"
	@echo "  make CUTE_PATH=/path/to/CUTE build     Generate RTL and build runners"
	@echo "  make CUTE_PATH=/path/to/CUTE test      Build and run all tests (default)"
	@echo "  make CUTE_PATH=/path/to/CUTE test CUTE_TEST_RTL_PRINTF=ON  Show RTL printf output"
	@echo "  make CUTE_PATH=/path/to/CUTE coverage  Run tests with RTL coverage"
	@echo "  make nemu-golden                      Build the bundled direct NEMU provider"
	@echo "  make CUTE_PATH=/path/to/CUTE nemu-golden-smoke  Run its integration smoke test"
	@echo "  make CUTE_PATH=/path/to/CUTE nemu-golden-test   Compare every local JSON case with NEMU/Verilator"
	@echo "  make CUTE_PATH=/path/to/CUTE BACKEND=vcs nemu-golden-test  Use VCS instead"
	@echo "  make nemu-ctrl                        Build CONFIG_SHARE_CTRL NEMU shared library"
	@echo "  make CUTE_PATH=/path/to/CUTE nemu-ctrl-smoke  Drive DUT with the in-repo smoke .bin"
	@echo "  make CUTE_PATH=/path/to/CUTE NEMU_CTRL_WORKLOAD=path/to.bin nemu-ctrl-run  Custom workload"
	@echo "  make CUTE_PATH=/path/to/CUTE BACKEND_VCS=1 nemu-ctrl-run  Use remote VCS"
	@echo "  make vcs-test                         Run the default JSON regression in remote VCS"
	@echo "  make vcs-mxfp4-test                   Run only MXFP4 cases with MXFP4-enabled TestTop RTL"
	@echo "  make CUTE_MXFP4=ON vcs-test            Include MXFP4 cases with MXFP4-enabled TestTop RTL"
	@echo "  make CUTE_TEST_TOP=TestTopWithL2 vcs-test  Run shared JSON cases with CUTE + L2"
	@echo "  make CUTE_VCS_RUN_JOBS=8 vcs-coverage Run remote VCS coverage in parallel"
	@echo "  make vcs-coverage-baseline            Collect a VCS report without FSM exclusions for review"
	@echo "  make CUTE_VCS_CASE=cases/name.json vcs-case  Run one JSON point in remote VCS"
	@echo "  make CUTE_PATH=/path/to/CUTE rtl-force Force TestTop RTL regeneration"
	@echo "  make clean                              Remove local build outputs"
