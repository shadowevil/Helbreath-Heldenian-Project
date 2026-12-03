#pragma once

#include "hba/codec.h"
#include "hba/format.h"
#include "hba/hash.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// In-memory model of a .hba archive (docs/hba/spec.md) plus load/save/mutation. The whole
// format is implemented: header, data region, meta region, path blob, index, hash table and
// footer; per-entry zstd compression (optionally against a shared, trained dictionary);
// per-entry AES-256-GCM authenticated encryption; and spanned sets (a primary .hba plus
// .hbapN data sidecars). Three ways in: open() decodes and verifies every payload into memory;
// edit() reads only the directory, decodes single entries on demand (materialize) and can be
// modified and saved; mount() is edit() made read-only, for the game client. All three hold the
// archive's files open and read them as one snapshot. Every read checks the header against the
// footer (spec sect. 10) and each entry's content_hash (spec sect. 4). save() always writes a
// clean file with no dead space (it is effectively a compact); there is no in-place append. A
// save copies the stored blob of every entry it does not have to encode again (spec sect. 8,
// "Unchanged entries") and verifies each blob it copies, so its cost is the copy, that check and
// what changed. A save that finds a corrupt entry is refused and changes nothing.

namespace hb::hba
{

namespace detail
{
class mounted_file; // a volume held open by a mount (src/mounted_file.h)
}

// Exactly one alternative is populated; its index maps 1:1 onto entry_type
// (monostate = data, image_meta = image, spritesheet_meta = spritesheet, audio_meta = audio,
// whiteout_meta = whiteout; HBA-0072).
using entry_meta = std::variant<std::monostate, image_meta, spritesheet_meta, audio_meta, whiteout_meta>;

struct entry
{
	std::string path;                 // virtual path, '/'-separated, no leading slash
	std::vector<std::uint8_t> raw;    // uncompressed, pre-encryption payload
	entry_meta meta;                  // type-specific side data (see spec sec 5)
	content_digest content_hash{};    // XXH3-128 of raw; filled on add/save
	bool compress = true;             // apply zstd on save (set false for already-compressed data)

	// Populated when the entry is loaded from disk (0 / unset for an in-memory entry that
	// has not been saved yet) - lets tools report per-entry on-disk size and flags.
	std::uint64_t stored_size = 0;
	std::uint16_t on_disk_flags = 0;

	// Decoded (pre-transform) payload length in bytes. Set on add/put and on load, so it is
	// valid on a mount()ed archive too, where .raw stays empty until materialize().
	std::uint64_t raw_size = 0;

	[[nodiscard]] entry_type type() const
	{
		return static_cast<entry_type>(meta.index());
	}
};

// Thrown by archive::verify_key() when none of the entries it probes authenticates under the
// archive's key: the key is not the one the archive was sealed with (HBA-0054). The message names
// the archive. A std::runtime_error, so existing handlers still catch it.
class wrong_key_error : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

// Spec sect. 6, a valid entry path (HBA-0065): non-empty, valid UTF-8, '/'-separated segments that
// are each non-empty, not "." or "..", and free of '\', ':' and control characters (U+0000-U+001F,
// U+007F), not ending in '.' or ' ', and not a reserved device name (CON, PRN, AUX, NUL, COM1-9,
// LPT1-9, COM and LPT before a superscript 1-3, any case, alone or before an extension, trailing
// spaces before the first '.' ignored: "con .txt" is reserved); so never
// absolute, never a drive or root name,
// never climbing out of a folder, and always a name the file system writes as given. Returns
// why path is not valid, or an empty string when it is. add, put and move refuse an invalid path
// ("invalid entry path '<path>': <reason>"); open, edit and mount reject an archive holding one
// ("corrupt archive: invalid entry path ...").
[[nodiscard]] std::string invalid_path_reason(std::string_view path);

// path made safe to print: printable ASCII as is, every other byte as \xNN.
[[nodiscard]] std::string printable_path(std::string_view path);

// Why finish_save() left a set alone (spec sect. 8, "Finishing an interrupted save", step 2).
enum class finish_save_refusal
{
	none,                 // not refused: the set was finished
	no_tmp,               // 2a: no file of the set has a ".tmp" candidate
	current_set_verifies, // 2b: the final files alone open and verify; their ".tmp" are leftovers
	candidates_invalid,   // 2c: the candidate set does not pass a full verify
	key_required,         // the set is encrypted and no 32-byte key was given
};

// The reason code the toolkit CLIs print: "no-tmp", "current-set-verifies", "candidates-invalid",
// "key-required" ("" for none).
[[nodiscard]] std::string_view refusal_code(finish_save_refusal refusal);

struct finish_save_result
{
	bool finished = false;                        // the set was rolled forward and verifies
	finish_save_refusal refusal = finish_save_refusal::none;
	std::string detail;                           // candidates_invalid: the first verify error
	std::vector<std::filesystem::path> swapped;   // final paths given their ".tmp", in swap order
	std::vector<std::filesystem::path> removed;   // sidecars (and their ".tmp") past the new count
};

// Finishes a spanned save that was interrupted between its per-file swaps (spec sect. 8,
// "Finishing an interrupted save"): the explicit repair operation, and the only code in the
// library that renames a ".tmp" into place (open, mount and save never do). path is the primary.
// Each file's candidate is "<file>.tmp" when present, else the file; the candidate primary's parts
// table defines the set. It changes nothing and returns a refusal unless at least one candidate is
// a ".tmp", the final files alone fail to open or verify, and the candidate set passes a full
// verify (header, trailer hash, sidecar lengths, every content hash). Then it swaps each ".tmp"
// over its final name with the save's replacing rename, removes sidecars past the candidate count,
// and verifies the finished set. key (32 bytes) is required for an encrypted set. Throws
// std::runtime_error when a swap or the final verify fails; the error names the files already
// swapped, and running finish_save again completes the set (a swap does not change the candidates).
[[nodiscard]] finish_save_result finish_save(const std::filesystem::path& path,
                                             std::span<const std::uint8_t> key = {});

class archive
{
public:
	// A fresh, empty archive with a newly generated random uuid.
	archive();

	// Loads an existing .hba file with every payload decoded into its entry's .raw. Throws
	// std::runtime_error on a bad magic, a header that is inconsistent with the footer (spec
	// sect. 10), a failed trailer hash, any truncation, or any entry whose decoded bytes do not
	// match its content_hash (spec sect. 4 read-side check; one bad entry fails the whole open).
	// key (32 bytes) is required to open an encrypted archive and ignored otherwise. Like a mount,
	// the archive keeps the set's files open (read and delete sharing, no write sharing) until its
	// last copy is destroyed, so a later save can copy the stored blobs of unchanged entries; see
	// mount() for what that sharing allows.
	[[nodiscard]] static archive open(const std::filesystem::path& path,
	                                  std::span<const std::uint8_t> key = {});

	// Opens an archive to modify and save it without decoding it: reads only the directory, as
	// mount() does, and holds the files the same way, but add, put, remove, move, the dictionary
	// and encryption setters and save all work. An entry read from disk has an empty .raw (its
	// payload is read with materialize()); an entry added or replaced since has its payload in
	// .raw. Nothing is verified up front, so edit() itself does not fail on a corrupt entry; the
	// save does, unless the corrupt entries were removed or replaced first (see save). This is the
	// cheap way to change a large archive; the toolkit CLI's mutating commands use it.
	[[nodiscard]] static archive edit(const std::filesystem::path& path,
	                                  std::span<const std::uint8_t> key = {});

	// Writes a clean archive (no dead space) in the shape part_size_bytes() names: one .hba file
	// when it is 0, else a spanned set with that cap, as save_split(path, part_size_bytes()). An
	// archive opened from a spanned set therefore saves as a spanned set at the cap it was split at
	// (spec sect. 8, "Re-saving a spanned set"), so no mutation turns it into one file as a side
	// effect; set_part_size_bytes(0) asks for one file. key (32 bytes) is required when encryption
	// is set (see set_encryption) and ignored otherwise. Throws on IO failure, and on a mounted()
	// archive (read-only). Atomic per file; see save_split.
	//
	// Unchanged entries (spec sect. 8): an entry read from disk whose content and transform have
	// not changed is written by copying its stored blob from the files this archive holds, with
	// the same flags, sizes, content hash and nonce: no decode, no encode, so raw stays raw and a
	// compressed blob keeps its level. An entry is encoded again only when it was added or replaced
	// (put); when it is encrypted and its path changed (decrypted and encrypted again under a fresh
	// nonce, its compressed form kept); when it was compressed against a dictionary that has since
	// been replaced or removed; when encryption is turned on or off or the key differs from the one
	// the archive was read with (re-sealed, its compressed form kept); or after recompress_all().
	//
	// A corrupt entry is never carried along (spec sect. 8): before anything is written, every blob
	// the save copies is read, run through the read pipeline (decrypt, decompress) and checked
	// against its content hash, one entry at a time per thread on up to four threads, and the
	// decoded bytes are dropped. A blob open() decoded is not checked again, and one the save
	// decodes anyway (to encode it again or re-seal it) is checked by that. If any entry fails, the
	// save throws std::runtime_error naming every failing entry (one "  <path>: <cause>" line
	// each), writes no file and leaves every final file as it was. An entry that was removed or
	// replaced is not copied, so it is not checked: removing or replacing the corrupt entries, all
	// of them in one save, is how a damaged archive is made saveable again.
	//
	// A changed compress choice (entry.compress differs from what it was when the entry was read or
	// last saved) encodes that entry again by the new choice; every other entry is copied (spec
	// sect. 8, HBA-0046). An entry that must be re-sealed (path or key changed) and whose blob
	// fails authentication or its content hash fails the save like any other corrupt entry.
	//
	// After a successful save the archive reads from the files it just wrote: it re-reads their
	// directory and holds them as open() does (spec sect. 8, HBA-0046), so a later save copies
	// unchanged blobs from them. This holds for an archive created in memory too: its first save
	// encodes everything, later saves copy. Payloads already in memory (.raw) stay there.
	//
	// Standing ".tmp" files (spec sect. 8, HBA-0051): when a ".tmp" sibling of a file the save will
	// write or remove (the primary, its sidecars, sidecars past the new count) already exists, the
	// save first, before any entry is copied or encoded, runs a full verify of the set when it saves
	// over the files it was read from, and goes on only if every entry verifies; saving to any other
	// set, or when that verify fails, it throws ("interrupted save files present: ...; run
	// finish-save", after the verify failures) before writing anything.
	//
	// A spanned save refuses a cap below min_part_size_bytes() before anything is copied, encoded or
	// written: "part size <N> is too small; the smallest workable cap is <M> bytes" (HBA-0062).
	//
	// A set whose parts table records part_size_bytes 0 is refused by save() until the caller
	// chooses a shape with set_part_size_bytes() (spec sect. 8, HBA-0042); save_split() is explicit.
	//
	// Saving over the archive's own files works while it holds them: the swap replaces open files.
	// On a file system that cannot do that, the save closes this archive's handles on the files it
	// replaces just before the swap. This archive then reads from the new files as above; any other
	// archive object sharing the closed handles (a copy) fails its next read with an error saying so.
	// Do not save while another thread reads this archive or a copy of it.
	void save(const std::filesystem::path& path, std::span<const std::uint8_t> key = {});

	// Writes the archive across as many files as needed so no single file exceeds
	// part_max_bytes. Everything but the bulk data stays in the primary <path> (.hba): header,
	// the whole directory/trailer, a small parts table, and the footer, followed by the first
	// data volume; overflow data spills into sidecar files <path> + "p1", "p2", ... All parts
	// are required to reopen the archive. When the whole archive fits, this writes a single
	// ordinary .hba (byte-identical to save) and deletes any stale sidecars. Returns the files
	// written (primary first). Throws on a mounted() archive. See spec section 11.
	// save and save_split never write an existing file in place (spec sect. 8, "Saving"): each
	// file is written to a sibling <file>.tmp, flushed and re-read, then renamed over its final
	// name, so a crash or kill leaves each file complete-old or complete-new (per file: a spanned
	// set can end up mixed, which reads detect, never misread). The rename fails, leaving the
	// file untouched, while another process holds it open without FILE_SHARE_DELETE. A failure
	// before the first swap deletes the .tmp files and changes nothing. A failure after a swap
	// keeps the remaining .tmp files (they are the complete new volumes) and the exception message
	// names each final file still waiting for its .tmp; finish_save() (or renaming each over its
	// final name) finishes the new set. save_split does not change part_size_bytes(). Unchanged
	// entries are copied as stored, shared blobs stay shared, and the archive reads from the files
	// it wrote afterwards, exactly as save() describes.
	std::vector<std::filesystem::path> save_split(const std::filesystem::path& path,
	                                              std::uint64_t part_max_bytes,
	                                              std::span<const std::uint8_t> key = {});

	// The smallest part size (cap) save_split, and save() of a spanned archive, accept for the archive
	// as it stands now: the primary must hold the header, the whole trailer (dictionary, meta, paths,
	// index, hash table), room for the largest parts table the save could write, the footer and one
	// aligned data slot. It changes with the entries' paths and metadata, the dictionary and the
	// encryption. Hba.Core's MinPartSizeBytes() computes the same (HBA-0062).
	[[nodiscard]] std::uint64_t min_part_size_bytes() const;

	// The files this archive reads (the primary, then each sidecar in order) and each one's size in
	// bytes. Empty for an archive that was never read from or saved to disk.
	struct volume_info
	{
		std::filesystem::path path;
		std::uint64_t size_bytes = 0;
	};
	[[nodiscard]] std::vector<volume_info> volumes() const;

	// The zstd level the next saves compress at, for every entry they encode (new, replaced or
	// recompressed); copied blobs keep theirs. default_zstd_level unless set. Throws
	// std::invalid_argument outside [zstd_min_level(), zstd_max_level()] (codec.h).
	void set_compression_level(int level);
	[[nodiscard]] int compression_level() const { return m_compression_level; }

	// True when this archive was opened from a spanned set (primary .hba + .hbapN sidecars).
	[[nodiscard]] bool spanned() const { return m_spanned; }

	// The cap save() splits at: 0 = one file. Set from the parts table when the archive is opened
	// or mounted from a spanned set (the cap it was split at), 0 for a single file or a new archive.
	[[nodiscard]] std::uint64_t part_size_bytes() const { return m_part_size_bytes; }

	// Chooses the shape of later save() calls: 0 writes one file (sidecars removed), any other
	// value a spanned set with that cap. The parts table records at most 0xFFFFFFFF. This is the
	// explicit choice a set recording part_size_bytes 0 needs before save() (HBA-0042).
	void set_part_size_bytes(std::uint64_t part_size_bytes)
	{
		m_part_size_bytes = part_size_bytes;
		m_cap_unrecorded = false;
	}

	// True when this archive was read from a spanned set whose parts table records part_size_bytes
	// 0 and no shape has been chosen since (save() refuses until set_part_size_bytes is called).
	[[nodiscard]] bool cap_unrecorded() const { return m_cap_unrecorded; }

	// Marks every entry read from disk to be encoded again by the next save, from its decoded
	// payload: compressed at compression_level() against the current dictionary (when its .compress
	// is set and that shrinks it), encrypted when encryption is on. The explicit recompress of
	// spec sect. 8; dictionary training is followed by it to apply the new dictionary to every
	// entry. Returns the number of entries marked. Throws on a mounted() archive.
	std::size_t recompress_all();

	// --- read-only, file-backed access (for the game client) -----------------------------
	// Opens an archive for LAZY, low-memory reading: reads ONLY the directory/trailer from the
	// file (not the bulk data), so mounting a 450 MB split archive costs kilobytes of RAM.
	// Entry payloads are read + decoded from disk on demand via materialize(); each entry's
	// path and meta are populated but its .raw stays empty. Spanned sets are handled (the
	// sidecar files are located and size-checked, but their bytes are read only on materialize).
	// Entry metadata (path, meta, content_hash, raw_size, stored_size, on_disk_flags) is
	// available without decoding any payload. Throws on a bad magic / a header or index record that
	// fails spec sect. 10 validation ("corrupt archive: ...") / failed trailer hash / a missing or
	// wrong-size sidecar. An encrypted dictionary that does not authenticate under the key throws
	// wrong_key_error ("wrong key for <archive>", HBA-0061); open() and edit() do the same.
	// A mounted archive is read-only: save, save_split, train_dictionary, set_dictionary,
	// set_encryption, recompress_all, add, put, remove, move and set_compress throw std::runtime_error.
	//
	// A mount is a snapshot. It opens each file of the set once (the primary plus one handle per
	// sidecar) and holds them until the last copy of the archive is destroyed; copies share the
	// handles. The files are held with read and delete sharing but not write sharing, so:
	// - a save of the same path, by another process or by this one, still replaces the files (the
	//   toolkit writers' POSIX rename), and this mount keeps reading the files it opened, never
	//   the new ones. Mount again to see the new contents. On a file system without POSIX rename
	//   the save is refused instead, and the files stay as they are;
	// - deleting the files by name succeeds, and the mount keeps reading them;
	// - opening the files for writing in place (a copy over them, an editor) fails with a
	//   sharing violation while they are mounted, and mount() fails if a file is already held
	//   open for writing.
	// A save that swaps the set's files while mount() is opening them is detected (each volume
	// must still be the file its name holds once all are open) and mount() retries for about 0.2 s
	// before failing with an error that says so.
	[[nodiscard]] static archive mount(const std::filesystem::path& path,
	                                   std::span<const std::uint8_t> key = {});

	// Reads and decodes a single entry's payload on demand, from the files a mount() or edit()
	// holds. Returns empty if the path is absent. Throws std::runtime_error ("'<path>' is a whiteout")
	// when the entry is a whiteout, which has no content (HBA-0072). Throws std::runtime_error if the decoded bytes
	// do not match the entry's content_hash (spec sect. 4 read-side check); unverified bytes are
	// never returned. Safe to call from several threads at once on one archive; their reads run in
	// parallel. For an entry whose payload is in memory (every entry of an open()ed archive, which
	// open() already verified, and any entry added or replaced since) it returns a copy of .raw.
	[[nodiscard]] std::vector<std::uint8_t> materialize(std::string_view path) const;

	// Checks the key this archive was opened with (HBA-0054). open(), edit() and mount() check
	// only its length; the key is proven at open only when the archive has an encrypted
	// dictionary, and otherwise a wrong key surfaces at the first payload read. This trial-decrypts
	// the stored blobs of up to 3 of the smallest encrypted entries (by stored_size, ties broken by
	// the entry's current path, byte order), wherever their volume is, and only authenticates them:
	// nothing is decompressed or hashed, so it costs three small reads. Returns when at least one
	// passes; a failure on any other entry stays an entry-level error (wrong key or tampered) for
	// the read that meets it. Throws wrong_key_error only when every probed entry fails the AEAD tag
	// check itself; when none passes and a probe failed for another reason (a bad data range, a
	// short read, a blob shorter than a tag), throws that entry's read error as std::runtime_error
	// ("key check could not read '<path>': ..."). Returns at once when the archive is unencrypted,
	// has no encrypted entries on disk, or has an encrypted dictionary (open already proved the key).
	// Known limit: AES-GCM cannot tell a wrong key from a changed blob, so if all 3 smallest entries
	// are tampered, the right key reads as wrong. Safe to call from several threads, like
	// materialize().
	void verify_key() const;

	// True when opened via mount(): lazy, file-backed and read-only.
	[[nodiscard]] bool mounted() const { return m_mounted; }

	// Turns on per-entry authenticated encryption for subsequent saves. The key is never
	// stored in the archive; it is supplied to save()/open().
	void set_encryption(encryption_algo algo);

	// Replaces the shared zstd dictionary (empty clears it).
	void set_dictionary(std::vector<std::uint8_t> dictionary);

	// Trains a shared zstd dictionary from the current compressible payloads and adopts it.
	// Returns the resulting dictionary size in bytes (0 if the corpus was too small to train).
	// The training reads at most dictionary_sample_budget bytes of samples: every compressible
	// payload when they fit, else whole payloads picked evenly through the archive's entry order, so
	// its memory is bounded however large the archive is (HBA-0047). On an edit()ed archive only the
	// sampled payloads are decoded (and verified), one at a time into the sample buffer. The next
	// save encodes again only the entries that were compressed against the old dictionary; call
	// recompress_all() as well to compress every entry against the new one.
	std::size_t train_dictionary(std::size_t capacity_bytes);
	static constexpr std::uint64_t dictionary_sample_budget = 64ull * 1024 * 1024;

	[[nodiscard]] const std::vector<std::uint8_t>& dictionary() const { return m_dictionary; }

	// Adds a new entry; throws if the path already exists. content_hash is computed here. An entry
	// of type whiteout is refused: add_whiteout makes one.
	void add(entry item);

	// Adds or replaces the entry at item.path. An entry of type whiteout is refused, as by add.
	void put(entry item);

	// Adds a whiteout for path (spec sect. 5, HBA-0072): a deletion marker with no content that a
	// mount_stack (hba/mount_stack.h) reads as "this path is deleted here", hiding the path in every
	// lower layer. One path has one entry, so any entry already at path (a whiteout or not) is
	// replaced. The path must be valid (invalid_path_reason). A save of an archive holding a whiteout
	// records version_minor 1. Reading a whiteout's content (materialize) throws "'<path>' is a
	// whiteout"; open() and verify skip it (there is no blob). Throws on a mounted() archive.
	void add_whiteout(std::string_view path);

	// Removes the entry at exactly path. Returns false if it was not present.
	bool remove(std::string_view path);

	// Renames every entry whose path == old_prefix or begins with old_prefix + '/'
	// (a virtual folder move). Returns the number of entries repathed.
	std::size_t move(std::string_view old_prefix, std::string_view new_prefix);

	// Sets the compress choice of the entry at exactly path (entry.compress) without replacing its
	// content. When it differs from the choice the entry's stored blob was written by, the next save
	// decodes, verifies and encodes that entry again by the new choice, and copies the rest (spec
	// sect. 8, HBA-0046). Returns false if the path is not present. Throws on a mounted() archive.
	bool set_compress(std::string_view path, bool compress);

	[[nodiscard]] const entry* find(std::string_view path) const;
	[[nodiscard]] bool contains(std::string_view path) const { return find(path) != nullptr; }
	[[nodiscard]] std::size_t size() const { return m_entries.size(); }
	[[nodiscard]] bool empty() const { return m_entries.empty(); }

	// Entry pointers in ascending path order (stable for listing / tree building).
	[[nodiscard]] std::vector<const entry*> entries() const;

	[[nodiscard]] encryption_algo encryption() const { return m_encryption; }
	[[nodiscard]] const std::array<std::uint8_t, 16>& uuid() const { return m_uuid; }

private:
	friend finish_save_result finish_save(const std::filesystem::path& path, std::span<const std::uint8_t> key);

	void rebuild_index();

	// One attempt at reading a set's directory; mount_retrying() retries it when a save swaps the
	// set's files meanwhile. sidecar_of(k) names the file that holds sidecar k (1-based): <path>pK
	// normally, the ".tmp" candidates for finish_save(). The result is read-only (mounted()).
	[[nodiscard]] static archive mount_once(const std::filesystem::path& path,
	                                        const std::function<std::filesystem::path(int)>& sidecar_of,
	                                        std::span<const std::uint8_t> key);

	// mount_once with the retry: the shared first step of open(), edit() and mount().
	[[nodiscard]] static archive mount_retrying(const std::filesystem::path& path,
	                                            std::span<const std::uint8_t> key);

	// One physical volume of a (possibly spanned) archive, for logical->file resolution.
	struct volume_ref
	{
		std::shared_ptr<detail::mounted_file> file; // the primary .hba or a .hbapN sidecar, held open
		std::uint64_t logical_start = 0; // where this volume begins in the logical data stream
		std::uint64_t byte_len = 0;      // volume byte length
		std::uint64_t phys_base = 0;     // physical offset of logical_start within `file`
	};

	// Where one entry's payload is (parallel to m_entries): its stored blob in m_volumes with the
	// on-disk facts needed to read, decode or copy it, its decoded bytes in the entry's .raw, or
	// both (an open()ed entry).
	struct lazy_record
	{
		bool on_disk = false;            // the fields below describe a stored blob in m_volumes
		bool has_raw = false;            // the entry's .raw holds its decoded payload
		bool reencode = false;           // recompress_all(): the next save encodes it again
		bool stored_compress = true;     // the entry's .compress when its blob was read or written;
		                                 // a caller change of .compress encodes it again (HBA-0046)
		std::uint64_t data_offset = 0;   // LOGICAL offset into the data stream
		std::uint64_t stored_size = 0;   // on-disk (post-transform) byte length
		std::uint64_t raw_size = 0;      // decoded byte length
		std::uint16_t flags = 0;         // entry_flag_zstd / dict / encrypted
		std::array<std::uint8_t, 12> nonce{}; // aead_nonce_size
		content_digest content_hash{};
		std::string stored_path;         // the path the blob was stored under (its AAD), when the
		                                 // entry has been moved since; empty = the entry's path
	};

	// The record of an entry whose payload is only in memory (added or replaced).
	[[nodiscard]] static lazy_record in_memory_record();

	// Where entry `index`'s stored blob is: the held file and the physical offset in it. Checks
	// that the blob lies inside its volume (spec sect. 10).
	struct stored_location
	{
		detail::mounted_file* file = nullptr;
		std::uint64_t offset = 0;
	};
	[[nodiscard]] stored_location locate(std::size_t index) const;

	// The stored blob of entry `index`, read from the volume that holds it.
	[[nodiscard]] std::vector<std::uint8_t> read_stored(std::size_t index) const;

	// The decoded, verified payload of entry `index`, read from disk (the read-side check). An
	// error names the entry by its path, or with name_as_stored by the path it has on disk (a save's
	// refusal: an entry moved since it was read is still at its old path in the files).
	[[nodiscard]] std::vector<std::uint8_t> decode_stored(std::size_t index, bool name_as_stored = false) const;

	// The path entry `index` has in the files it was read from.
	[[nodiscard]] const std::string& path_on_disk(std::size_t index) const
	{
		return m_records[index].stored_path.empty() ? m_entries[index].path : m_records[index].stored_path;
	}

	// A save's check of the blobs it copies (spec sect. 8, "Unchanged entries"): each of the entries
	// `indices` is read, run through the read pipeline and checked against its content hash, and the
	// decoded bytes are dropped. Returns every entry that failed with its cause; empty = all verify.
	[[nodiscard]] std::vector<std::pair<std::size_t, std::string>> failing_blobs(
		std::span<const std::size_t> indices) const;

	// save_split's body; recorded_cap: called by save() at the cap the set records, so a cap the
	// directory has outgrown is refused with a pointer to split.
	std::vector<std::filesystem::path> save_set(const std::filesystem::path& path, std::uint64_t part_max_bytes,
	                                            std::span<const std::uint8_t> key, bool recorded_cap);

	// The final names whose ".tmp" siblings the standing-".tmp" rule covers: the primary and every
	// sidecar K for which "<name>pK.tmp" stands in the directory (found by a scan, gaps included).
	[[nodiscard]] static std::vector<std::filesystem::path> standing_temp_targets(const std::filesystem::path& path);

	// Spec sect. 8, standing ".tmp" files (HBA-0051): throws, before a save writes anything, when a
	// ".tmp" sibling of one of `targets` exists and the save may not overwrite it. Else returns the
	// standing ".tmp" files, all proven stale, that the save may remove (empty when none stand).
	[[nodiscard]] std::vector<std::filesystem::path> check_standing_temps(
		const std::filesystem::path& path, std::span<const std::filesystem::path> targets) const;

	// After a successful save (HBA-0046): re-reads the directory of the files just written at path
	// and makes this archive read from them, keeping the payloads it holds in memory.
	void adopt_written(const std::filesystem::path& path, std::span<const std::uint8_t> key);

	// The dictionary the stored blobs were compressed against.
	[[nodiscard]] const std::vector<std::uint8_t>& stored_dictionary() const
	{
		return m_dictionary_replaced ? m_stored_dictionary : m_dictionary;
	}

	std::vector<entry> m_entries;
	std::unordered_map<std::string, std::size_t> m_index; // path -> position in m_entries
	std::vector<std::uint8_t> m_dictionary;               // shared zstd dictionary (empty = none)
	encryption_algo m_encryption = encryption_algo::none;
	std::array<std::uint8_t, 16> m_uuid{};
	bool m_spanned = false;                               // opened from a primary + .hbapN set
	std::uint64_t m_part_size_bytes = 0;                  // split cap echoed from a spanned open
	bool m_cap_unrecorded = false;                        // spanned, parts table cap 0 (HBA-0042)
	int m_compression_level = default_zstd_level;         // set_compression_level

	bool m_mounted = false;                               // mount(): read-only
	std::vector<lazy_record> m_records;                   // per-entry payload source, parallel to m_entries

	// Populated only for an archive read from disk (open, edit, mount).
	std::vector<std::uint8_t> m_key;                      // retained to decrypt stored blobs
	std::vector<volume_ref> m_volumes;                    // logical->file volume map
	bool m_dictionary_replaced = false;                   // set_dictionary / train_dictionary ran
	std::vector<std::uint8_t> m_stored_dictionary;        // then: the dictionary read from disk
};

} // namespace hb::hba
