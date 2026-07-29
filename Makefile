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

CUTE_TEST_TRACE ?= OFF
CUTE_TEST_COVERAGE ?= OFF
CUTE_TEST_THREADS ?= 1
CUTE_TEST_BUILD_TESTS ?= ON

# VCS runs on the shared remote EDA host. VCS itself is not required locally.
# Use USER explicitly because some containerized environments cannot resolve
# their effective UID to a login name, which makes `ssh host` fail before login.
CUTE_VCS_USER ?= $(or $(USER),$(LOGNAME))
CUTE_VCS_REMOTE ?= $(if $(CUTE_VCS_USER),$(CUTE_VCS_USER)@)172.28.10.101
CUTE_VCS_RUN_JOBS ?= 64

CMAKE_CXX_COMPILER_ARG :=
ifneq ($(origin CXX_COMPILER), undefined)
CMAKE_CXX_COMPILER_ARG := -DCMAKE_CXX_COMPILER=$(CXX_COMPILER)
endif

ifneq ($(strip $(CUTE_PATH_ABS)),)
CUTE_TEST_GEN_INPUTS := $(shell \
	find "$(CUTE_PATH_ABS)/src" \
		"$(CUTE_PATH_ABS)/coupledL2/src" \
		"$(CUTE_PATH_ABS)/rocket-chip/src" \
		"$(CUTE_PATH_ABS)/utility/src" \
		-type f -name '*.scala' 2>/dev/null) \
	$(wildcard $(CUTE_PATH_ABS)/build.sc) \
	$(wildcard $(CUTE_PATH_ABS)/common.sc) \
	$(wildcard $(CUTE_PATH_ABS)/.mill-version)
endif

.PHONY: check-cute rtl rtl-force configure build test coverage vcs-build vcs-test vcs-case vcs-coverage clean help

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

configure: rtl
	cmake -S "$(PROJECT_ROOT)" -B "$(CUTE_TEST_CMAKE_BUILD)" \
		-DCUTE_RTL_DIR="$(CUTE_TEST_RTL_DIR)" \
		-DCUTE_TRACE=$(CUTE_TEST_TRACE) \
		-DCUTE_COVERAGE=$(CUTE_TEST_COVERAGE) \
		-DCUTE_THREADS=$(CUTE_TEST_THREADS) \
		-DCUTE_BUILD_TESTS=$(CUTE_TEST_BUILD_TESTS) \
		$(CMAKE_CXX_COMPILER_ARG)

build: configure
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --parallel $(CUTE_TEST_JOBS)

test: build
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		--parallel $(CUTE_TEST_RUN_JOBS)

coverage:
	$(MAKE) --no-print-directory CUTE_PATH="$(CUTE_PATH_ABS)" \
		CUTE_TEST_COVERAGE=ON build
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --target cute_coverage_clean
	ctest --test-dir "$(CUTE_TEST_CMAKE_BUILD)" --output-on-failure \
		--parallel $(CUTE_TEST_RUN_JOBS)
	cmake --build "$(CUTE_TEST_CMAKE_BUILD)" --target cute_coverage

vcs-build:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" build'"

vcs-test:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_VCS_RUN_JOBS=\"$(CUTE_VCS_RUN_JOBS)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" test'"

vcs-case:
	@test -n "$(strip $(CUTE_VCS_CASE))" || { echo "error: set CUTE_VCS_CASE=cases/name.json" >&2; exit 2; }
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" case \"$(abspath $(CUTE_VCS_CASE))\"'"

vcs-coverage:
	ssh "$(CUTE_VCS_REMOTE)" "bash -lc 'module load synopsys/vcs/Q-2020.03-SP2 && module load license && cd \"$(PROJECT_ROOT)\" && CUTE_VCS_RUN_JOBS=\"$(CUTE_VCS_RUN_JOBS)\" \"$(PROJECT_ROOT)/vcs/run_vcs.sh\" coverage'"

clean:
	cmake -E remove_directory "$(CUTE_TEST_BUILD_ROOT)"

help:
	@echo "cute-test targets:"
	@echo "  make CUTE_PATH=/path/to/CUTE build     Generate RTL and build runners"
	@echo "  make CUTE_PATH=/path/to/CUTE test      Build and run all tests (default)"
	@echo "  make CUTE_PATH=/path/to/CUTE coverage  Run tests with RTL coverage"
	@echo "  make vcs-test                         Run every JSON test point in remote VCS"
	@echo "  make CUTE_VCS_RUN_JOBS=8 vcs-coverage Run remote VCS coverage in parallel"
	@echo "  make CUTE_VCS_CASE=cases/name.json vcs-case  Run one JSON point in remote VCS"
	@echo "  make CUTE_PATH=/path/to/CUTE rtl-force Force TestTop RTL regeneration"
	@echo "  make clean                              Remove local build outputs"
