"""Byte-stable case JSON writer.

Key order is fixed, addresses/strides are emitted as "0x…" strings exactly
like the hand-written corpus, and json.dumps separators are pinned, so the
same seed always produces the same bytes on disk (diff-friendly, and the
manifest fingerprint check is meaningful).
"""

import json

_ROOT_ORDER = ("version", "name", "command_timeout", "drain_cycles",
               "memory_response_latency", "memory_response_source_delay",
               "memory_init", "operations", "completion")


def _hexify(value):
    return "0x{:x}".format(value) if isinstance(value, int) else value


class CaseBuilder(object):
    """Accumulates a case dict with corpus field order per op."""

    def __init__(self, name, command_timeout=8192, drain_cycles=64,
                 latency=8, source_delay=1):
        self.case = {}
        self.case["version"] = 1
        self.case["name"] = name
        self.case["command_timeout"] = command_timeout
        self.case["drain_cycles"] = drain_cycles
        self.case["memory_response_latency"] = latency
        self.case["memory_response_source_delay"] = source_delay
        self.case["memory_init"] = []
        self.case["operations"] = []
        self._completion = None

    def init_pattern(self, address, pattern, size):
        self.case["memory_init"].append(
            {"address": _hexify(address), "pattern": pattern, "size": size})
        return self

    def set_completion(self, bits, timeout):
        mask = 0
        for bit in bits:
            mask |= 1 << bit
        self._completion = {"release_mask": "0x{:x}".format(mask),
                            "timeout": timeout}
        return self

    def lsu(self, target, matrix, address, rows, columns, stride,
            element_width, store=False, label=None):
        op = {"type": "lsu", "label": label or "", "target": target,
              "matrix": matrix, "address": _hexify(address),
              "store": store, "transpose": False,
              "rows": rows, "columns": columns,
              "stride": _hexify(stride), "element_width": element_width}
        self.case["operations"].append(op)
        return op

    def mma(self, source_a, source_b, destination, m, n, k, types,
            saturate=False, label=None):
        op = {"type": "mma", "label": label or "",
              "source_a": source_a, "source_b": source_b,
              "destination": destination,
              "m": m, "n": n, "k": k,
              "source_a_type": types["source_a_type"],
              "source_b_type": types["source_b_type"],
              "destination_type": types["destination_type"],
              "is_fp": types["is_fp"]}
        if saturate:
            op["saturate"] = True
        self.case["operations"].append(op)
        return op

    def mzero(self, matrix, label=None):
        op = {"type": "mzero", "label": label or "", "matrix": matrix}
        self.case["operations"].append(op)
        return op

    def release(self, sync_bit, label=None):
        op = {"type": "release", "label": label or "", "sync_read": sync_bit}
        self.case["operations"].append(op)
        return op

    def build(self):
        case = {}
        for key in _ROOT_ORDER:
            if key == "completion":
                if self._completion is not None:
                    case["completion"] = self._completion
            elif key == "operations":
                case["operations"] = self.case["operations"]
            elif key == "memory_init":
                if self.case["memory_init"]:
                    case["memory_init"] = self.case["memory_init"]
            elif self.case.get(key) is not None:
                case[key] = self.case[key]
        return case

    def dumps(self):
        return json.dumps(self.build(), indent=1, separators=(",", ": "),
                          sort_keys=False) + "\n"
