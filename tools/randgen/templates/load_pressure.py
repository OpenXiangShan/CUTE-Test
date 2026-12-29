"""T1 load_pressure: N concurrent loader streams over K rounds.

This is the sweep family (repro_matrix_hintqueue_v3) turned into a random
template: per stream one shape is sampled once and reused every round (the
steady-state schedule is what the threshold sweep showed matters), slots
rotate per round to break TaskController dependencies, fresh release bit
per case.  Default stream count stays inside the known-good 1-2 band;
the hintq_stress profile opts into 3-4.
"""

import constraints
from casefmt import CaseBuilder
from templates import GeneratedCase

_TARGETS = ("a", "b", "acc")


def _sample_dims(rng, max_footprint=1 << 16):
    while True:
        rows = rng.choice(constraints.DIM_POOL_16)
        columns = rng.choice(constraints.DIM_POOL_16)
        if constraints.footprint(rows, columns, 2) <= max_footprint:
            return rows, columns


def build(rng, params):
    stress = bool(params.get("hintq_stress"))
    if "streams" in params:
        n_streams = int(params["streams"])
    else:
        n_streams = (3 + rng.below(2)) if stress else (1 + rng.below(2))
    rounds = int(params.get("rounds", 2 + rng.below(7)))

    if n_streams == 1:
        targets = [rng.choice(_TARGETS)]
    else:
        targets = ["a", "b"] + [rng.choice(_TARGETS)
                                for _ in range(n_streams - 2)]
        rng.shuffle(targets)

    slots = constraints.SlotAllocator(range(16))
    regions = constraints.RegionAllocator()
    streams = []
    total_lines = 0
    for target in targets:
        rows, columns = _sample_dims(rng)
        pair = slots.reserve_pair()
        address, size = regions.alloc(
            constraints.footprint(rows, columns, 2))
        streams.append({
            "target": target, "rows": rows, "columns": columns,
            "pair": pair, "address": address, "size": size,
            "lines": constraints.lines(rows, columns, 2),
        })
        total_lines += constraints.lines(rows, columns, 2) * rounds

    fence_bit = rng.below(params.get("msync_regs", 32))
    name = "randgen_load_pressure"
    builder = CaseBuilder(name)
    for stream in streams:
        pattern = [rng.below(256) for _ in range(32 + rng.below(33))]
        builder.init_pattern(stream["address"], pattern, stream["size"])
    for round_index in range(rounds):
        for stream in streams:
            matrix = stream["pair"][round_index % 2]
            builder.lsu(stream["target"], matrix, stream["address"],
                        stream["rows"], stream["columns"],
                        stream["columns"] * 4, 2)
    builder.release(fence_bit)
    builder.set_completion(
        [fence_bit],
        constraints.completion_timeout(total_lines, mma_cells=0))

    case = builder.build()
    meta = {
        "streams": n_streams,
        "rounds": rounds,
        "total_lines": total_lines,
        "has_store": False,
        "mma_count": 0,
        "known_bug_shapes": stress and n_streams >= 3,
        "tags": ["hintq_risk"] if stress and n_streams >= 3 else [],
        "nemu_safe": True,
    }
    return GeneratedCase(None, builder.dumps(), "load_pressure", params, meta)
