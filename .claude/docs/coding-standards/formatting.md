# Coding standards: formatting, braces, headers, comments (sect. 1, 2, 4, 7)

*Part of the coding standards; index and quick reference: `.claude/docs/coding-standards.md`. Section numbers are the original ones.*

## 1. Indentation & Whitespace

- **Tabs** for indentation (single `\t` character).
- No trailing whitespace.
- Blank line between method definitions.
- Blank line between logical sections within a method.
- Space after keywords: `if (`, `for (`, `while (`, `switch (`, `return `.
- Space around binary operators: `a + b`, `x == y`, `i < count`.
- No space after unary operators: `!flag`, `++i`, `*ptr`.
- No space inside parentheses: `foo(a, b)` not `foo( a, b )`.

## 2. Braces

**Allman style** for all bodies — classes, functions, namespaces, control flow:

```cpp
class weather_manager
{
	void set_weather(bool start, char effect_type);
};

void weather_manager::set_weather(bool start, char effect_type)
{
	if (start)
	{
		m_is_active = true;
		m_effect_type = effect_type;
	}
	else
	{
		m_is_active = false;
	}
}

namespace hb::client::combat
{

void resolve_attack()
{
	// ...
}

} // namespace hb::client::combat
```

Single-statement bodies **may** omit braces only if both the condition and body fit on one line:

```cpp
if (ptr == nullptr) return false;
```

Multi-line conditions or bodies always use braces.

## 4. Header Files

- **`#pragma once`** -- universal, no exceptions.
- **No `using namespace` in headers** -- ever. This pollutes all includers.
- **Include order** (separated by blank lines):
  1. Own header (`#include "my_class.h"`)
  2. Project headers (`#include "player.h"`)
  3. Shared/dependency headers (`#include "net_messages.h"`, `#include "item/item_enums.h"`)
  4. Standard library (`#include <vector>`)
  5. Platform headers (`#include <windows.h>`)

```cpp
#pragma once

#include "combat_system.h"

#include "player.h"
#include "weapon_config.h"

#include "item/item_enums.h"

#include <cstdint>
#include <memory>
#include <vector>
```

## 7. Comments

- Use `//` exclusively. No `/* */` block comments.
- **Comments live at the top of the function** (d-080): what a function does and why goes in its `///` doc comment (`<summary>`, `<remarks>`), so every comment means something and is found by `<tags>`. A comment inside a function or class body stays only when it is genuinely needed at that line: a non-obvious why, a trap, an original-game or protocol constraint. Comments that restate the code are removed.
- Comment the **why**, not the **what**. The code explains what it does.
- Section dividers for logical groupings within large files:

```cpp
//=============================================================================
// Combat Resolution
//=============================================================================

//-----------------------------------------------------------------------------
// Private helpers
//-----------------------------------------------------------------------------
```

- Do not add comments to self-explanatory code.
- Do not add doc comments or comment headers to methods unless the behavior is non-obvious.
- **When a function needs a description, use a Microsoft XML doc comment** (d-080), short and searchable:

```cpp
/// <summary>Returns the hero set the character wears: 0 none, 1 warrior, 2 mage.</summary>
int has_hero_set(short appr3, short appr4, char owner_type);
```

  Add `<param>` or `<returns>` only when they say something the summary does not.

### XML doc tags (d-080)

| Tag | Use it for | When |
|---|---|---|
| `<summary>` | One or two sentences: what it does and returns | Always, if the function gets a doc comment at all |
| `<param name="x">` | A parameter's meaning, units or allowed range | Only when the name and type do not say it |
| `<returns>` | The meaning of the return value (codes, ownership, sentinel values) | Only when the summary does not cover it |
| `<remarks>` | The why: an original 2.20 rule, a protocol constraint, a ticket or decision id | When there is a non-obvious reason |
| `<exception cref="T">` | An exception the function throws | Whenever it throws on purpose |
| `<see cref="name"/>` | A link to a related function or type | When the reader needs to look there |
| `<tags>` | Search keywords: lowercase, comma-separated (`combat, knockback, motion`) | On any function someone would look for by topic rather than by name; always on the line right after `<summary>` |

```cpp
/// <summary>Adds as much of the requested gold as the weight limit allows.</summary>
/// <tags>tester, gold, weight, inventory</tags>
/// <param name="amount">Requested gold; clamped to what fits.</param>
/// <returns>The gold actually added; 0 when nothing fits.</returns>
/// <remarks>Tester menu only (d-073).</remarks>
```

No other tags, no empty tags, and no tag that repeats the summary.

Hook C1 (`.claude/hooks/hook-rules/c1-comment-style.md`, log-only) flags new banners, `//////` bars, author or date tags and tombstones written into first-party C++; it cannot judge whether a description is needed.

`<tags>` is our own tag (C++ tools ignore unknown XML doc tags). Use the game's own words (`knockback`, `exchange`, `crusade`), the feature or system name, and the ticket's subject where it helps. Find the tops of every function on a topic with the Grep tool, pattern `<tags>.*\bknockback\b`, or `python .claude/tools/grep.py "<tags>.*knockback"`.
- **No banner blocks** (`/*****...*****/`, `**  name  **` boxes, `//////` bars), **no author or date tags**, and **no tombstones** (`// draw_angel REMOVED - moved to Screen_OnGame`). Git keeps the history (d-080).
