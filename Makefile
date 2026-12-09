.DEFAULT_GOAL := test

# User settings. Set CUTE_PATH to the checkout that provides the test top.
CUTE_PATH	?=
BACKEND		?= verilator
TOP 		?= TestTop
JOBS 		?= 8
TRACE 		?= OFF
RTL_PRINTF 	?= OFF
MXFP4 		?= OFF

# Optional tool settings.
MILL_HOME 	?= $(HOME)
CMAKE_ARGS 	?=
CASE		?=

# Build paths and derived settings.
root 			:= $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
build_dir 		:= $(root)/build
rtl_dir 		:= $(build_dir)/rtl
cute_dir 		:= $(if $(strip $(CUTE_PATH)),$(abspath $(CUTE_PATH)))
top_sv 			:= $(rtl_dir)/$(TOP).sv
coverage_mode	:= $(if $(filter coverage,$(MAKECMDGOALS)),ON,OFF)
sim_dir         := $(build_dir)/cmake
backend_args    := -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
ifeq ($(BACKEND),vcs)
sim_dir         := $(build_dir)/vcs$(if $(filter ON,$(coverage_mode)),-coverage)
backend_args    := -DCUTE_VCS_JOBS="$(JOBS)"
endif
case_path       := $(if $(strip $(CASE)),$(if $(filter /%,$(firstword $(CASE))),$(CASE),$(CURDIR)/$(CASE)))

# A different checkout, top, or Mill home invalidates the generated RTL.
rtl_id 		:= $(shell printf '%s\n' "$(cute_dir)" "$(TOP)" "$(MILL_HOME)" | cksum | cut -d ' ' -f 1)
rtl_stamp 	:= $(rtl_dir)/.generated-$(rtl_id)

ifneq ($(cute_dir),)
scala_dirs := $(addprefix $(cute_dir)/,src coupledL2/src XSAICache/src rocket-chip/src utility/src)
# Track directories as well as Scala files so additions and removals are picked up.
rtl_inputs := $(shell find $(scala_dirs) \( -type d -o -name '*.scala' -type f \) 2>/dev/null)
rtl_inputs += $(wildcard $(addprefix $(cute_dir)/,build.sc common.sc .mill-version \
	scripts/gen_sep_mem.sh scripts/vlsi_mem_gen))
endif

.PHONY: rtl rtl-force check-cute force-rtl configure build test coverage clean help

# RTL generation
rtl rtl-force: $(rtl_stamp)

ifneq ($(filter rtl-force,$(MAKECMDGOALS)),)
$(rtl_stamp): force-rtl
endif
ifeq ($(wildcard $(top_sv)),)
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
	@test -f "$(top_sv)" && test -f "$(top_sv).conf" || { \
		echo 'error: Mill did not generate $(TOP).sv and its memory configuration' >&2; exit 2; }
	"$(cute_dir)/scripts/gen_sep_mem.sh" "$(cute_dir)/scripts/vlsi_mem_gen" \
		"$(top_sv).conf" "$(rtl_dir)"
	@touch "$@"

# Simulator build and regression
configure: $(root)/CMakeLists.txt rtl
	cmake -S "$(root)" -B "$(sim_dir)" \
		$(backend_args) $(CMAKE_ARGS) \
		-DCUTE_BACKEND="$(BACKEND)" -DCUTE_CASE="$(case_path)" \
		-DCUTE_TEST_TOP="$(TOP)" 	-DCUTE_RTL_DIR="$(rtl_dir)" \
		-DCUTE_TRACE="$(TRACE)"  	-DCUTE_RTL_PRINTF="$(RTL_PRINTF)" \
		-DCUTE_MXFP4="$(MXFP4)"  	-DCUTE_COVERAGE="$(coverage_mode)"

build: configure
	cmake --build "$(sim_dir)" --parallel $(JOBS)

test: build
ifeq ($(coverage_mode),ON)
	cmake --build "$(sim_dir)" --target cute_coverage_clean
endif
	ctest --test-dir "$(sim_dir)" --output-on-failure --no-tests=error --parallel $(JOBS) \
		$(if $(case_path),-R '^sequence\.single$$')

coverage: test
	cmake --build "$(sim_dir)" --target cute_coverage

clean:
	cmake -E remove_directory "$(build_dir)"

help:
	@printf '%s\n' \
		'Usage: make CUTE_PATH=/path/to/CUTE [target] [NAME=value ...]' \
		'' \
		'  rtl          Generate split SystemVerilog when needed' \
		'  rtl-force    Regenerate RTL even if it is current' \
		'  configure    Generate RTL and configure the selected simulator' \
		'  build        Build the selected simulator' \
		'  test         Build and run the local tests (default)' \
		'  coverage     Run local tests and generate a coverage report' \
		'  clean        Remove generated files under build/' \
		'' \
		'  BACKEND=verilator (or vcs), TOP=TestTop (or TestTopWithL2), JOBS=8' \
		'  CASE=path/to/case.json runs only that case' \
		'  TRACE=OFF, RTL_PRINTF=OFF, MXFP4=OFF (set to ON to enable)' \
		'  MILL_HOME defaults to HOME; CMAKE_ARGS passes extra CMake options'
