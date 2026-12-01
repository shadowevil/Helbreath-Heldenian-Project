"""Pure-Python XXH3 (64 and 128 bit, seed 0, default secret) for the xcheck harness.

Python's standard library has no xxHash. xcheck needs it to reseal a hand-built or patched
archive (the trailer hash, spec sect. 10) and to rebuild the name hash and hash table (sect. 7).
This is a port of the reference algorithm (xxhash.h 0.8.x); it is checked against archives the
two CLIs wrote (see selfcheck() in xcheck.py). Slow (pure Python): use it on small data only.
"""

M64 = 0xFFFFFFFFFFFFFFFF
M32 = 0xFFFFFFFF
P32_1, P32_2, P32_3 = 0x9E3779B1, 0x85EBCA77, 0xC2B2AE3D
P64_1, P64_2, P64_3 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9
P64_4, P64_5 = 0x85EBCA77C2B2AE63, 0x27D4EB2F165667C5
MX1, MX2 = 0x165667919E3779F9, 0x9FB21C651E98DF25

SECRET = bytes([
    0xb8, 0xfe, 0x6c, 0x39, 0x23, 0xa4, 0x4b, 0xbe, 0x7c, 0x01, 0x81, 0x2c, 0xf7, 0x21, 0xad, 0x1c,
    0xde, 0xd4, 0x6d, 0xe9, 0x83, 0x90, 0x97, 0xdb, 0x72, 0x40, 0xa4, 0xa4, 0xb7, 0xb3, 0x67, 0x1f,
    0xcb, 0x79, 0xe6, 0x4e, 0xcc, 0xc0, 0xe5, 0x78, 0x82, 0x5a, 0xd0, 0x7d, 0xcc, 0xff, 0x72, 0x21,
    0xb8, 0x08, 0x46, 0x74, 0xf7, 0x43, 0x24, 0x8e, 0xe0, 0x35, 0x90, 0xe6, 0x81, 0x3a, 0x26, 0x4c,
    0x3c, 0x28, 0x52, 0xbb, 0x91, 0xc3, 0x00, 0xcb, 0x88, 0xd0, 0x65, 0x8b, 0x1b, 0x53, 0x2e, 0xa3,
    0x71, 0x64, 0x48, 0x97, 0xa2, 0x0d, 0xf9, 0x4e, 0x38, 0x19, 0xef, 0x46, 0xa9, 0xde, 0xac, 0xd8,
    0xa8, 0xfa, 0x76, 0x3f, 0xe3, 0x9c, 0x34, 0x3f, 0xf9, 0xdc, 0xbb, 0xc7, 0xc7, 0x0b, 0x4f, 0x1d,
    0x8a, 0x51, 0xe0, 0x4b, 0xcd, 0xb4, 0x59, 0x31, 0xc8, 0x9f, 0x7e, 0xc9, 0xd9, 0x78, 0x73, 0x64,
    0xea, 0xc5, 0xac, 0x83, 0x34, 0xd3, 0xeb, 0xc3, 0xc5, 0x81, 0xa0, 0xff, 0xfa, 0x13, 0x63, 0xeb,
    0x17, 0x0d, 0xdd, 0x51, 0xb7, 0xf0, 0xda, 0x49, 0xd3, 0x16, 0x55, 0x26, 0x29, 0xd4, 0x68, 0x9e,
    0x2b, 0x16, 0xbe, 0x58, 0x7d, 0x47, 0xa1, 0xfc, 0x8f, 0xf8, 0xb8, 0xd1, 0x7a, 0xd0, 0x31, 0xce,
    0x45, 0xcb, 0x3a, 0x8f, 0x95, 0x16, 0x04, 0x28, 0xaf, 0xd7, 0xfb, 0xca, 0xbb, 0x4b, 0x40, 0x7e,
])


def r32(b, o):
    return int.from_bytes(b[o:o + 4], "little")


def r64(b, o):
    return int.from_bytes(b[o:o + 8], "little")


def rotl64(x, r):
    return ((x << r) | (x >> (64 - r))) & M64


def rotl32(x, r):
    return ((x << r) | (x >> (32 - r))) & M32


def bswap32(x):
    return int.from_bytes(x.to_bytes(4, "little"), "big")


def bswap64(x):
    return int.from_bytes(x.to_bytes(8, "little"), "big")


def mul128(a, b):
    p = a * b
    return p & M64, p >> 64


def fold64(a, b):
    lo, hi = mul128(a, b)
    return lo ^ hi


def xxh64_avalanche(h):
    h ^= h >> 33
    h = (h * P64_2) & M64
    h ^= h >> 29
    h = (h * P64_3) & M64
    h ^= h >> 32
    return h


def avalanche(h):
    h ^= h >> 37
    h = (h * MX1) & M64
    h ^= h >> 32
    return h


def mix16(data, o, sec, so):
    lo, hi = r64(data, o), r64(data, o + 8)
    return fold64(lo ^ r64(sec, so), hi ^ r64(sec, so + 8))


def _long_acc(data):
    sec = SECRET
    acc = [P32_3, P64_1, P64_2, P64_3, P64_4, P32_2, P64_5, P32_1]

    def accumulate_512(o, so):
        for i in range(8):
            val = r64(data, o + 8 * i)
            key = val ^ r64(sec, so + 8 * i)
            acc[i ^ 1] = (acc[i ^ 1] + val) & M64
            acc[i] = (acc[i] + (key & M32) * (key >> 32)) & M64

    def scramble():
        for i in range(8):
            a = acc[i]
            a ^= a >> 47
            a ^= r64(sec, len(sec) - 64 + 8 * i)
            acc[i] = (a * P32_1) & M64

    n = len(data)
    stripes_per_block = (len(sec) - 64) // 8
    block_len = 64 * stripes_per_block
    blocks = (n - 1) // block_len
    for b in range(blocks):
        for s in range(stripes_per_block):
            accumulate_512(b * block_len + s * 64, s * 8)
        scramble()
    stripes = ((n - 1) - block_len * blocks) // 64
    for s in range(stripes):
        accumulate_512(blocks * block_len + s * 64, s * 8)
    accumulate_512(n - 64, len(sec) - 64 - 7)
    return acc


def _merge(acc, so, start):
    result = start
    for i in range(4):
        result = (result + fold64(acc[2 * i] ^ r64(SECRET, so + 16 * i),
                                  acc[2 * i + 1] ^ r64(SECRET, so + 16 * i + 8))) & M64
    return avalanche(result)


def xxh3_64(data):
    data = bytes(data)
    n = len(data)
    s = SECRET
    if n == 0:
        return xxh64_avalanche(r64(s, 56) ^ r64(s, 64))
    if n <= 3:
        combined = (data[0] << 16) | (data[n >> 1] << 24) | data[n - 1] | (n << 8)
        return xxh64_avalanche(combined ^ ((r32(s, 0) ^ r32(s, 4))))
    if n <= 8:
        i1, i2 = r32(data, 0), r32(data, n - 4)
        keyed = (i2 + (i1 << 32)) & M64 ^ (r64(s, 8) ^ r64(s, 16))
        h = keyed
        h ^= rotl64(h, 49) ^ rotl64(h, 24)
        h = (h * MX2) & M64
        h ^= (h >> 35) + n
        h &= M64
        h = (h * MX2) & M64
        return h ^ (h >> 28)
    if n <= 16:
        lo = r64(data, 0) ^ (r64(s, 24) ^ r64(s, 32))
        hi = r64(data, n - 8) ^ (r64(s, 40) ^ r64(s, 48))
        acc = (n + bswap64(lo) + hi + fold64(lo, hi)) & M64
        return avalanche(acc)
    if n <= 128:
        acc = (n * P64_1) & M64
        if n > 32:
            if n > 64:
                if n > 96:
                    acc += mix16(data, 48, s, 96) + mix16(data, n - 64, s, 112)
                acc += mix16(data, 32, s, 64) + mix16(data, n - 48, s, 80)
            acc += mix16(data, 16, s, 32) + mix16(data, n - 32, s, 48)
        acc += mix16(data, 0, s, 0) + mix16(data, n - 16, s, 16)
        return avalanche(acc & M64)
    if n <= 240:
        acc = (n * P64_1) & M64
        rounds = n // 16
        for i in range(8):
            acc += mix16(data, 16 * i, s, 16 * i)
        acc = avalanche(acc & M64)
        for i in range(8, rounds):
            acc += mix16(data, 16 * i, s, 16 * (i - 8) + 3)
        acc += mix16(data, n - 16, s, 136 - 17)
        return avalanche(acc & M64)
    acc = _long_acc(data)
    return _merge(acc, 11, (n * P64_1) & M64)


def _mix32(acc, data, o1, o2, so):
    lo, hi = acc
    lo = (lo + mix16(data, o1, SECRET, so)) & M64
    lo ^= (r64(data, o2) + r64(data, o2 + 8)) & M64
    hi = (hi + mix16(data, o2, SECRET, so + 16)) & M64
    hi ^= (r64(data, o1) + r64(data, o1 + 8)) & M64
    return lo, hi


def _finish128(acc, n):
    lo, hi = acc
    h_lo = (lo + hi) & M64
    h_hi = (lo * P64_1 + hi * P64_4 + n * P64_2) & M64
    return avalanche(h_lo), (0 - avalanche(h_hi)) & M64


def xxh3_128(data):
    """(low64, high64) of XXH3-128, seed 0."""
    data = bytes(data)
    n = len(data)
    s = SECRET
    if n == 0:
        return (xxh64_avalanche(r64(s, 64) ^ r64(s, 72)), xxh64_avalanche(r64(s, 80) ^ r64(s, 88)))
    if n <= 3:
        cl = (data[0] << 16) | (data[n >> 1] << 24) | data[n - 1] | (n << 8)
        ch = rotl32(bswap32(cl), 13)
        kl = cl ^ (r32(s, 0) ^ r32(s, 4))
        kh = ch ^ (r32(s, 8) ^ r32(s, 12))
        return xxh64_avalanche(kl), xxh64_avalanche(kh)
    if n <= 8:
        i_lo, i_hi = r32(data, 0), r32(data, n - 4)
        keyed = ((i_lo + (i_hi << 32)) & M64) ^ (r64(s, 16) ^ r64(s, 24))
        lo, hi = mul128(keyed, (P64_1 + (n << 2)) & M64)
        hi = (hi + (lo << 1)) & M64
        lo ^= hi >> 3
        lo ^= lo >> 35
        lo = (lo * MX2) & M64
        lo ^= lo >> 28
        return lo, avalanche(hi)
    if n <= 16:
        bl = r64(s, 32) ^ r64(s, 40)
        bh = r64(s, 48) ^ r64(s, 56)
        i_lo, i_hi = r64(data, 0), r64(data, n - 8)
        lo, hi = mul128(i_lo ^ i_hi ^ bl, P64_1)
        lo = (lo + ((n - 1) << 54)) & M64
        i_hi ^= bh
        hi = (hi + i_hi + (i_hi & M32) * (P32_2 - 1)) & M64
        lo ^= bswap64(hi)
        h_lo, h_hi = mul128(lo, P64_2)
        h_hi = (h_hi + hi * P64_2) & M64
        return avalanche(h_lo), avalanche(h_hi)
    if n <= 128:
        acc = ((n * P64_1) & M64, 0)
        if n > 32:
            if n > 64:
                if n > 96:
                    acc = _mix32(acc, data, 48, n - 64, 96)
                acc = _mix32(acc, data, 32, n - 48, 64)
            acc = _mix32(acc, data, 16, n - 32, 32)
        acc = _mix32(acc, data, 0, n - 16, 0)
        return _finish128(acc, n)
    if n <= 240:
        acc = ((n * P64_1) & M64, 0)
        rounds = n // 32
        for i in range(4):
            acc = _mix32(acc, data, 32 * i, 32 * i + 16, 32 * i)
        acc = (avalanche(acc[0]), avalanche(acc[1]))
        for i in range(4, rounds):
            acc = _mix32(acc, data, 32 * i, 32 * i + 16, 3 + 32 * (i - 4))
        acc = _mix32(acc, data, n - 16, n - 32, 136 - 17 - 16)
        return _finish128(acc, n)
    acc = _long_acc(data)
    lo = _merge(acc, 11, (n * P64_1) & M64)
    hi = _merge(acc, len(s) - 64 - 11, (~(n * P64_2)) & M64)
    return lo, hi
