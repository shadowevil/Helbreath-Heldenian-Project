"""XXH3 fast enough for pictures: the long-input loop of xxh3.py in numpy. Short inputs use xxh3.py as it is."""

import struct

import numpy as np

import xxh3

STRIPES = (len(xxh3.SECRET) - 64) // 8
BLOCK = 64 * STRIPES
CHUNK = 4096
LOW = np.uint64(xxh3.M32)
KEYS = np.array([[xxh3.r64(xxh3.SECRET, s * 8 + 8 * i) for i in range(8)] for s in range(STRIPES)], dtype=np.uint64)
SCRAMBLE = np.array([xxh3.r64(xxh3.SECRET, len(xxh3.SECRET) - 64 + 8 * i) for i in range(8)], dtype=np.uint64)
LAST = np.array([[xxh3.r64(xxh3.SECRET, len(xxh3.SECRET) - 64 - 7 + 8 * i) for i in range(8)]], dtype=np.uint64)
SWAP = [1, 0, 3, 2, 5, 4, 7, 6]
PRIME = np.uint64(xxh3.P32_1)
SHIFT = np.uint64(47)
HALF = np.uint64(32)


def _sums(stripes, keys):
	"""What each stripe adds to the eight lanes, summed over axis -2 (wrapping)."""
	k = stripes ^ keys
	return ((k & LOW) * (k >> HALF) + stripes[..., SWAP]).sum(axis=-2, dtype=np.uint64)


def _long_acc(data):
	n = len(data)
	blocks = (n - 1) // BLOCK
	acc = np.array([xxh3.P32_3, xxh3.P64_1, xxh3.P64_2, xxh3.P64_3, xxh3.P64_4, xxh3.P32_2, xxh3.P64_5, xxh3.P32_1], dtype=np.uint64)
	for start in range(0, blocks, CHUNK):
		m = min(CHUNK, blocks - start)
		part = np.frombuffer(data, "<u8", m * BLOCK // 8, start * BLOCK).reshape(m, STRIPES, 8)
		for row in _sums(part, KEYS):
			acc += row
			acc ^= acc >> SHIFT
			acc ^= SCRAMBLE
			acc *= PRIME
	rest = ((n - 1) - BLOCK * blocks) // 64
	if rest:
		acc += _sums(np.frombuffer(data, "<u8", rest * 8, blocks * BLOCK).reshape(rest, 8), KEYS[:rest])
	acc += _sums(np.frombuffer(data, "<u8", 8, n - 64).reshape(1, 8), LAST)
	return [int(a) for a in acc]


def xxh3_64(data):
	"""XXH3-64, seed 0."""
	n = len(data)
	if n <= 240:
		return xxh3.xxh3_64(data)
	return xxh3._merge(_long_acc(data), 11, (n * xxh3.P64_1) & xxh3.M64)


def xxh3_128(data):
	"""(low64, high64) of XXH3-128, seed 0."""
	n = len(data)
	if n <= 240:
		return xxh3.xxh3_128(data)
	acc = _long_acc(data)
	high = ~(n * xxh3.P64_2) & xxh3.M64
	return (xxh3._merge(acc, 11, (n * xxh3.P64_1) & xxh3.M64), xxh3._merge(acc, len(xxh3.SECRET) - 64 - 11, high))


def digest_128(data):
	"""The 16 bytes an archive stores: little-endian low64 then high64."""
	return struct.pack("<QQ", *xxh3_128(data))
