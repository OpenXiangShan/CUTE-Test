"""T2 mma_chain: independent load-seed-mma(-store) chains.

Mirrors the two corpus reference chains (coverage_int_mma.json for the
acc-load seeding + store path, coverage_zero_seeded_int_mma.json for the
mzero path).  Each chain owns three exclusive slots (a/b file for sources,
acc file for the destination), so chains are hazard-free in any order and
the trailing release fences the whole batch.
"""

import constraints
from casefmt import CaseBuilder
from templates import GeneratedCase

# Weighted default combo pool: i8xi8 is the corpus workhorse (20 uses),
# the other three int mixes coexist in coverage_zero_seeded_int_mma.
_DEFAULT_POOL = (("i8xi8", 6), ("u8xu8", 2), ("i8xu8", 1), ("u8xi8", 1))


def _pick_types(rng, params):
    if params.get("fp"):
        return rng.choice(sorted(constraints.VETTED_MMA_FP))
    pool = params.get("combo_pool", _DEFAULT_POOL)
    total = sum(weight for _, weight in pool)
    pick = rng.below(total)
    for combo, weight in pool:
        pick -= weight
        if pick < 0:
            return combo
    return pool[0][0]


def _sample_dim(rng, pool):
    return rng.choice(pool)


def build(rng, params):
    store_policy = params.get("store_policy", "single")
    # 3 exclusive slots per chain from the global 0-15 pool.
    max_chains = int(params.get("max_chains", 5))
    n_chains = 1 + rng.below(max_chains)
    # n is fixed by hardware (Tensor_MN=128, CDC init assert); only m/k
    # vary.  shape_stress mangles m/k into known-bug shapes, n stays 128
    # (the assert is not part of the shapes-under-test).
    m_pool = constraints.MMA_M_POOL
    k_pool = constraints.MMA_K_POOL
    if params.get("shape_stress"):
        m_pool = sorted(set(m_pool + constraints.BUG_DIM_POOL))
        k_pool = sorted(set(k_pool + [17]))

    src_slots = constraints.SlotAllocator(constraints.SLOT_POOL)
    regions = constraints.RegionAllocator()

    fence_bit = rng.below(32)
    builder = CaseBuilder("randgen_mma_chain")
    total_lines = 0
    mma_cells = 0
    store_count = 0
    combos = []

    for chain in range(n_chains):
        m = _sample_dim(rng, m_pool)
        k = _sample_dim(rng, k_pool)
        n = constraints.TENSOR_N
        sa = src_slots.reserve()
        sb = src_slots.reserve()
        sd = src_slots.reserve()
        combo = _pick_types(rng, params)
        combos.append(combo)

        # A (m x k, e8) and B (k x n, e8) source loads, corpus-style.
        addr_a, size_a = regions.alloc(constraints.footprint(m, k, 0))
        builder.init_pattern(addr_a, [rng.below(256)
                                      for _ in range(32 + rng.below(33))],
                             size_a)
        builder.lsu("a", sa, addr_a, m, k, k, 0)
        addr_b, size_b = regions.alloc(constraints.footprint(k, n, 0))
        builder.init_pattern(addr_b, [rng.below(256)
                                      for _ in range(32 + rng.below(33))],
                             size_b)
        builder.lsu("b", sb, addr_b, k, n, n, 0)
        total_lines += (constraints.lines(m, k, 0)
                        + constraints.lines(k, n, 0))

        # Destination seeding: acc-load (coverage_int_mma path) or mzero
        # (coverage_zero_seeded_int_mma path).
        if rng.maybe(0.5):
            addr_c, size_c = regions.alloc(constraints.footprint(m, n, 2))
            builder.init_pattern(addr_c, [rng.below(256)
                                          for _ in range(32 + rng.below(33))],
                                 size_c)
            builder.lsu("acc", sd, addr_c, m, n, n * 4, 2)
            total_lines += constraints.lines(m, n, 2)
        else:
            builder.mzero(sd)

        builder.mma(sa, sb, sd, m, n, k,
                    constraints.VETTED_MMA_INT.get(combo)
                    or constraints.VETTED_MMA_FP[combo])
        mma_cells += m * n * k

        wants_store = (store_policy == "all"
                       or (store_policy == "single"
                           and chain == n_chains - 1 and rng.maybe(0.7)))
        if wants_store:
            addr_d, _ = regions.alloc(constraints.footprint(m, n, 2))
            builder.lsu("acc", sd, addr_d, m, n, n * 4, 2, store=True)
            store_count += 1

    builder.release(fence_bit)
    builder.set_completion(
        [fence_bit],
        constraints.completion_timeout(total_lines, mma_cells))

    shape_stressed = bool(params.get("shape_stress"))
    meta = {
        "chains": n_chains,
        "combos": combos,
        "total_lines": total_lines,
        "mma_cells": mma_cells,
        "has_store": store_count > 0,
        "store_count": store_count,
        "mma_count": n_chains,
        "known_bug_shapes": shape_stressed,
        "tags": (["shape_stress"] if shape_stressed else [])
                + (["fp"] if params.get("fp") else []),
        "nemu_safe": not shape_stressed,
    }
    return GeneratedCase(None, builder.dumps(), "mma_chain", params, meta)
