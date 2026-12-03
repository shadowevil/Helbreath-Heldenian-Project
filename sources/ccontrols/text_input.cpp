#include "text_input.h"
#include <algorithm>
#include <string_view>

namespace cc {

text_input::text_input(int id, rect local_bounds, int max_length)
	: control(id, local_bounds)
	, m_max_length(max_length)
{
}

const std::string& text_input::text() const { return m_text; }
std::string& text_input::text() { return m_text; }
int text_input::max_length() const { return m_max_length; }

void text_input::set_character_filter(std::string_view allowed_chars) { m_allowed_chars = std::string(allowed_chars); }

void text_input::set_hidden(bool hidden)
{
	m_hidden = hidden;
	m_refused_length.reset();
}
bool text_input::is_hidden() const { return m_hidden; }

std::string text_input::display_text() const
{
	if (m_hidden)
		return std::string(m_text.size(), '*');
	return m_text;
}

// ===== UTF-8 boundary helpers =====

/// <summary>Moves a byte index inside a UTF-8 code point back to that code point's start.</summary>
static std::size_t code_point_start(std::string_view text, std::size_t pos)
{
	while (pos > 0 && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80)
		--pos;
	return pos;
}

int text_input::prev_char_boundary(int pos) const
{
	if (pos <= 0) return 0;
	return static_cast<int>(code_point_start(m_text, static_cast<std::size_t>(pos - 1)));
}

int text_input::next_char_boundary(int pos) const
{
	int len = static_cast<int>(m_text.size());
	if (pos >= len) return len;
	pos++;
	while (pos < len && (static_cast<unsigned char>(m_text[pos]) & 0xC0) == 0x80)
		pos++;
	return pos;
}

void text_input::mark_activity(uint32_t time_ms)
{
	m_last_activity_time = time_ms > 0 ? time_ms : m_current_time_ms;
}

// ===== Character handling =====

void text_input::handle_char(uint32_t codepoint)
{
	if (codepoint < 32 || codepoint == 127) return;

	if (!m_allowed_chars.empty())
	{
		if (codepoint >= 128 || m_allowed_chars.find(static_cast<char>(codepoint)) == std::string::npos)
			return;
	}

	delete_selection();

	std::string encoded;
	if (codepoint < 0x80)
	{
		encoded += static_cast<char>(codepoint);
	}
	else if (codepoint < 0x800)
	{
		encoded += static_cast<char>(0xC0 | (codepoint >> 6));
		encoded += static_cast<char>(0x80 | (codepoint & 0x3F));
	}
	else if (codepoint < 0x10000)
	{
		encoded += static_cast<char>(0xE0 | (codepoint >> 12));
		encoded += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
		encoded += static_cast<char>(0x80 | (codepoint & 0x3F));
	}
	else
	{
		encoded += static_cast<char>(0xF0 | (codepoint >> 18));
		encoded += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
		encoded += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
		encoded += static_cast<char>(0x80 | (codepoint & 0x3F));
	}

	// A masked box shows one star per byte, so a dropped multi-byte character must not let later ones in
	if (m_refused_length && *m_refused_length == m_text.size())
		return;
	m_refused_length.reset();

	// Check length limit (in bytes, matching legacy behavior)
	if (m_max_length > 0 && static_cast<int>(m_text.size() + encoded.size()) >= m_max_length)
	{
		if (m_hidden && encoded.size() > 1 && !m_text.empty())
			m_refused_length = m_text.size();
		return;
	}

	m_text.insert(m_cursor_pos, encoded);
	m_cursor_pos += static_cast<int>(encoded.size());
	mark_activity();
}

void text_input::handle_backspace()
{
	if (has_selection())
	{
		delete_selection();
		return;
	}

	if (m_cursor_pos <= 0) return;

	int prev = prev_char_boundary(m_cursor_pos);
	m_text.erase(prev, m_cursor_pos - prev);
	m_refused_length.reset();
	m_cursor_pos = prev;
	mark_activity();
}

void text_input::handle_delete()
{
	if (has_selection())
	{
		delete_selection();
		return;
	}

	int len = static_cast<int>(m_text.size());
	if (m_cursor_pos >= len) return;

	int next = next_char_boundary(m_cursor_pos);
	m_text.erase(m_cursor_pos, next - m_cursor_pos);
	m_refused_length.reset();
	mark_activity();
}

// ===== Cursor movement =====

void text_input::move_cursor_left(bool extend_selection)
{
	if (!extend_selection && has_selection())
	{
		m_cursor_pos = selection_start();
		clear_selection();
		mark_activity();
		return;
	}

	if (extend_selection && m_selection_anchor < 0)
		m_selection_anchor = m_cursor_pos;

	m_cursor_pos = prev_char_boundary(m_cursor_pos);

	if (!extend_selection)
		clear_selection();

	mark_activity();
}

void text_input::move_cursor_right(bool extend_selection)
{
	if (!extend_selection && has_selection())
	{
		m_cursor_pos = selection_end();
		clear_selection();
		mark_activity();
		return;
	}

	if (extend_selection && m_selection_anchor < 0)
		m_selection_anchor = m_cursor_pos;

	m_cursor_pos = next_char_boundary(m_cursor_pos);

	if (!extend_selection)
		clear_selection();

	mark_activity();
}

void text_input::move_to_start(bool extend_selection)
{
	if (extend_selection && m_selection_anchor < 0)
		m_selection_anchor = m_cursor_pos;

	m_cursor_pos = 0;

	if (!extend_selection)
		clear_selection();

	mark_activity();
}

void text_input::move_to_end(bool extend_selection)
{
	if (extend_selection && m_selection_anchor < 0)
		m_selection_anchor = m_cursor_pos;

	m_cursor_pos = static_cast<int>(m_text.size());

	if (!extend_selection)
		clear_selection();

	mark_activity();
}

// ===== Selection =====

void text_input::select_all()
{
	m_selection_anchor = 0;
	m_cursor_pos = static_cast<int>(m_text.size());
	mark_activity();
}

bool text_input::has_selection() const
{
	return m_selection_anchor >= 0 && m_selection_anchor != m_cursor_pos;
}

int text_input::selection_start() const
{
	if (m_selection_anchor < 0) return m_cursor_pos;
	return m_cursor_pos < m_selection_anchor ? m_cursor_pos : m_selection_anchor;
}

int text_input::selection_end() const
{
	if (m_selection_anchor < 0) return m_cursor_pos;
	return m_cursor_pos > m_selection_anchor ? m_cursor_pos : m_selection_anchor;
}

std::string text_input::selected_text() const
{
	if (!has_selection()) return {};
	int start = selection_start();
	int end = selection_end();
	return m_text.substr(start, end - start);
}

void text_input::clear_selection()
{
	m_selection_anchor = -1;
}

void text_input::delete_selection()
{
	// An anchor equal to the cursor (select all on an empty field) is no selection, but must not linger:
	// the next typed character would move the cursor off it and turn that character into a selection
	if (!has_selection())
	{
		clear_selection();
		return;
	}

	int start = selection_start();
	int end = selection_end();
	m_text.erase(start, end - start);
	m_refused_length.reset();
	m_cursor_pos = start;
	clear_selection();
	mark_activity();
}

// ===== Clipboard =====

std::string text_input::copy() const
{
	if (m_hidden) return {};
	return selected_text();
}

std::string text_input::cut()
{
	if (m_hidden) return {};
	std::string result = selected_text();
	delete_selection();
	return result;
}

void text_input::paste(const std::string& pasted)
{
	// What the filter refuses to a typed character is left out, before the length is counted
	std::string accepted = pasted;
	if (!m_allowed_chars.empty())
	{
		std::erase_if(accepted, [this](char letter) { return m_allowed_chars.find(letter) == std::string::npos; });
	}

	if (m_max_length > 0)
	{
		// The paste replaces the selection, so its room counts
		const int kept = static_cast<int>(m_text.size()) - (selection_end() - selection_start());
		const int available = (std::max)(0, m_max_length - 1 - kept);
		const auto byte_limit = static_cast<std::size_t>(available);
		if (byte_limit < accepted.size())
			accepted.resize(code_point_start(accepted, byte_limit));
	}

	// Nothing to insert leaves the text and the selection alone
	if (accepted.empty()) return;

	delete_selection();
	m_refused_length.reset();
	m_text.insert(m_cursor_pos, accepted);
	m_cursor_pos += static_cast<int>(accepted.size());
	mark_activity();
}

// ===== Queries for rendering =====

int text_input::cursor_pos() const { return m_cursor_pos; }

bool text_input::is_cursor_visible(uint32_t time_ms) const
{
	// Blink: 500ms on, 500ms off. Reset on activity.
	uint32_t elapsed = time_ms - m_last_activity_time;
	return (elapsed / 500) % 2 == 0;
}

void text_input::update_blink(uint32_t time_ms)
{
	m_current_time_ms = time_ms;
}

// ===== Lifecycle =====

void text_input::on_focus_gained()
{
	m_cursor_pos = static_cast<int>(m_text.size());
	mark_activity();
}

void text_input::on_focus_lost()
{
	clear_selection();
}

} // namespace cc
