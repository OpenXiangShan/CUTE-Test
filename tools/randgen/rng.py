"""Deterministic SplitMix64 PRNG and integer-only sampling helpers.

The randgen framework deliberately avoids the `random` module: CPython does
not formally guarantee stream stability for random.Random across versions,
and "same seed -> byte-identical case JSON" is a core requirement (a failing
random case must be exactly reproducible from its filename alone).
"""

import hashlib

_MASK64 = (1 << 64) - 1


class Rng(object):
    """SplitMix64: 30 lines, integer-only, version-stable."""

    def __init__(self, seed):
        self._state = seed & _MASK64

    def next_u64(self):
        self._state = (self._state + 0x9E3779B97F4A7C15) & _MASK64
        z = self._state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & _MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & _MASK64
        return z ^ (z >> 31)

    def below(self, n):
        """Uniform integer in [0, n) via rejection sampling (no modulo bias)."""
        if n <= 0:
            raise ValueError("below() requires n > 0")
        limit = (1 << 64) - ((1 << 64) % n)
        while True:
            value = self.next_u64()
            if value < limit:
                return value % n

    def choice(self, seq):
        return seq[self.below(len(seq))]

    def sample(self, seq, k):
        """k distinct elements, returned in the sequence's own order."""
        if not 0 <= k <= len(seq):
            raise ValueError("sample size out of range")
        indices = list(range(len(seq)))
        picked = []
        for _ in range(k):
            picked.append(indices.pop(self.below(len(indices))))
        return [seq[i] for i in sorted(picked)]

    def shuffle(self, lst):
        for i in range(len(lst) - 1, 0, -1):
            j = self.below(i + 1)
            lst[i], lst[j] = lst[j], lst[i]

    def maybe(self, probability):
        """Bernoulli draw; probability is rounded to 1e-9 granularity."""
        return self.below(10 ** 9) < int(probability * 10 ** 9)


def derive_seed(master, template, index):
    """Per-case seed from (master seed, template name, index) -- the three
    values visible in every generated filename, so any case can be
    regenerated standalone: randgen gen --profile P --master-seed M."""
    text = "{}|{}|{}".format(master, template, index)
    digest = hashlib.sha256(text.encode("utf-8")).digest()
    return int.from_bytes(digest[:8], "big")
