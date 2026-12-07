# Coding standards: ownership, errors, modern C++, control flow, class design, wire structs, strings (sect. 5, 6, 8, 9, 10, 11, 12)

*Part of the coding standards; index and quick reference: `.claude/docs/coding-standards.md`. Section numbers are the original ones.*

## 5. Memory Management & Ownership

### Ownership: `std::unique_ptr` only

```cpp
class entity_manager
{
	std::unique_ptr<entity> m_entities[max_entities];

	// Factory method transfers ownership
	std::unique_ptr<entity> create_entity(int type_id);
};
```

### Non-owning access: References preferred, raw pointers when necessary

Use **references** (`&`) when the target is guaranteed to exist:

```cpp
void apply_damage(entity& target, int amount);     // target always valid
void render(const renderer& renderer);              // renderer always valid
```

Use **raw pointers** only for optional/nullable non-owning references or storage in fixed-size arrays:

```cpp
entity* find_entity(int id);                   // May return nullptr
entity* m_client_list[max_clients] = {};       // Non-owning, nullable slots

void process_entity(entity* entity)
{
	if (entity == nullptr) return;
	// ...
}
```

### Rules

- **Never** use `new` / `delete` in new code. Use `std::make_unique`.
- **Never** use `std::shared_ptr` unless there is a proven shared-ownership requirement (there almost never is).
- Raw pointers **never** own memory. If you hold a raw pointer, someone else owns the object.
- Prefer references over pointers in function parameters when null is not a valid input.
- Use `nullptr`, never `NULL` or `0` for null pointers.

## 6. Error Handling

### Critical failures: Exceptions

Use exceptions for conditions that indicate programmer error, corrupted state, or unrecoverable system failures:

```cpp
if (!renderer.initialize())
	throw std::runtime_error("Failed to initialize renderer");

if (map_file.empty())
	throw std::invalid_argument("Map file path cannot be empty");
```

### Recoverable errors: Bool returns

Use `bool` return values for operations that can legitimately fail at runtime:

```cpp
bool load_map(const std::string& path);      // File might not exist
bool send_packet(const packet& packet);      // Network might be down
bool equip_item(int slot_id);                // Item might not be equippable
```

### Prohibited

- **No `goto`** -- ever. Use RAII, early returns, or scope guards for cleanup.
- **No error codes as integers** -- use `bool` or exceptions only.

## 8. Modern C++ Usage

### Use

- `constexpr` over `#define` for constants
- `std::unique_ptr` for ownership
- `static_cast<>` over C-style casts
- Range-based `for` when iterating full containers
- `auto` for iterator types, `make_unique` results, and complex template return types
- `= default` / `= delete` for special member functions
- `override` on all virtual method overrides (no redundant `virtual` keyword)

### Avoid

- `auto` for primitive types or when the type isn't obvious from context
- `std::shared_ptr` (use `std::unique_ptr` + raw non-owning pointers)
- Multiple inheritance (single inheritance + interfaces is fine)
- Exceptions in hot paths (game loop, rendering, per-frame logic)
- Templates for the sake of templates -- use only when they eliminate real duplication

### `override` Convention

```cpp
class sfml_renderer : public renderer
{
	bool initialize(int width, int height) override;  // Correct
	void shutdown() override;                          // Correct
	~sfml_renderer() override = default;               // Correct

	// WRONG: virtual bool initialize(...) override;   // Redundant virtual
};
```

## 9. Control Flow

- Prefer early returns to reduce nesting:

```cpp
// Good
bool process_entity(entity* entity)
{
	if (entity == nullptr) return false;
	if (!entity->is_alive()) return false;

	// Main logic at low nesting level
	entity->update();
	return true;
}

// Bad
bool process_entity(entity* entity)
{
	if (entity != nullptr)
	{
		if (entity->is_alive())
		{
			entity->update();
			return true;
		}
	}
	return false;
}
```

- `switch` statements must have a `default` case (even if just a `break`).
- Avoid deeply nested conditionals. Extract helper methods when nesting exceeds 3 levels.

## 10. Class Design

### Declaration Order

```cpp
class my_system
{
public:
	// Constructors, destructor
	// Public interface methods

protected:
	// Protected interface (for subclasses)

private:
	// Private methods
	// Private data members (always last)
};
```

### Singletons

Use the Meyers singleton pattern:

```cpp
class audio_manager
{
public:
	static audio_manager& get()
	{
		static audio_manager instance;
		return instance;
	}

	audio_manager(const audio_manager&) = delete;
	audio_manager& operator=(const audio_manager&) = delete;

private:
	audio_manager() = default;
};
```

### Virtual Destructors

All base classes with virtual methods **must** have a virtual destructor:

```cpp
class renderer
{
public:
	virtual ~renderer() = default;
	virtual bool initialize() = 0;
};
```

## 11. Wire Protocol / Network Structs

Network-serialized structs (d-081) use **PascalCase struct names** (`PacketNotifyKilled`, `PacketRequestUseItem`) and **`snake_case` fields without `m_`**, which is what every header in `sources/dependencies/shared/packet/` already does. They are packed, use fixed-width types, and carry a size check:

```cpp
HB_PACK_BEGIN
struct HB_PACKED PacketRequestUseItem : packet_base
{
	PacketHeader header;
	uint8_t item_index;
	int16_t target_x;
	int16_t target_y;
	int16_t dest_item_index;   // the item a dye or similar is used on, -1 = none
};
HB_PACK_END
static_assert(sizeof(PacketRequestUseItem) == 13, "PacketRequestUseItem wire size changed");
```

The PascalCase struct name is **only** for packed protocol structures. All other structs follow standard naming.

## 12. Strings (d-089)

- Own text in `std::string`; pass it as `std::string_view` (or `const std::string&` where a NUL-terminated string is needed by an API). Text is not held as `char*` or `char[]` (d-089).
- No `strcpy`, `strncpy`, `strcat`, `sprintf`, `snprintf` / `std::snprintf`, `strtok`, `strlen`, `strcmp` or `memcpy` on text: use `std::string` members, `std::format`, `std::string_view::find`/`substr`, `std::from_chars`/`std::to_chars`.
- No `memset`, `ZeroMemory`, `SecureZeroMemory` or `bzero` on anything, text or not: initialise with `{}` or default member initialisers, reset with `x = {}` or `std::fill`, clear strings with `.clear()`.
- No shared scratch buffers or generic message holders (`m_msg`, `m_temp`, a global `char buf[...]`): build the text where it is used and pass it as a value or view.
- Exception: fixed `char` arrays in packed wire structs (d-081) and on-disk records. Convert at the boundary: `std::string(field, strnlen(field, sizeof(field)))` in, a bounded copy out.

## 13. Platform-specific code (d-194)

- Windows and Linux run the same without compromise (user, 2026-12-07: "It's not baring Windows calls, it just bars making Windows drift from Linux port"). Prefer the C++ standard library; where it cannot do the job equally well on both (the first case is a precise sleep for the 20 ms tick), OS calls are allowed.
- Every OS call lives in one small platform file behind a portable function, with an equivalent implementation for each platform (same behaviour and precision), each compiled only on its platform. Callers never see an `#ifdef` or an OS type.
- Barred: a feature, fix or quality on one platform only. Both builds must compile and behave alike.
