#pragma once

#include "hba/archive.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// A mount stack (spec sect. 13, HBA-0072): a runtime view over several opened archives, not an
// on-disk structure, and it never writes. MPQ-style patching: a base set, then patches, then a mod.
//
// Layers are ordered bottom (index 0, the base) to top (the last index, highest priority). A path
// resolves in the first layer, from the top down, that has an entry for that exact path (paths
// compare as exact bytes): an ordinary entry serves it; a whiteout hides it, and every layer below;
// no entry in any layer means not found. A whiteout hides only its exact path, never a folder.
//
// Thread safety: find, which_layer, read, list, layers and size are safe to call from several
// threads at once, as long as nothing changes the layer list meanwhile (reads of the layers' entries
// follow archive::materialize, which is safe from several threads). push, insert and remove are NOT
// safe against any other call on the stack: stop the readers first.

namespace hb::hba
{

// What read() throws for a path the stack does not serve: not found in any layer, or hidden by a
// whiteout. A std::runtime_error, so existing handlers still catch it.
class mount_not_found_error : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

class mount_stack
{
public:
	// The handle push and insert return and remove takes. Never reused within one stack.
	using layer_id = std::uint64_t;

	// One layer as layers() reports it.
	struct layer_info
	{
		layer_id id = 0;
		std::string name;      // the layer's identity for reports: the archive path as given
		const archive* source = nullptr;
	};

	enum class find_kind
	{
		not_found,
		served,             // layer serves the path with item
		hidden_by_whiteout, // layer's whiteout (item) hides the path
	};

	// Where a path resolves. layer and item refer into the stack: valid until the layer list changes.
	struct find_result
	{
		find_kind kind = find_kind::not_found;
		const layer_info* layer = nullptr; // the serving layer, or the one whose whiteout hides the path
		const entry* item = nullptr;       // the serving entry, or that whiteout
	};

	// One visible path of the stack, with the layer and entry that serve it.
	struct listing
	{
		std::string path;
		const layer_info* layer = nullptr;
		const entry* item = nullptr;
	};

	mount_stack() = default;
	mount_stack(const mount_stack&) = delete;
	mount_stack& operator=(const mount_stack&) = delete;
	mount_stack(mount_stack&&) noexcept = default;
	mount_stack& operator=(mount_stack&&) noexcept = default;

	// Mounts the archive at path (archive::mount: lazy, read-only, its files held open) as the new top
	// layer, with key when it is encrypted. On an encrypted archive the key is checked first
	// (archive::verify_key): a wrong key throws wrong_key_error, instead of becoming a layer whose
	// every entry fails. name is the layer's identity in reports; empty means path as UTF-8 text.
	layer_id push(const std::filesystem::path& path, std::span<const std::uint8_t> key = {}, std::string name = {});

	// Makes an archive the caller has already opened (open, edit or mount; a copy shares its files)
	// the new top layer, named name.
	layer_id push(archive source, std::string name);

	// As push, at index (0 = the bottom; size() = the top). Throws std::out_of_range past size().
	layer_id insert(std::size_t index, const std::filesystem::path& path, std::span<const std::uint8_t> key = {},
	                std::string name = {});
	layer_id insert(std::size_t index, archive source, std::string name);

	// Removes the layer with this handle, keeping the others in order. False when it is not in the stack.
	bool remove(layer_id id);

	[[nodiscard]] std::size_t size() const { return m_layers.size(); }
	[[nodiscard]] bool empty() const { return m_layers.empty(); }

	// The layers, bottom (index 0) first.
	[[nodiscard]] std::vector<const layer_info*> layers() const;

	// Walks the layers top to bottom and stops at the first with an entry for exactly path.
	[[nodiscard]] find_result find(std::string_view path) const;

	// The layer that serves path, or null when it is hidden by a whiteout or not found.
	[[nodiscard]] const layer_info* which_layer(std::string_view path) const;

	// The decoded bytes of the entry that serves path, with every check of a normal read (key,
	// content hash: archive::materialize). Throws mount_not_found_error when path is not found
	// ("'<path>' not found") or hidden ("'<path>' is hidden by a whiteout in <layer name>").
	[[nodiscard]] std::vector<std::uint8_t> read(std::string_view path) const;

	// Each visible path once, with the layer and entry that serve it, sorted by the bytes of the path
	// (compared as unsigned bytes). A path hidden by a whiteout is not listed, and a whiteout that
	// hides nothing is no path.
	[[nodiscard]] std::vector<listing> list() const;

private:
	struct layer
	{
		archive source;
		layer_info info;
	};

	layer_id insert_layer(std::size_t index, archive source, std::string name);

	// unique_ptr: a layer_info a result points at stays where it is while the vector grows.
	std::vector<std::unique_ptr<layer>> m_layers;
	layer_id m_next_id = 1;
};

} // namespace hb::hba
