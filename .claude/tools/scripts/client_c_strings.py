"""HH-0337: client raw char text and C string calls to std::string / std::string_view (d-089).

This touches about 60 files with two repeated wire patterns (a fixed char field read with strnlen, a field written with
snprintf "%s"), so a script is appropriate: the patterns are rewritten by exact regexes, everything else by exact
one-match replacements. Off limits: screen_on_game.cpp/.h, screen_select_character.*, login_session.*, login_result.h,
overlay_*.

client_c_strings.py <base> --dry-run | --verify | --apply
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / 'sources'
base, mode = sys.argv[1], sys.argv[2]
assert mode in ('--dry-run', '--verify', '--apply')
OFF = re.compile(r'client/(screen_on_game\.|screen_select_character\.|login_session\.|login_result\.h|overlay_)')
T, BOM, CRLF, ORIG = {}, {}, {}, {}


def load(f):
    if f in T:
        return
    assert not OFF.match(f), f
    raw = (SRC / f).read_bytes()
    head = subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/' + f], capture_output=True).stdout
    if mode != '--verify':
        assert raw.replace(b'\r\n', b'\n') == head.replace(b'\r\n', b'\n'), 'not at base: ' + f
    CRLF[f] = b'\r\n' in raw
    assert not CRLF[f] or raw.count(b'\n') == raw.count(b'\r\n'), 'mixed line endings: ' + f
    text = head.replace(b'\r\n', b'\n').decode('utf-8')
    BOM[f] = text.startswith('﻿')
    ORIG[f] = raw
    T[f] = text


def sub(f, *pairs):
    f = f if '/' in f else 'client/' + f
    load(f)
    for a, b in pairs:
        assert T[f].count(a) == 1, (f, T[f].count(a), a)
        T[f] = T[f].replace(a, b)


def every(f, a, b, n):
    f = f if '/' in f else 'client/' + f
    load(f)
    assert T[f].count(a) == n, (f, T[f].count(a), a)
    T[f] = T[f].replace(a, b)


# The two wire patterns
F = r'((?:\w+(?:->|\.))*\w+)'
for p in sorted((SRC / 'client').glob('*.cpp')):
    f = 'client/' + p.name
    blob = subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/' + f], capture_output=True).stdout
    if OFF.match(f) or not re.search(rb'strnlen|"%s"', blob):
        continue
    load(f)
    s = T[f]
    s = re.sub(r'\.assign\(' + F + r', strnlen\(\1, sizeof\(\1\)\)\);', r' = hb::client::read_fixed_text(\1);', s)
    s = re.sub(r'\(' + F + r', strnlen\(\1, sizeof\(\1\)\)\);', r'(hb::client::read_fixed_text(\1));', s)
    s = re.sub(r'\.assign\(' + F + r', strnlen\(\1, (10|20)\)\);', r' = hb::client::read_fixed_text(\1).substr(0, \2);', s)

    def write(m):
        e = m.group(2)
        e = e[:-len('.c_str()')] if e.endswith('.c_str()') else e
        return 'hb::client::write_fixed_text(%s, %s);' % (m.group(1), e)
    s = re.sub(r'std::snprintf\(((?:req|pkt|hdr|item|m_game)(?:->|\.)[^,;]+?), sizeof\(\1\), "%s",\s+((?!m_search_text|m_maps|entry)[^;]+?)\);', write, s)
    s = re.sub(r'std::snprintf\((m_game->m_entity_state\.m_name)\.data\(\), \1\.size\(\), "%s", ([^;]+?)\);', write, s)
    T[f] = s
    if s.encode() == subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/' + f], capture_output=True).stdout.replace(b'\r\n', b'\n'):
        del T[f]

# Chat
sub('chat_manager.h',
    ('or when text is null.</remarks>\n\tbool send_chat_message(CGame* game, const char* text);', '.</remarks>\n\tbool send_chat_message(CGame* game, std::string_view text);'),
    ('\tconst char* get_whisper_target_name(int index) const;', '\tconst std::string* get_whisper_target_name(int index) const;'))
sub('chat_manager.h', ('while a teleport request is pending .</remarks>', 'while a teleport request is pending.</remarks>'))
sub('chat_manager.cpp',
    ('const char* ChatManager::get_whisper', 'const std::string* ChatManager::get_whisper'),
    ('return m_whisper_targets[index].c_str();', 'return &m_whisper_targets[index];'),
    ('send_chat_message(CGame* game, const char* text)', 'send_chat_message(CGame* game, std::string_view text)'),
    ('\tif (!text) return false;\n', ''),
    ('''	std::size_t text_len = std::strlen(text);
	char message[300]{};
	std::memcpy(message, &req, sizeof(req));
	std::memcpy(message + sizeof(req), text, text_len + 1);
	return hb::client::send_game_packet_raw(game, message, static_cast<uint32_t>(sizeof(req) + text_len + 1));
''', '''	std::string message(reinterpret_cast<const char*>(&req), sizeof(req));
	message.append(text);
	message.push_back('\\0');
	return hb::client::send_game_packet_raw(game, message.data(), static_cast<uint32_t>(message.size()));
'''),
    ('	char msg_type = 0, temp[100]{}, message[204]{}, text1[100]{};\n', '	char msg_type = 0;\n'),
    ('''	std::memset(text1, 0, sizeof(text1));
	std::memset(message, 0, sizeof(message));

''', ''),
    ('''	const char* chat_text = packet_data + sizeof(hb::net::PacketChatRelayHeader);
	const std::size_t chat_length = strnlen(chat_text, msg_size - sizeof(hb::net::PacketChatRelayHeader));
	std::snprintf(temp, sizeof(temp), "%.*s", static_cast<int>(chat_length), chat_text);
''', '''	const std::string_view chat_line = hb::client::read_fixed_text({ packet_data + sizeof(hb::net::PacketChatRelayHeader),
		msg_size - sizeof(hb::net::PacketChatRelayHeader) });
	// The history shows at most this much of the text
	constexpr std::size_t max_history_length = 99;
	std::string temp(chat_line.substr(0, max_history_length));
'''),
    ('	std::snprintf(message, sizeof(message), "%s: %s", name.c_str(), temp);\n', '	std::string message = std::format("{}: {}", name, temp);\n'),
    ('static_cast<int>(strlen(message))', 'static_cast<int>(message.size())'),
    ('''				std::memset(temp, 0, sizeof(temp));
				memcpy(temp, message, location);
				ChatManager::get().add_message(temp, msg_type);
				std::snprintf(temp, sizeof(temp), "%s", message + location);
				std::snprintf(message, sizeof(message), " %s", temp);
''', '''				temp = message.substr(0, location);
				ChatManager::get().add_message(temp, msg_type);
				temp = message.substr(location, max_history_length);
				message = std::format(" {}", temp);
'''),
    ('''				std::memset(temp, 0, sizeof(temp));
				memcpy(temp, message, location + 1);
				ChatManager::get().add_message(temp, msg_type);
				std::snprintf(temp, sizeof(temp), "%s", message + location + 1);
				std::snprintf(message, sizeof(message), " %s", temp);
''', '''				temp = message.substr(0, location + 1);
				ChatManager::get().add_message(temp, msg_type);
				temp = message.substr(location + 1, max_history_length);
				message = std::format(" {}", temp);
'''),
    ('	const std::string_view chat_line(chat_text, chat_length);\n', ''))
every('screen_on_game_hotkeys.cpp', 'const char* name = ChatManager', 'const std::string* name = ChatManager', 2)
every('screen_on_game_hotkeys.cpp', 'std::format("/to {}", name)', 'std::format("/to {}", *name)', 2)
sub('chat_command_manager.h',
    ('#include <string>\n', '#include <string>\n#include <string_view>\n'),
    ('virtual const char* get_name() const = 0;', 'virtual std::string_view get_name() const = 0;'),
    ('Text after the command name; may be nullptr or empty.', 'Text after the command name; may be empty.'),
    ('execute(CGame* game, const char* args) = 0;', 'execute(CGame* game, std::string_view args) = 0;'),
    ('process_command(const char* message);', 'process_command(std::string_view message);'))
every('chat_command_manager.cpp', 'const char* get_name() const override', 'std::string_view get_name() const override', 2)
every('chat_command_manager.cpp', 'execute(CGame* game, const char* args) override', 'execute(CGame* game, std::string_view args) override', 2)
every('chat_command_manager.cpp', 'first_word(args != nullptr ? std::string_view(args) : std::string_view())', 'first_word(args)', 2)
s = T['client/chat_command_manager.cpp']
i = s.index('bool ChatCommandManager::process_command(')
e = s.index('\n}\n', i) + 3
T['client/chat_command_manager.cpp'] = s[:i] + '''bool ChatCommandManager::process_command(std::string_view message)
{
	if (m_game == nullptr || !message.starts_with('/'))
		return false;

	const std::string_view command = message.substr(1);

	for (const auto& cmd : m_commands)
	{
		const std::string_view name = cmd->get_name();

		if (command.starts_with(name))
		{
			std::string_view args = command.substr(name.size());
			if (args.empty() || args.front() == ' ' || args.front() == '\\t')
			{
				args.remove_prefix(std::min(args.find_first_not_of(" \\t"), args.size()));

				return cmd->execute(m_game, args);
			}
		}
	}

	return false;
}
''' + s[e:]

# Items, caches, maps
sub('client_items.h', ('find_item_id_by_name(CGame* game, const char* item_name)', 'find_item_id_by_name(CGame* game, std::string_view item_name)'))
sub('client_items.cpp',
    ('std::snprintf(item->m_name, sizeof(item->m_name), "%s", entry.name);', 'hb::client::write_fixed_text(item->m_name, hb::client::read_fixed_text(entry.name));'),
    ('find_item_id_by_name(CGame* game, const char* item_name)', 'find_item_id_by_name(CGame* game, std::string_view item_name)'),
    ('		if (item_name == nullptr) return 0;\n', '		item_name = item_name.substr(0, hb::shared::limits::ItemNameLen - 1);\n'),
    ('std::strncmp(game->m_item_config_list[i]->m_name, item_name, hb::shared::limits::ItemNameLen - 1) == 0) {',
     'hb::client::read_fixed_text(game->m_item_config_list[i]->m_name).substr(0, hb::shared::limits::ItemNameLen - 1) == item_name) {'))
sub('shop_manager.cpp', ('std::memcpy(item->m_name, config->m_name, sizeof(item->m_name));', 'std::ranges::copy(config->m_name, item->m_name);'))
sub('item_sprite_metadata.h', ('type from_string(const char* str);', 'type from_string(std::string_view str);'), ('#include <string>\n', '#include <string>\n#include <string_view>\n'))
load('client/item_sprite_metadata.cpp')
T['client/item_sprite_metadata.cpp'] = re.sub(r'strcmp\(str, ("\w+")\) == 0', r'str == \1', T['client/item_sprite_metadata.cpp'])
sub('item_sprite_metadata.cpp', ('from_string(const char* str)', 'from_string(std::string_view str)'), ('	if (!str) return equip_type::none;\n', ''),
    ('obj["equip_type"].get<std::string>().c_str()', 'obj["equip_type"].get<std::string>()'))
sub('local_cache_manager.cpp', ('	std::memset(hdr.sha256, 0, sizeof(hdr.sha256));\n', ''), ('if (check != hdr.sha256) {', 'if (check != hb::client::read_fixed_text(hdr.sha256)) {'))
sub('map_data.h', ('open_map_data_file(char * fn);', 'open_map_data_file(const std::string& fn);'))
sub('map_data.cpp', ('open_map_data_file(char* fn)', 'open_map_data_file(const std::string& fn)'),
    ('	char header[260];\n	std::memset(header, 0, sizeof(header));\n', '	char header[260]{};\n'))
sub('map_names.h', ('''	/// <summary>A map the client knows by name: the key the server sends, its display name and its index in the map picture sheet.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	struct hardcoded_map
	{
		const char* key;
		const char* name;
		int8_t index;     // -1 when the map has no picture of its own
	};

''', ''), ('''	/// <summary>Finds a map in the client's hardcoded list.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	/// <returns>The entry, or nullptr when the map is not in the list.</returns>
	const hardcoded_map* find_hardcoded_map(std::string_view map_name);

''', ''))
s = T['client/map_names.cpp'] if 'client/map_names.cpp' in T else None
load('client/map_names.cpp')
m = re.search(r'\n\tconst hardcoded_map\* find_hardcoded_map\(std::string_view map_name\)\n', T['client/map_names.cpp'])
assert m
T['client/map_names.cpp'] = T['client/map_names.cpp'].replace(m.group(), '''
	/// <summary>A map the client knows by name: the key the server sends, its display name and its index in the map picture sheet.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	struct hardcoded_map
	{
		std::string_view key;
		std::string_view name;
		int8_t index;     // -1 when the map has no picture of its own
	};

	/// <summary>Finds a map in the client's hardcoded list.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	/// <returns>The entry, or nullptr when the map is not in the list.</returns>
	static const hardcoded_map* find_hardcoded_map(std::string_view map_name)
''')
sub('map_names.cpp', ('std::string_view(map->name).substr(0, max_name_length)', 'map->name.substr(0, max_name_length)'),
    ('std::string_view(it->second.c_str()).substr', 'std::string_view(it->second).substr'))
sub('aura_renderer.h', ('#pragma once\n', '#pragma once\n\n#include <cstdint>'))
sub('dialog_text_content.cpp', ('#include <format>\n', '#include <cstddef>\n#include <format>\n'))
load('client/event_list_manager.h')
sub('event_list_manager.h', ('#include <cstring>\n#include <cstdio>\n', ''))
every('benchmark.h', 'strcmp(s_slots[i].m_name, name) == 0', 'std::string_view(s_slots[i].m_name) == name', 1)
sub('benchmark.h', ('#include <cstring>\n', '#include <string_view>\n'))
sub('misc.h', ('''	static inline void replace_string(char * str, char cFrom, char to)
	{
		size_t len = strlen(str);
		for (size_t i = 0; i < len; i++)
		{	if (str[i] == cFrom) str[i] = to;
		}
	}

''', ''))
sub('cursor_target.h', ('    const char* get_focused_name();  // Returns pointer to internal name buffer', '    const std::string& get_focused_name();'))
sub('cursor_target.cpp', ('const char* CursorTarget::get_focused_name()', 'const std::string& CursorTarget::get_focused_name()'), ('return s_focusedObject.m_name.c_str();', 'return s_focusedObject.m_name;'))
sub('agent_bridge.cpp', ('std::string(CursorTarget::get_focused_name())', 'CursorTarget::get_focused_name()'))
sub('screen_on_game_draw_objects.cpp', ('strcmp(m_game->m_entity_state.m_name.data(), m_game->m_player->m_player_name.c_str()) != 0',
    'hb::client::read_fixed_text(m_game->m_entity_state.m_name) != m_game->m_player->m_player_name'))
sub('game.cpp', ('std::memset(m_prefix_multiplier, 0, sizeof(m_prefix_multiplier));', 'std::ranges::fill(m_prefix_multiplier, uint8_t{ 0 });'),
    ('std::memset(m_secondary_multiplier, 0, sizeof(m_secondary_multiplier));', 'std::ranges::fill(m_secondary_multiplier, uint8_t{ 0 });'))

# Dialogs
for f in ('dialog_box_bank.cpp', 'dialog_box_exchange.cpp', 'dialog_box_sell_list.cpp'):
    sub(f, ('std::memset(dropDlg->m_target_name, 0, sizeof(dropDlg->m_target_name));', "std::ranges::fill(dropDlg->m_target_name, '\\0');"))
sub('dialog_box_character.cpp', ('std::memset(equip_poi_status, -1, sizeof(equip_poi_status));', 'std::ranges::fill(equip_poi_status, static_cast<char>(-1));'))
sub('dialog_box_command_hall_menu.cpp', ('''		char pointsBuf[64];
		snprintf(pointsBuf, sizeof(pointsBuf), "Summon points : %d", player().m_construction_point);
		put_aligned_string(sX, sX + size_x, sY + 250, pointsBuf, ''', '''		put_aligned_string(sX, sX + size_x, sY + 250, std::format("Summon points : {}", player().m_construction_point), '''))
sub('dialog_box_fishing.h', ('char m_fish_name[32]{};', 'std::string m_fish_name;'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string>\n'))
sub('dialog_box_fishing.cpp', ('if (string) std::snprintf(m_fish_name, sizeof(m_fish_name), "%s", string);', 'if (string) m_fish_name = std::string_view(string).substr(0, 31);'))
sub('fishing_manager.cpp', ('	char name[hb::shared::limits::ItemNameLen]{};\n', ''),
    ('''	static_assert(sizeof(pkt->name) <= sizeof(name), "Packet name field exceeds local buffer");
	memcpy(name, pkt->name, sizeof(pkt->name));
''', '	const std::string name(hb::client::read_fixed_text(pkt->name));\n'),
    ('enable_dialog_box(DialogBoxId::Fishing, 0, 0, price, name);', 'enable_dialog_box(DialogBoxId::Fishing, 0, 0, price, name.c_str());'))
sub('dialog_box_item_drop.h', ('char m_name[32]{};', 'std::string m_name;'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string>\n'))
sub('dialog_box_item_drop.cpp', ("m_name[0] == '\\0'", 'm_name.empty()'))
sub('dialog_box_item_drop_amount.h', ('char m_label[32]{};', 'std::string m_label;'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string>\n'))
every('dialog_box_item_drop_amount.cpp', "m_label[0] == '\\0'", 'm_label.empty()', 2)
sub('dialog_box_item_creator.cpp',
    ('std::memcpy(m_results, pkt->entries, sizeof(m_results));', 'std::ranges::copy(pkt->entries, m_results);'),
    ('std::snprintf(pkt.text, sizeof(pkt.text), "%s", m_search_text.empty() ? "" : m_search_text.c_str());', 'hb::client::write_fixed_text(pkt.text, m_search_text);'),
    ('result += m_results[m_selected_index].name;', 'result += hb::client::read_fixed_text(m_results[m_selected_index].name);'),
    ('std::format("{} ({})", m_results[m_selected_index].name, category', 'std::format("{} ({})", hb::client::read_fixed_text(m_results[m_selected_index].name), category'))
sub('dialog_box_tester_menu.cpp',
    ('const char* label = m_maps[idx].name;', 'std::string_view label = hb::client::read_fixed_text(m_maps[idx].name);'),
    ('find(m_maps[idx].name);', 'find(std::string(label));'),
    ('label = it->second.c_str();', 'label = it->second;'),
    ('std::snprintf(pkt.text, sizeof(pkt.text), "%s", m_maps[clicked].name);', 'hb::client::write_fixed_text(pkt.text, hb::client::read_fixed_text(m_maps[clicked].name));'),
    ('std::memcpy(m_maps, pkt->entries, sizeof(m_maps));', 'std::ranges::copy(pkt->entries, m_maps);'))
sub('dialog_box_magic.cpp', ('	char txt[120];\n', ''),
    ('std::snprintf(txt, sizeof(txt), "%s", m_game->m_magic_cfg_list[c_pivot + i]->m_name.c_str());', 'std::string txt = m_game->m_magic_cfg_list[c_pivot + i]->m_name;'),
    ("CMisc::replace_string(txt, '-', ' ');", "std::ranges::replace(txt, '-', ' ');"))
sub('dialog_box_magic_shop.cpp', ('	char txt[120];\n\n', ''),
    ('std::snprintf(txt, sizeof(txt), "%s", m_game->m_magic_cfg_list[c_pivot + i]->m_name.c_str());', 'std::string txt = m_game->m_magic_cfg_list[c_pivot + i]->m_name;'),
    ("CMisc::replace_string(txt, '-', ' ');", "std::ranges::replace(txt, '-', ' ');"))
sub('dialog_box_skill.cpp', ('	char temp[255];\n', ''),
    ('std::snprintf(temp, sizeof(temp), "%s", m_game->m_skill_cfg_list[i + m_scroll_position]->m_name.c_str());', 'std::string temp = m_game->m_skill_cfg_list[i + m_scroll_position]->m_name;'),
    ("CMisc::replace_string(temp, '-', ' ');", "std::ranges::replace(temp, '-', ' ');"))
sub('dialog_box_manufacture.cpp', ('''			const char* name = build_item_manager::get().get_display_list()[m_progress]->m_name.c_str();
			std::size_t name_len = std::strlen(name);
			if (name_len > sizeof(req.name)) name_len = sizeof(req.name);
			std::memcpy(req.name, name, name_len);
''', '''			// The field has no terminator of its own: a name as long as the field fills it
			const std::string_view name = std::string_view(build_item_manager::get().get_display_list()[m_progress]->m_name).substr(0, sizeof(req.name));
			std::ranges::copy(name, req.name);
'''))
sub('dialog_box_npc_action_query.h', ('		const char* npc_name);', '		std::string_view npc_name);'), ('short sY, const char* text, short mouse_x', 'short sY, std::string_view text, short mouse_x'),
    ('char m_npc_name[32]{};', 'std::string m_npc_name;'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string>\n#include <string_view>\n'))
sub('dialog_box_npc_action_query.cpp', ('	const char* npc_name)', '	std::string_view npc_name)'), ('short sY, const char* text, short mouse_x', 'short sY, std::string_view text, short mouse_x'),
    ('std::snprintf(m_npc_name, sizeof(m_npc_name), "%s", npc_name);', 'm_npc_name = npc_name.substr(0, 31);'))
for f in ('dialog_box_change_stats_majestic.h', 'dialog_box_level_up_setting.h'):
    sub(f, ('int y_offset, const char* label,', 'int y_offset, std::string_view label,'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string_view>\n'))
sub('dialog_box_change_stats_majestic.cpp', ('	const char* label, int current', '	std::string_view label, int current'))
sub('dialog_box_level_up_setting.cpp', ('int y_offset, const char* label,', 'int y_offset, std::string_view label,'))
sub('dialog_box_help.h', ('int item, const char* text,', 'int item, std::string_view text,'), ('#include "dialog_box.h"\n', '#include "dialog_box.h"\n#include <string_view>\n'))
sub('dialog_box_help.cpp', ('int item, const char* text,', 'int item, std::string_view text,'))
sub('dialog_box_party.h', ('char m_leader_name[32]{};', 'std::string m_leader_name;'), ('#include <string>\n', '#include <string>\n#include <string_view>\n'),
    ('add_member_name(const char* name);', 'add_member_name(std::string_view name);'), ('remove_member_name(const char* name);', 'remove_member_name(std::string_view name);'))
sub('dialog_box_party.cpp', ('add_member_name(const char* name)', 'add_member_name(std::string_view name)'), ('remove_member_name(const char* name)', 'remove_member_name(std::string_view name)'),
    ('m_name_list[i].name.assign(name, strnlen(name, hb::shared::limits::CharNameLen));', 'm_name_list[i].name = name.substr(0, hb::shared::limits::CharNameLen);'),
    ('m_name_list[i].name.assign(data, strnlen(data, name_len));', 'm_name_list[i].name = hb::client::read_fixed_text({ data, static_cast<std::size_t>(name_len) });'))
sub('player_controller.cpp', ('std::snprintf(game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_leader_name, sizeof(DialogBox_Party::m_leader_name), "%s", game->m_mc_name.c_str());',
    'game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_leader_name = game->m_mc_name.substr(0, 31);'))
sub('dialog_box_quest.cpp', ('	char temp[21];\n', '	std::string_view temp;\n'),
    ('std::snprintf(temp, sizeof(temp), "%s", hb::client::get_npc_config_name_by_id(m_game, m_game->on_game()->m_quest.target_type));',
     'temp = std::string_view(hb::client::get_npc_config_name_by_id(m_game, m_game->on_game()->m_quest.target_type)).substr(0, 20);'))
every('dialog_box_quest.cpp', 'std::memset(temp, 0, sizeof(temp));', 'temp = {};', 2)
every('dialog_box_quest.cpp', 'std::snprintf(temp, sizeof(temp), "%s", "William");', 'temp = "William";', 2)
sub('dialog_box_shop.cpp',
    ('    char temp[255];\n    int cost,', '    std::string temp;\n    int cost,'),
    ('std::snprintf(temp, sizeof(temp), "%6d", cost);', 'temp = std::format("{:6}", cost);'),
    ('    char temp_buf[255];\n', ''),
    ('    std::snprintf(temp_buf, sizeof(temp_buf), ": %d(%d ~ %d)", shop_manager::get().get_item_list()[item_index]->m_swing_speed, temp,',
     '    const std::string temp_buf = std::format(": {}({} ~ {})", static_cast<int>(shop_manager::get().get_item_list()[item_index]->m_swing_speed), temp,'),
    ('    char temp[16];\n', ''),
    ('    std::snprintf(temp, sizeof(temp), "%04d", m_quantity);', '    const std::string temp = std::format("{:04}", m_quantity);'),
    ("        char digit[2] = { temp[i], '\\0' };\n", '        const std::string_view digit = std::string_view(temp).substr(i, 1);\n'))
every('dialog_box_shop.cpp', '    char temp[255];\n\n', '', 2)
every('dialog_box_shop.cpp', '    std::snprintf(temp, sizeof(temp), ": +%d%%", shop_manager', '    const std::string temp = std::format(": +{}%", shop_manager', 2)
for k in ('M', 'W'):
    sub('dialog_box_shop.cpp', ('((strstr(shop_manager::get().get_item_list()[item_index]->m_name, "(%s)") != 0)' % k,
        '((hb::client::read_fixed_text(shop_manager::get().get_item_list()[item_index]->m_name).find("(%s)") != std::string_view::npos)' % k))

# Network handlers
sub('network_messages_apocalypse.cpp', ('	char killer[21]{};\n', ''), ('	memcpy(killer, pkt->killer_name, sizeof(pkt->killer_name));\n', '	const std::string_view killer = hb::client::read_fixed_text(pkt->killer_name);\n'))
sub('network_messages_crusade.cpp', ('		char txt[hb::shared::limits::MapNameLen + 1]{};\n		memcpy(txt, pkt->map_name, sizeof(pkt->map_name));\n', '		const std::string_view txt = hb::client::read_fixed_text(pkt->map_name);\n'),
    ('		char name[120]{};\n', ''), ('		memcpy(name, pkt->name, sizeof(pkt->name));\n', '		const std::string_view name = hb::client::read_fixed_text(pkt->name);\n'),
    ('strcmp(map_name, "aresden") == 0', 'map_name == "aresden"'), ('strcmp(map_name, "elvine") == 0', 'map_name == "elvine"'),
    ('request_map_status(CGame* game, const char* map_name', 'request_map_status(CGame* game, std::string_view map_name'))
every('network_messages_crusade.cpp', 'strcmp(name, game->m_player->m_player_name.c_str()) == 0', 'name == game->m_player->m_player_name', 2)
every('network_messages_crusade.cpp', 'grand_magic_result(CGame* game, const char* map_name', 'grand_magic_result(CGame* game, std::string_view map_name', 2)
sub('network_message_manager.h', ('request_map_status(CGame* game, const char* map_name', 'request_map_status(CGame* game, std::string_view map_name'))
load('client/network_messages_items.cpp')
every('network_messages_items.cpp', '		memcpy(name, pkt->name, sizeof(pkt->name));\n', '		const std::string_view name = hb::client::read_fixed_text(pkt->name);\n', 3)
T['client/network_messages_items.cpp'] = re.sub(r'\t\tchar name\[hb::shared::limits::ItemNameLen\]\{\};\n\n?', '', T['client/network_messages_items.cpp'])
T['client/network_messages_items.cpp'] = re.sub(r'strcmp\(name, ("\w+")\) == 0', r'name == \1', T['client/network_messages_items.cpp'])
sub('network_messages_items.cpp', ('if (name[0] == 0) txt', 'if (name.empty()) txt'), ('const char* item_name = cfg ? cfg->m_name : "Unknown";', 'const std::string_view item_name = cfg ? hb::client::read_fixed_text(cfg->m_name) : "Unknown";'))
sub('network_messages_map.cpp', ('		char txt[120]{};\n', ''), ('		memcpy(txt, pkt->map_name, sizeof(pkt->map_name));\n', '		const std::string_view txt = hb::client::read_fixed_text(pkt->map_name);\n'),
    ('		char map_filename[32]{};\n\n', ''),
    ('		std::memset(map_filename, 0, sizeof(map_filename));\n		std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", "mapdata/");\n', '		std::string map_filename = "mapdata/";\n'),
    ('std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", "mw/defaultmw");', 'map_filename += "mw/defaultmw";'),
    ('std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", lower_map_name.c_str());', 'map_filename += lower_map_name;'),
    ('std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", ".amd");', 'map_filename += ".amd";'))
sub('network_messages_party.cpp', ('	char txt[hb::shared::limits::CharNameLen + 1]{};\n	std::memcpy(txt, pkt->name, sizeof(pkt->name));\n', '	const std::string_view txt = hb::client::read_fixed_text(pkt->name);\n'),
    ('	std::memset(party_dlg->m_leader_name, 0, sizeof(party_dlg->m_leader_name));\n', ''),
    ('''	const std::size_t name_length = strnlen(pkt->name, msg_size - offsetof(hb::net::PacketNotifyQueryJoinParty, name));
	std::snprintf(party_dlg->m_leader_name, sizeof(party_dlg->m_leader_name), "%.*s", static_cast<int>(name_length), pkt->name);
''', '''	party_dlg->m_leader_name = hb::client::read_fixed_text({ pkt->name, msg_size - offsetof(hb::net::PacketNotifyQueryJoinParty, name) }).substr(0, 31);
'''))
every('network_messages_party.cpp', 'strcmp(txt, game->m_player->m_player_name.c_str()) == 0', 'txt == game->m_player->m_player_name', 2)
every('network_messages_player.cpp', '		char name[12]{};\n', '', 2)
every('network_messages_player.cpp', '		memcpy(name, pkt->name, sizeof(pkt->name));\n', '		const std::string_view name = hb::client::read_fixed_text(pkt->name);\n', 2)
sub('network_messages_quest.cpp', ('	char reward_name[hb::shared::limits::ItemNameLen]{};\n	char target_name[21]{};\n	char temp[21]{};\n\n', ''),
    ('''	std::memset(reward_name, 0, sizeof(reward_name));
	memcpy(reward_name, pkt->reward_name, hb::shared::limits::ItemNameLen - 1);
	memcpy(target_name, pkt->target_name, 20);
''', '	const std::string_view target_name = hb::client::read_fixed_text(pkt->target_name).substr(0, 20);\n'),
    ('			std::snprintf(temp, hb::shared::limits::NpcNameLen, "%s", hb::client::get_npc_config_name_by_id(game, target_type));\n			text = std::format(NPC_TALK_HANDLER16, target_count, temp);',
     '			text = std::format(NPC_TALK_HANDLER16, target_count,\n				std::string_view(hb::client::get_npc_config_name_by_id(game, target_type)).substr(0, hb::shared::limits::NpcNameLen - 1));'))
every('network_messages_quest.cpp', 'memcmp(target_name, "NONE", 4) == 0', 'target_name.starts_with("NONE")', 3)
every('network_messages_skills.cpp', 'char magic_num, name[31]{}', 'char magic_num', 2)
every('network_messages_skills.cpp', '		memcpy(name, pkt->magic_name, 30);\n', '		const std::string_view name = hb::client::read_fixed_text(pkt->magic_name);\n', 2)
sub('network_messages_system.cpp', ('	char world_server_addr[16]{};\n', ''), ('	memcpy(world_server_addr, pkt->log_server_addr, 15);\n', ''),
    ('const std::string text(pkt->text, strnlen(pkt->text, msg_size - offsetof(hb::net::PacketNotifyNoticeMsg, text)));', 'const std::string text(hb::client::read_fixed_text({ pkt->text, msg_size - offsetof(hb::net::PacketNotifyNoticeMsg, text) }));'),
    ('file << std::string_view(pkt->text, strnlen(pkt->text, msg_size - offsetof(hb::net::PacketResponseNoticementText, text)));', 'file << hb::client::read_fixed_text({ pkt->text, msg_size - offsetof(hb::net::PacketResponseNoticementText, text) });'))

sub('teleport_manager.cpp', ('m_list[i].mapname.assign(entries[i].map_name, strnlen(entries[i].map_name, 10));', 'm_list[i].mapname = hb::client::read_fixed_text(entries[i].map_name).substr(0, 10);'))

# Text renderer
R = 'dependencies/shared/render/text_renderer.h'
TC, TH = 'sfml_engine/sfml_text_renderer.cpp', 'sfml_engine/sfml_text_renderer.h'
sub(R, ('measure_run(const char* text,', 'measure_run(std::string_view text,'), ('int dx, int dy, const char* text, const text_run& run,', 'int dx, int dy, std::string_view text, const text_run& run,'),
    ('bake_run(const char* text,', 'bake_run(std::string_view text,'), ('bake_glow(const char* text,', 'bake_glow(std::string_view text,'),
    ('class ITextRenderer\n', '''/// <summary>The text renderer behind text_lib.</summary>
/// <tags>text renderer, NUL contract</tags>
/// <remarks>Every text parameter here, in IRenderer and in IBitmapFont is drawn whole: a NUL in it is not an end (text_lib cuts its
/// text at the first NUL before it calls these, a direct caller passes none).</remarks>
class ITextRenderer
'''))
sub(TH, ('measure_run(const char* text,', 'measure_run(std::string_view text,'), ('int dx, int dy, const char* text, const text_run& run,', 'int dx, int dy, std::string_view text, const text_run& run,'),
    ('bake_run(const char* text,', 'bake_run(std::string_view text,'), ('bake_glow(const char* text,', 'bake_glow(std::string_view text,'))
sub(TC, ('measure_run(const char* text,', 'measure_run(std::string_view text,'), ('int dx, int dy, const char* text, const text_run& run,', 'int dx, int dy, std::string_view text, const text_run& run,'),
    ('bake_run(const char* text,', 'bake_run(std::string_view text,'), ('bake_glow(const char* text,', 'bake_glow(std::string_view text,'),
    ('	if (!text || !font)'.replace('\t', '    '), '    if (!font)'), ('if (!text || !font || !target)', 'if (!font || !target)'),
    ('make_run(*font, text, run).getLocalBounds()', 'make_run(*font, std::string(text), run).getLocalBounds()'),
    ('sf::Text sf_text = make_run(*font, text, run);', 'sf::Text sf_text = make_run(*font, std::string(text), run);'),
    ('sf::String utf8_string(const char* text)', 'sf::String utf8_string(std::string_view text)'),
    ('fromUtf8(text, text + std::strlen(text))', 'fromUtf8(text.data(), text.data() + text.size())'))
every(TC, "if (!text || *text == '\\0' || !font)", 'if (text.empty() || !font)', 2)
every('performance_monitor.cpp', 'const char* text,', 'std::string_view text,', 3)
load('sfml_engine/sfml_input.cpp')
T['sfml_engine/sfml_input.cpp'], n = re.subn(r'std::memset\((m_\w+), 0, sizeof\(\1\)\);', r'std::ranges::fill(\1, false);', T['sfml_engine/sfml_input.cpp'])
assert n == 16, n

# Includes
CALL = re.compile(r'\b(?:mem(?:set|cpp|cmp|move|chr|cpy)|str(?:len|nlen|cmp|ncmp|cpy|ncpy|cat|str|chr|rchr|tok)\w*)\s*\(')


def add(f, inc):
    if inc in T[f]:
        return
    lines = T[f].split('\n')
    quoted = [i for i, l in enumerate(lines) if l.lstrip('﻿').startswith('#include "')]
    angled = [i for i, l in enumerate(lines) if l.startswith('#include <')]
    lines.insert((quoted[0] + 1) if inc.startswith('#include "') else (angled[0] if angled else quoted[-1] + 1), inc)
    T[f] = '\n'.join(lines)


for f in list(T):
    if not f.startswith('client/') and f != 'sfml_engine/sfml_input.cpp' and f != TC:
        continue
    if re.search(r'(read|write)_fixed_text\(', T[f]):
        add(f, '#include "fixed_text.h"')
    old = subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/' + f], capture_output=True).stdout.decode('utf-8')
    if f.endswith('.cpp'):
        if CALL.search(old) and not CALL.search(T[f]):
            T[f] = T[f].replace('#include <cstring>\n', '')
        if re.search(r'std::ranges::(fill|copy|replace)\(|std::min\(args', T[f]) and 'std::ranges::' + 'x' not in T[f]:
            add(f, '#include <algorithm>')
        if 'std::format(' in T[f] and 'std::format(' not in old:
            add(f, '#include <format>')
    if 'std::string_view' in T[f] and 'std::string_view' not in old:
        add(f, '#include <string_view>')

NEW = {'client/fixed_text.h': '''#pragma once

#include <algorithm>
#include <span>
#include <string_view>

namespace hb::client
{
	/// <summary>The text of a fixed char field or of the rest of a message: the characters up to its NUL, or all of it when it has none.</summary>
	/// <tags>packet, fixed field, text, terminator</tags>
	/// <remarks>The view points into the field: copy it to keep it longer.</remarks>
	inline std::string_view read_fixed_text(std::span<const char> field)
	{
		const std::string_view text(field.data(), field.size());
		return text.substr(0, text.find('\\0'));
	}

	/// <summary>Writes text and its NUL into a fixed char field, cut to the field's size less one. The bytes after the NUL keep their value.</summary>
	/// <tags>packet, fixed field, text, terminator, truncation</tags>
	inline void write_fixed_text(std::span<char> field, std::string_view text)
	{
		if (field.empty()) return;
		text = text.substr(0, text.find('\\0')).substr(0, field.size() - 1);
		*std::ranges::copy(text, field.begin()).out = '\\0';
	}
}
'''}
for f in ('Client.vcxproj', 'Client.vcxproj.filters'):
    load('client/' + f)
sub('Client.vcxproj', ('    <ClInclude Include="window_state.h" />\n', '    <ClInclude Include="fixed_text.h" />\n    <ClInclude Include="window_state.h" />\n'))
sub('Client.vcxproj.filters', ('    <ClInclude Include="window_state.h">\n', '    <ClInclude Include="fixed_text.h">\n      <Filter>Core</Filter>\n    </ClInclude>\n    <ClInclude Include="window_state.h">\n'))

OUT = {}
for f, s in T.items():
    b = s.encode('utf-8')
    OUT[f] = b.replace(b'\n', b'\r\n') if CRLF[f] else b
OUT.update({f: s.encode('utf-8') for f, s in NEW.items()})
if mode == '--verify':
    bad = [f for f, b in OUT.items() if (SRC / f).read_bytes() != b]
    print('verify: %d files, %d differ from the script: %s' % (len(OUT), len(bad), bad))
    sys.exit(bool(bad))
CHANGED = [f for f in OUT if f in NEW or OUT[f] != ORIG[f]]
if mode == '--apply':
    for f in CHANGED:
        (SRC / f).write_bytes(OUT[f])
        assert (SRC / f).read_bytes() == OUT[f], f
print('%s: %d files (%d new)' % (mode, len(CHANGED), len(NEW)))
if mode == '--dry-run':
    import difflib
    for f in CHANGED:
        if f in NEW:
            continue
        for l in difflib.unified_diff(ORIG[f].decode('utf-8').replace('\r\n', '\n').split('\n'), T[f].split('\n'), f, f, lineterm='', n=0):
            print(l)
left = [(f, i + 1, l.strip()) for f, s in T.items() if f.endswith(('.cpp', '.h')) for i, l in enumerate(s.split('\n')) if re.search(r'\b(snprintf|strn?len|strn?cmp|strstr|memset|memcmp|strcpy)\s*\(', l)]
print('C calls left in these files:', len(left))
for x in left:
    print('  ', x)
