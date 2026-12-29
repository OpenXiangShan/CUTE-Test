"""Legality pools, allocators and the validate() mirror of the strict parser.

Everything the templates draw from lives here so "legal by construction" has
one home. validate() checks generator constraints and the supported subset
of the schema. The parser in src/core/sequence_format.cpp is authoritative.
"""

ADDR_MAX = (1 << 48) - 1
SLOT_MAX = 15
DIM_MAX = 511
MSYNC_COUNTS = (8, 16, 32)
PATTERN_SIZE_MAX = 16 * 1024 * 1024  # kMaximumPatternExpansion

# Config fingerprint: every pool below is calibrated against ONE CUTE config
# — CuteParams.CUTE_8Tops_128SCP as instantiated by TestTop.scala
# (CUTE_8Tops_128SCP.copy(...)), i.e. Tensor_MN=128, Tensor_K=64,
# Matrix_MN=8, ReduceWidthByte=32 (CUTE_8Tops body in CUTEParameters.scala;
# the CUTE_128SCP wrapper re-states Tensor_MN=128 for this chain).  Sibling
# configs differ — CUTE_4Tops has Matrix_MN=4/ReduceWidthByte=64 — so
# switching configs invalidates TENSOR_N / MMA_*_POOL / the type pools and
# they must be recalibrated before use.

# NEMU-safe element widths: e8/e16/e32.  Width 7 ("true e4") is rejected by
# the NEMU reference model at run time, but the rejection point lives inside
# the precompiled NEMU library — the repo-visible check in
# src/nemu/golden/nemu_golden_model.cpp only rejects element_width > 7 — so this is an
# empirical fact (adjudication: rejection point unlocated).  The L2 DUT
# surface accepts width 7; excluding it keeps cases NEMU-clean so data
# checking can be switched on later with zero regeneration.
ELEMENT_BYTES = {0: 1, 1: 2, 2: 4}
ELEMENT_WIDTHS = sorted(ELEMENT_BYTES)

# 16-multiples only: non-16-multiple columns hit the known CML column-sweep
# bug, non-8-multiple rows hit the known store over-write bug.  Those shapes
# belong to the shape_stress profile (tagged), not the clean default pool.
DIM_POOL_16 = [16, 32, 64, 128]
BUG_DIM_POOL = [9, 17, 33]  # known-bug shapes, shape_stress profile only

# mma shape constraints, established empirically 2026-09-15 (probe grid
# /tmp/probe_mk, 16 cases on TestTopWithL2 Verilator), now anchored to the
# config above:
#   n must equal Tensor_MN = 128 (CDataController.scala:204 asserts
#     MatrixRegWorkingTensor_N === Tensor_MN at mma init; built RTL has
#     8'h80 -- corpus n=128 everywhere is this constraint, not style);
#   k x source-element-bytes >= ReduceWidthByte (32B): an e8 probe with
#     k=16 (16B < 32B, incomplete reduce group) hangs the DUT in
#     task-busy forever, while corpus e16 cases with k=16 (32B) and k=17
#     (34B) pass — the rule is a byte floor, not a multiple.  The pool
#     {32,64,128} clears the floor for every source width (1B/2B/4B);
#   m is flexible in Matrix_MN=8 multiples; {16,32,64,128} all pass.
TENSOR_N = 128
MMA_M_POOL = [16, 32, 64, 128]
MMA_K_POOL = [32, 64, 128]

# Element size per mma source type code (u8/i8/fp8: 1B, fp16/bf16: 2B,
# tf32/e32: 4B).  Type 0 serves u8 and fp8-e5m2, type 4 serves i8 and
# fp8-e4m3 — same byte width either way.
TYPE_BYTES = {0: 1, 1: 2, 4: 1, 5: 2, 6: 4}

# Matrix slot pool.  The corpus convention is globally disjoint numbering
# across targets within a case (a:{0,2}, b:{1,3}, acc:{2,4,5} in
# int_mma / repro v3), which is safe whether the DUT numbers
# register files per-target or unified.  A probe case (a:8, b:9, acc:10
# live concurrently, 390 cycles) confirmed high indices work for all
# three targets, so the full 0-15 parser range is generatable.
SLOT_POOL = list(range(16))

# Vetted mma encodings, copied verbatim from corpus field combinations.
# The four int combos coexist in zero_seeded_int_mma; fp combos
# (fp8 e5m2+e4m3 / fp16 / bf16 / tf32, each seen in 5-9 corpus cases) are
# opt-in via profile params, never default.  All are declared enabled by
# TestTop's MatrixExtension override (enableInt8Int32/Fp8Fp32/...).
VETTED_MMA_INT = {
    "i8xi8": {"source_a_type": 4, "source_b_type": 4,
              "destination_type": 2, "is_fp": False},
    "u8xu8": {"source_a_type": 0, "source_b_type": 0,
              "destination_type": 2, "is_fp": False},
    "i8xu8": {"source_a_type": 4, "source_b_type": 0,
              "destination_type": 2, "is_fp": False},
    "u8xi8": {"source_a_type": 0, "source_b_type": 4,
              "destination_type": 2, "is_fp": False},
}
VETTED_MMA_FP = {
    # fp8 comes in two encodings, both corpus-vetted (fp8_mma):
    # e5m2 borrows the u8 type codes, e4m3 the i8 codes — the is_fp flag
    # alone switches the interpretation.
    "fp8_e5m2": {"source_a_type": 0, "source_b_type": 0,
                 "destination_type": 2, "is_fp": True},
    "fp8_e4m3": {"source_a_type": 4, "source_b_type": 4,
                 "destination_type": 2, "is_fp": True},
    "fp16": {"source_a_type": 1, "source_b_type": 1,
             "destination_type": 2, "is_fp": True},
    "bf16": {"source_a_type": 5, "source_b_type": 5,
             "destination_type": 2, "is_fp": True},
    # tf32: e32 sources (tf32_specials et al., 6 corpus cases).
    "tf32": {"source_a_type": 6, "source_b_type": 6,
             "destination_type": 2, "is_fp": True},
}

_VETTED_COMBOS = frozenset(
    (spec["source_a_type"], spec["source_b_type"],
     spec["destination_type"], bool(spec["is_fp"]))
    for spec in list(VETTED_MMA_INT.values()) + list(VETTED_MMA_FP.values()))

# The top-level keys the legacy L2 (CHI) DPI runner rejects; generated cases
# never contain any of them, which keeps every case dual-top compatible
# (vcs/cute_vcs_dpi_l2.cpp:86-93).
L2_FORBIDDEN_KEYS = ("transport", "events", "coverage_goals")


def row_bytes(columns, element_width):
    return columns * ELEMENT_BYTES[element_width]


def footprint(rows, columns, element_width):
    return rows * row_bytes(columns, element_width)


def lines(rows, columns, element_width):
    return (footprint(rows, columns, element_width) + 63) // 64


def completion_timeout(total_lines, mma_cells):
    """Calibrated: sweep measured ~1.08 lines/cycle sustained on fixed RTL
    (4 cycles/line budget), 20k base covers pipeline fill (corpus p50
    completion timeout is 60000)."""
    value = 20000 + 4 * total_lines + mma_cells // 64
    return max(4096, min(250000, value))


class SlotAllocator(object):
    """Distinct slot numbers from a fixed free list; hazard-free by
    construction (the harness does not model TaskController RAW/WAW)."""

    def __init__(self, pool):
        self._free = list(pool)
        self._used = []

    def reserve(self):
        if not self._free:
            raise RuntimeError("slot pool exhausted")
        slot = self._free.pop(0)
        self._used.append(slot)
        return slot

    def reserve_pair(self):
        return (self.reserve(), self.reserve())

    @property
    def used(self):
        return list(self._used)


class RegionAllocator(object):
    """1 MiB-spaced, 4 KiB-aligned disjoint address regions.  Disjoint by
    construction; spacing also keeps DUT-side L2 set pressure predictable
    and avoids the SN-model set-conflict storms seen with aliased regions
    (the DBID pool limit only bites write-type traffic, but distinct
    regions keep that signal clean too)."""

    def __init__(self, base=0x100000, spacing=0x100000):
        self._base = base
        self._spacing = spacing
        self._regions = []

    def alloc(self, size):
        address = self._base + len(self._regions) * self._spacing
        region = (address, size)
        self._regions.append(region)
        return region

    @property
    def regions(self):
        return list(self._regions)


_ROOT_KEYS = ("version", "name", "description", "memory_init", "command_timeout",
              "drain_cycles", "memory_response_latency",
              "memory_response_source_delay", "memory_expect",
              "expect_release_mask", "completion", "operations",
              "transport", "events", "coverage_goals")

_LSU_KEYS = {"type", "label", "target", "matrix", "address", "store",
             "transpose", "rows", "columns", "stride", "element_width"}
_MMA_KEYS = {"type", "label", "source_a", "source_b", "destination",
             "m", "n", "k", "source_a_type", "source_b_type",
             "destination_type", "is_fp", "saturate", "rounding_mode"}
_MZERO_KEYS = {"type", "label", "matrix"}
_RELEASE_KEYS = {"type", "label", "sync_read"}


def validate(case, nemu_strict=True, design_strict=True, msync_regs=32):
    """Return a list of legality problems ([] = legal).  Mirrors
    sequence_format.cpp bounds; additionally enforces the generator's own
    invariants (mask == OR of fence bits, no L2-forbidden keys).
    design_strict=True also checks the mma shape/encoding constraints
    against the config fingerprint above, so a template typo fails at
    generation instead of surfacing as a DUT hang 20 minutes later;
    shape_stress profiles pass design_strict=False for their tagged
    known-bug shapes."""
    errors = []
    problem = errors.append

    for key in case:
        if key not in _ROOT_KEYS:
            problem("root: unknown key {!r}".format(key))
    for key in L2_FORBIDDEN_KEYS:
        if key in case:
            problem("root: {!r} makes the case TestTop-only".format(key))
    if case.get("version") != 1:
        problem("root: version must be 1")
    if not case.get("name"):
        problem("root: name must be a non-empty string")
    if "description" in case and not isinstance(case["description"], str):
        problem("root: description must be a string")

    operations = case.get("operations")
    if not operations:
        problem("root: operations must be a non-empty array")
        return errors

    fence_bits = []
    for index, op in enumerate(operations):
        where = "operations[{}]".format(index)
        kind = op.get("type")
        unknown = set(op) - _LSU_KEYS if kind == "lsu" else \
            set(op) - _MMA_KEYS if kind == "mma" else \
            set(op) - _MZERO_KEYS if kind == "mzero" else \
            set(op) - _RELEASE_KEYS if kind == "release" else None
        if unknown is None:
            problem("{}: unsupported type {!r}".format(where, kind))
            continue
        if unknown:
            problem("{}: unknown fields {}".format(where, sorted(unknown)))
        if kind == "lsu":
            if op.get("target") not in ("a", "b", "acc"):
                problem("{}: bad target".format(where))
            if not 0 <= op.get("matrix", -1) <= SLOT_MAX:
                problem("{}: matrix out of range".format(where))
            for field in ("address", "stride"):
                if field in op:
                    value = op[field]
                    if isinstance(value, str):
                        value = int(value, 0)
                    if not 0 <= value <= ADDR_MAX:
                        problem("{}: {} out of range".format(where, field))
            for field in ("rows", "columns"):
                if field in op and not 0 <= op[field] <= DIM_MAX:
                    problem("{}: {} out of range".format(where, field))
            width = op.get("element_width", 0)
            if not 0 <= width <= 7:
                problem("{}: element_width out of range".format(where))
            elif nemu_strict and width not in ELEMENT_WIDTHS:
                problem("{}: element_width {} is not NEMU-safe".format(
                    where, width))
        elif kind == "mma":
            for field in ("source_a", "source_b", "destination"):
                if not 0 <= op.get(field, -1) <= SLOT_MAX:
                    problem("{}: {} out of range".format(where, field))
            for field in ("m", "n", "k"):
                if not 0 <= op.get(field, 128) <= DIM_MAX:
                    problem("{}: {} out of range".format(where, field))
            if design_strict:
                if op.get("n") != TENSOR_N:
                    problem("{}: n={} is not Tensor_MN {} "
                            "(CDataController.scala:204)".format(
                                where, op.get("n"), TENSOR_N))
                k_value = op.get("k")
                type_bytes = TYPE_BYTES.get(op.get("source_a_type"), 1)
                if not isinstance(k_value, int) or \
                        k_value * type_bytes < 32:
                    total = (k_value * type_bytes
                             if isinstance(k_value, int) else "?")
                    problem("{}: k={} x {}B = {}B is below ReduceWidthByte "
                            "32 (incomplete reduce group)".format(
                                where, k_value, type_bytes, total))
                if not isinstance(op.get("m"), int) or op["m"] % 8:
                    problem("{}: m={} is not a multiple of Matrix_MN 8"
                            .format(where, op.get("m")))
                combo = (op.get("source_a_type"), op.get("source_b_type"),
                         op.get("destination_type"),
                         bool(op.get("is_fp")))
                if combo not in _VETTED_COMBOS:
                    problem("{}: mma type combo {} is not in the vetted "
                            "pools".format(where, combo))
        elif kind == "mzero":
            if not 0 <= op.get("matrix", -1) <= SLOT_MAX:
                problem("{}: matrix out of range".format(where))
        elif kind == "release":
            if not 0 <= op.get("sync_read", -1) < msync_regs:
                problem("{}: sync_read out of range".format(where))
            else:
                fence_bits.append(op["sync_read"])

    if not 1 <= case.get("command_timeout", 64):
        problem("root: command_timeout must be > 0")

    if "expect_release_mask" in case:
        mask = int(str(case["expect_release_mask"]), 0)
        if not 0 <= mask < 1 << msync_regs:
            problem("root: expect_release_mask exceeds {} bits".format(msync_regs))
    completion = case.get("completion")
    if completion is not None:
        mask = int(str(completion.get("release_mask", 0)), 0)
        if not 1 <= mask < 1 << msync_regs:
            problem("completion: release_mask must be non-zero {}-bit".format(msync_regs))
        if not completion.get("timeout", 0) > 0:
            problem("completion: timeout must be > 0")
        want = 0
        for bit in fence_bits:
            want |= 1 << bit
        if fence_bits and mask != want:
            problem("completion: mask {:#x} != OR of fence bits {:#x}".format(
                mask, want))
    elif fence_bits:
        problem("root: release ops present but no completion block")

    for index, entry in enumerate(case.get("memory_init", [])):
        where = "memory_init[{}]".format(index)
        entry_address = entry.get("address", -1)
        if isinstance(entry_address, str):
            entry_address = int(entry_address, 0)
        if not 0 <= entry_address <= ADDR_MAX:
            problem("{}: address out of range".format(where))
        has_bytes = "bytes" in entry
        has_pattern = "pattern" in entry
        if has_bytes and has_pattern:
            problem("{}: bytes and pattern are exclusive".format(where))
        if not has_bytes and not has_pattern:
            problem("{}: bytes or pattern required".format(where))
        if has_pattern:
            pattern = entry.get("pattern") or []
            if not pattern:
                problem("{}: pattern must be non-empty".format(where))
            if not 1 <= entry.get("size", 0) <= PATTERN_SIZE_MAX:
                problem("{}: pattern size out of range".format(where))
        for byte in entry.get("bytes", []) + entry.get("pattern", []):
            if not isinstance(byte, int) or not 0 <= byte <= 255:
                problem("{}: bytes must be decimal 0-255".format(where))
                break

    if nemu_strict:
        for index, op in enumerate(operations):
            if op.get("type") == "raw_amu_ctrl":
                problem("operations[{}]: raw_amu_ctrl is not NEMU-safe".format(
                    index))

    return errors
