"""The .hba archive (HBA1, version_minor 0): one file, no encryption, no dictionary, no whiteouts.

The bytes follow hba-lib's docs/hba/spec.md. write_archive() streams encoded entries to a file; archive reads one
back and checks everything the spec asks a reader to check.
"""

import os
import struct
import uuid
import zlib

import zstandard

from xxh3_fast import digest_128, xxh3_64

MAGIC = b"HBA1"
HEADER_SIZE = 128
FOOTER_SIZE = 32
RECORD_SIZE = 80
EMPTY_SLOT = 0xFFFFFFFF
DATA, IMAGE, SPRITESHEET, AUDIO = 0, 1, 2, 3
TYPE_NAMES = {DATA: "data", IMAGE: "image", SPRITESHEET: "spritesheet", AUDIO: "audio"}
FLAG_ZSTD = 1

HEADER = struct.Struct("<4sHH16sII11QII")
RECORD = struct.Struct("<16sQQQQIHHHII12sH")
FOOTER = struct.Struct("<Q16sI4s")
assert HEADER.size == HEADER_SIZE and RECORD.size == RECORD_SIZE and FOOTER.size == FOOTER_SIZE

RESERVED = {"CON", "PRN", "AUX", "NUL"} | {p + d for p in ("COM", "LPT") for d in "123456789¹²³"}


class hba_error(Exception):
	"""The archive is corrupt, or an entry cannot be written."""


def invalid_path_reason(path):
	"""Why spec section 6 refuses this path, or None."""
	if not path:
		return "empty path"
	try:
		if len(path.encode("utf-8")) > 0xFFFF:
			return "too long"
	except UnicodeEncodeError:
		return "not valid UTF-8"
	for seg in path.split("/"):
		if seg in ("", ".", ".."):
			return "empty, '.' or '..' segment"
		if any(c in "\\:" or ord(c) < 0x20 or ord(c) == 0x7F for c in seg):
			return "forbidden character"
		if seg[-1] in ". ":
			return "segment ends in '.' or ' '"
		if seg.split(".")[0].rstrip(" ").upper() in RESERVED:
			return "reserved device name"
	return None


class entry:
	"""One encoded entry: what a worker hands to the writer."""

	__slots__ = ("path", "type", "meta", "blob", "raw_size", "content_hash", "flags")

	def __init__(self, path, type_, meta, blob, raw_size, content_hash, flags):
		self.path, self.type, self.meta, self.blob = path, type_, meta, blob
		self.raw_size, self.content_hash, self.flags = raw_size, content_hash, flags


def encode(path, type_, meta, raw, level, compress=True):
	"""Encode one entry: zstd when it makes the blob smaller, else stored raw."""
	blob, flags = raw, 0
	if compress and raw:
		packed = zstandard.ZstdCompressor(level=level, write_content_size=True).compress(raw)
		if len(packed) < len(raw):
			blob, flags = packed, FLAG_ZSTD
	return entry(path, type_, meta, blob, len(raw), digest_128(raw), flags)


def write_archive(out_path, entries):
	"""Write the entries in the order given. Equal content is stored once. Returns (entries, shared blobs, file size)."""
	tmp = out_path + ".tmp"
	records, paths, metas, seen = [], bytearray(), bytearray(), set()
	blobs, shared, first = {}, 0, zlib.crc32(b"")
	f = open(tmp, "xb")  # a .tmp that is already there is not ours: refuse, do not remove it
	try:
		with f:
			f.write(bytes(HEADER_SIZE))
			pos = HEADER_SIZE
			for e in entries:
				reason = invalid_path_reason(e.path)
				if reason:
					raise hba_error("invalid entry path '%s': %s" % (e.path, reason))
				if e.path in seen:
					raise hba_error("path '%s' given twice" % e.path)
				seen.add(e.path)
				key = (e.content_hash, e.flags, e.raw_size, len(e.blob))
				if key in blobs:
					offset = blobs[key]
					shared += 1
				else:
					offset = blobs[key] = pos
					f.write(e.blob)
					pos += len(e.blob)
					pad = -pos % 16
					f.write(bytes(pad))
					pos += pad
				first = zlib.crc32(e.path.encode("utf-8") + e.content_hash, first)
				p = e.path.encode("utf-8")
				records.append((xxh3_64(p), p, RECORD.pack(e.content_hash, xxh3_64(p), offset, len(e.blob), e.raw_size, len(paths), len(p), e.type,
					e.flags, len(metas) if e.meta else 0, len(e.meta), bytes(12), 0)))
				paths += p
				metas += e.meta
			slots = 1
			while len(records) > slots * 0.7 or slots <= len(records):
				slots *= 2
			table = [EMPTY_SLOT] * slots
			for i, (h, _, _) in enumerate(records):
				s = h & (slots - 1)
				while table[s] != EMPTY_SLOT:
					s = (s + 1) & (slots - 1)
				table[s] = i
			index = b"".join(r for _, _, r in records)
			hashes = struct.pack("<%dI" % slots, *table)
			trailer = bytes(metas) + bytes(paths) + index + hashes
			trailer_offset = pos
			meta_o = trailer_offset
			path_o = meta_o + len(metas)
			index_o = path_o + len(paths)
			hash_o = index_o + len(index)
			f.write(trailer)
			f.write(FOOTER.pack(trailer_offset, digest_128(trailer), 0, MAGIC))
			# the uuid comes from the content, so the same tree gives the same file
			uid = uuid.uuid5(uuid.NAMESPACE_URL, "hba:%s:%08x:%d" % (os.path.basename(out_path), first, pos)).bytes
			f.seek(0)
			f.write(HEADER.pack(MAGIC, 0, 0, uid, 0, 0, HEADER_SIZE, pos - HEADER_SIZE, 0, 0, meta_o, len(metas), path_o, len(paths),
				index_o, len(index), hash_o, len(records), slots))
			f.flush()
			os.fsync(f.fileno())
		os.replace(tmp, out_path)
	except BaseException:
		os.remove(tmp)
		raise
	return len(records), shared, os.path.getsize(out_path)


class archive:
	"""A read-only archive. Opening checks the header, the trailer hash and every record; read() checks the content."""

	def __init__(self, path):
		self._file = open(path, "rb")
		try:
			self._open()
		except struct.error as err:
			self.close()
			raise hba_error("corrupt archive: %s" % err)
		except BaseException:
			self.close()
			raise

	def close(self):
		self._file.close()

	def __enter__(self):
		return self

	def __exit__(self, *_):
		self.close()

	@staticmethod
	def _need(ok, what):
		if not ok:
			raise hba_error("corrupt archive: " + what)

	def _open(self):
		f, need = self._file, self._need
		f.seek(0, 2)
		size = f.tell()
		need(size >= HEADER_SIZE + FOOTER_SIZE, "too short")
		f.seek(0)
		(magic, minor, flags, _, enc, kdf, data_o, used, dict_o, dict_n, meta_o, meta_n, path_o, path_n, index_o, index_n, hash_o, count,
			slots) = HEADER.unpack(f.read(HEADER_SIZE))
		f.seek(size - FOOTER_SIZE)
		self.footer = f.read(FOOTER_SIZE)
		trailer_o, trailer_hash, parts, foot = FOOTER.unpack(self.footer)
		need(magic == MAGIC and foot == MAGIC, "magic")
		need(minor <= 1 and flags == 0 and enc == 0 and kdf == 0 and parts == 0, "a feature this reader does not support")
		need(dict_o == 0 and dict_n == 0, "dictionary")
		need(data_o >= HEADER_SIZE and data_o + used == trailer_o and trailer_o <= size - FOOTER_SIZE, "data region")
		need(index_n == count * RECORD_SIZE and slots > count and slots & (slots - 1) == 0, "index or table size")
		sections = sorted((o, n) for o, n in ((meta_o, meta_n), (path_o, path_n), (index_o, index_n), (hash_o, slots * 4)) if n)
		at = trailer_o
		for o, n in sections:
			need(o == at, "trailer sections do not tile")
			at += n
		need(at == size - FOOTER_SIZE, "trailer sections do not reach the footer")
		need(all(trailer_o <= o <= size - FOOTER_SIZE for o in (meta_o, path_o, index_o, hash_o)), "section offset")
		f.seek(trailer_o)
		trailer = f.read(size - FOOTER_SIZE - trailer_o)
		need(digest_128(trailer) == trailer_hash, "trailer hash")
		part = lambda o, n: trailer[o - trailer_o:o - trailer_o + n]
		metas, paths = part(meta_o, meta_n), part(path_o, path_n)
		self._table = struct.unpack("<%dI" % slots, part(hash_o, slots * 4))
		self._records = []
		for r in RECORD.iter_unpack(part(index_o, index_n)):
			content, name_hash, off, stored, raw_n, p_o, p_n, type_, flag, m_o, m_n, nonce, reserved = r
			need(p_o + p_n <= path_n and m_o + m_n <= meta_n and (m_n or not m_o), "record slice")
			need(type_ in TYPE_NAMES, "unsupported entry type %d" % type_)
			need(flag in (0, FLAG_ZSTD) and reserved == 0 and nonce == bytes(12), "record flags")
			need(flag or stored == raw_n, "stored size")
			need(off >= data_o and off % 16 == 0 and off + stored <= trailer_o, "blob range")
			try:
				path = paths[p_o:p_o + p_n].decode("utf-8")
			except UnicodeDecodeError:
				raise hba_error("corrupt archive: path is not UTF-8")
			need(invalid_path_reason(path) is None, "invalid path")
			need(xxh3_64(path.encode("utf-8")) == name_hash, "name hash of " + path)
			self._records.append((path, name_hash, content, off, stored, raw_n, type_, flag, metas[m_o:m_o + m_n]))
		need(len({r[0] for r in self._records}) == count, "a path twice")

	def paths(self):
		return [r[0] for r in self._records]

	def find(self, path):
		"""The record of a path, through the archive's own hash table, or None."""
		mask = len(self._table) - 1
		h = xxh3_64(path.encode("utf-8"))
		s = h & mask
		for _ in range(len(self._table)):
			i = self._table[s]
			if i == EMPTY_SLOT:
				return None
			self._need(i < len(self._records), "hash table slot")
			if self._records[i][1] == h and self._records[i][0] == path:
				return self._records[i]
			s = (s + 1) & mask
		return None

	def read(self, path):
		"""(type, meta bytes, raw bytes) of a path; the raw bytes have passed the content hash."""
		r = self.find(path)
		if r is None:
			raise KeyError(path)
		_, _, content, off, stored, raw_n, type_, flag, meta = r
		self._file.seek(off)
		blob = self._file.read(stored)
		self._need(len(blob) == stored, "%s: short blob" % path)
		if flag & FLAG_ZSTD:
			try:
				declared = zstandard.frame_content_size(blob)
				self._need(declared in (-1, raw_n) and (raw_n or declared == 0), "%s: frame size" % path)
				blob = zstandard.ZstdDecompressor().decompress(blob, max_output_size=raw_n, allow_extra_data=False)
			except zstandard.ZstdError as err:
				raise hba_error("corrupt archive: %s: zstd decode failed (%s)" % (path, err))
		self._need(len(blob) == raw_n and digest_128(blob) == content, "%s: content hash" % path)
		return type_, meta, blob

	def stored_entry(self, path):
		"""The entry of a path as it is stored (blob still compressed, content hash from the record), for writing it into
		another archive without encoding it again. The blob is not decoded, so only its length and its zstd frame's declared
		size are checked, not its bytes against the content hash: `hba_pack.py verify` catches bit rot."""
		r = self.find(path)
		if r is None:
			raise KeyError(path)
		_, _, content, off, stored, raw_n, type_, flag, meta = r
		self._file.seek(off)
		blob = self._file.read(stored)
		self._need(len(blob) == stored, "%s: short blob" % path)
		if flag & FLAG_ZSTD:
			try:
				self._need(zstandard.frame_content_size(blob) in (-1, raw_n), "%s: frame size" % path)
			except zstandard.ZstdError as err:
				raise hba_error("corrupt archive: %s: zstd frame (%s)" % (path, err))
		return entry(path, type_, meta, blob, raw_n, content, flag)

	def sizes(self):
		"""(path, type, stored size, raw size) of every entry."""
		return [(r[0], r[6], r[4], r[5]) for r in self._records]
