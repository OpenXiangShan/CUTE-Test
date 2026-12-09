"""Exact result bits for CUTE's prepacked E2M1/E8M0 MMA with FP32 RNE."""

MAX_K = 64
MX_BLOCK_K = 32

_E2M1_HALF_UNITS = (0, 1, 2, 3, 4, 6, 8, 12, 0, -1, -2, -3, -4, -6, -8, -12)
_E2M1_SIGN = 0x8
_E8M0_NAN = 0xFF
_FP32_SIGN = 0x80000000
_FP32_INF = 0x7F800000
_FP32_NAN = 0x7FC00000
_FP32_FRACTION_BITS = 23
_FP32_HIDDEN_BIT = 1 << _FP32_FRACTION_BITS
_FP32_FRACTION_MASK = _FP32_HIDDEN_BIT - 1
_FP32_EXPONENT_BIAS = 127
_FP32_MIN_SUBNORMAL_EXPONENT = -149

# Each input is an integer in half-units times 2**(scale - 127).
# A product therefore has units of 2**(scale_a + scale_b - 256).
# Both FP32 inputs and all finite MX products are multiples of 2**-256.
_PRODUCT_UNIT_EXPONENT = -256


def _fp32_units(bits):
    biased_exponent = (bits >> _FP32_FRACTION_BITS) & 0xFF
    fraction = bits & _FP32_FRACTION_MASK
    if biased_exponent:
        fraction |= _FP32_HIDDEN_BIT
    exponent = max(biased_exponent, 1) - _FP32_EXPONENT_BIAS - _FP32_FRACTION_BITS
    units = fraction << (exponent - _PRODUCT_UNIT_EXPONENT)
    return -units if bits & _FP32_SIGN else units


def _round_fp32(units):
    if units == 0:
        return 0
    sign = _FP32_SIGN if units < 0 else 0
    magnitude = abs(units)
    exponent = magnitude.bit_length() - 1 + _PRODUCT_UNIT_EXPONENT
    quantum = max(_FP32_MIN_SUBNORMAL_EXPONENT, exponent - _FP32_FRACTION_BITS)
    step = 1 << (quantum - _PRODUCT_UNIT_EXPONENT)
    significand, remainder = divmod(magnitude, step)
    halfway = step >> 1
    if remainder > halfway or (remainder == halfway and significand % 2):
        significand += 1
    if significand < _FP32_HIDDEN_BIT:
        return sign | significand  # Subnormal or signed zero.

    exponent = quantum + _FP32_FRACTION_BITS
    if significand == 2 * _FP32_HIDDEN_BIT:
        significand >>= 1
        exponent += 1
    if exponent > _FP32_EXPONENT_BIAS:
        return sign | _FP32_INF
    exponent_bits = (exponent + _FP32_EXPONENT_BIAS) << _FP32_FRACTION_BITS
    return sign | exponent_bits | (significand & _FP32_FRACTION_MASK)


def _unpack_rows(data_rows, scale_rows, k, operand):
    if not data_rows or len(data_rows) != len(scale_rows):
        raise ValueError(f"{operand} needs nonempty data rows and one scale row for each")
    data_bytes = (k + 1) // 2
    block_count = (k + MX_BLOCK_K - 1) // MX_BLOCK_K
    rows = []
    for index, (data, scales) in enumerate(zip(data_rows, scale_rows)):
        if not isinstance(data, bytes) or not isinstance(scales, bytes):
            raise TypeError(f"{operand} row {index}: data and scales must be bytes")
        if len(data) < data_bytes or len(scales) < block_count:
            raise ValueError(f"{operand} row {index}: K={k} needs {data_bytes} data bytes "
                             f"and {block_count} scales")
        codes = [(data[lane // 2] >> (4 * (lane % 2))) & 0xF for lane in range(k)]
        rows.append([(codes[start:start + MX_BLOCK_K], scales[block])
                     for block, start in enumerate(range(0, k, MX_BLOCK_K))])
    return rows


def _add_block(accumulator, codes_a, codes_b, scale_a, scale_b):
    magnitude = accumulator & ~_FP32_SIGN
    if scale_a == _E8M0_NAN or scale_b == _E8M0_NAN or magnitude > _FP32_INF:
        return _FP32_NAN
    if magnitude == _FP32_INF:
        return accumulator  # A finite exact contribution cannot change infinity.

    dot = sum(_E2M1_HALF_UNITS[a] * _E2M1_HALF_UNITS[b]
              for a, b in zip(codes_a, codes_b))
    # If the dot is zero and every live product has negative sign, all of
    # those products are negative zeros. RNE preserves -0 when C is also -0.
    if dot == 0 and accumulator == _FP32_SIGN and all(
            (a ^ b) & _E2M1_SIGN for a, b in zip(codes_a, codes_b)):
        return _FP32_SIGN
    product_units = dot << (scale_a + scale_b)
    return _round_fp32(_fp32_units(accumulator) + product_units)


def mma(a_rows, b_rows, scale_a_rows, scale_b_rows, *, k, initial_c=None):
    """Return the M-by-N matrix of unsigned FP32 bit words.

    Each A row (one per output row) and B row (one per output column) is
    packed along K, starting at the low nibble. Each corresponding scale row
    holds one E8M0 byte per 32 K elements. Rows are bytes and may include
    padding, which is ignored. initial_c is an optional M-by-N matrix of
    FP32 bit words, defaulting to +0. Each live block is added and rounded in
    increasing K order. The reference returns value bits only.
    """
    if type(k) is not int or not 1 <= k <= MAX_K:
        raise ValueError(f"K must be an integer in [1, {MAX_K}]")
    a = _unpack_rows(a_rows, scale_a_rows, k, "A")
    b = _unpack_rows(b_rows, scale_b_rows, k, "B")

    if initial_c is None:
        initial_c = [[0] * len(b) for _ in a]
    if len(initial_c) != len(a) or any(len(row) != len(b) for row in initial_c):
        raise ValueError("initial C must be an M-by-N matrix")
    if any(type(bits) is not int or not 0 <= bits <= 0xFFFFFFFF
           for row in initial_c for bits in row):
        raise ValueError("initial C entries must be unsigned 32-bit words")

    result = []
    for a_blocks, c_row in zip(a, initial_c):
        result_row = []
        for b_blocks, accumulator in zip(b, c_row):
            for (codes_a, scale_a), (codes_b, scale_b) in zip(a_blocks, b_blocks):
                accumulator = _add_block(accumulator, codes_a, codes_b, scale_a, scale_b)
            result_row.append(accumulator)
        result.append(result_row)
    return result
