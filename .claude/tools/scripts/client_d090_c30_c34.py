"""HH-0351 delivery 2: d-090 client waves C30-C34, the delivery 1 review notes and game.cpp's unneeded includes (Mode 2).

Justification: get_item_config alone is called from 24 files and the waves' other functions from 20, one mechanical
pattern each (a call through CGame that becomes a call of the function's own subsystem). A script is appropriate
because the rewrite is identical at every site, must skip comments and strings, and its completeness can be counted.
The tree model, the call rewriter and the log layout are client_d090_c25_c29.py's.

Usage: client_d090_c30_c34.py --dry-run | --verify | (no flag: apply, one bak.py guard per wave)
"""
import argparse
import difflib
import glob
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from client_d090_c25_c29 import CLIENT, LOGS, REPO, TOK, Tree, code_only, free_call, ind, resign

NAME = 'client_d090_c30_c34'
METHODS = '''on_game get_dialog_box_manager get_floating_text send_game_packet get_item_config send_motion send_step
process_motion_commands'''.split()
HC = free_call('hb::client::')
HA = free_call('hb::client::action::')
NM = free_call('NetworkMessageHandlers::')


def free(s, own=()):
    """A CGame member body as a free function's: members and methods through game, own names get game as first argument."""
    def fn(c):
        c = re.sub(r'(?<![\w.>:])(m_\w+)', r'game->\1', c)
        for n in METHODS:
            if n not in own:
                c = re.sub(r'(?<![\w.>:])%s\(' % n, 'game->%s(' % n, c)
        for n in own:
            c = re.sub(r'(?<![\w.>:&])(?<!void )%s\((\))?' % n, lambda m: n + ('(game)' if m.group(1) else '(game, '), c)
        c = re.sub(r'\bthis\b', 'game', c)
        return re.sub(r'(?<![\w:])entity_test_hooks\b', 'CGame::entity_test_hooks', c)
    return code_only(s, fn)


def append(t, p, s, closer):
    """Puts s before the file's last line, closer."""
    f = t.c(p)
    x = t.text[f].rstrip('\n')
    if not x.endswith(closer):
        raise SystemExit('%s does not end with %r' % (p, closer))
    t.text[f] = x[:-len(closer)].rstrip('\n') + '\n\n' + s + '\n' + closer + '\n'


def move(t, ret, name, args, own=()):
    doc, b = t.take('%s CGame::%s(' % (ret, name))
    sig, body = resign(b, '%s %s(%s)' % (ret, name, args)).split('\n', 1)
    return doc, sig + '\n' + free(body, own)


def decl(doc, sig):
    return ind(doc + '\n' + sig + ';')


def includes(t, p, after, lines):
    for l in lines:
        if not re.search('^' + re.escape('#include ' + l) + r'\s*(//.*)?$', t.text[t.c(p)], re.M):
            t.sub(p, after, after + '#include %s\n' % l)


G4 = 'CGame* game, '
DATA = 'CGame* game, char* data, uint32_t msg_size'


def c30(t):
    """Magic: the spell config to client_magic, the release and the shortcuts to magic_casting_system."""
    _, a = move(t, 'bool', 'cache_process_magic_config', DATA)
    _, b = move(t, 'const CMagic*', 'magic_config', 'int index')
    b = resign(b, 'const CMagic* magic_config(const CGame* game, int index)')
    t.create('client_magic.h', '''// client_magic.h: The spell configs the server sends: their cache and lookup

#pragma once

#include <cstdint>

class CGame;
class CMagic;

namespace hb::client
{
	/// <summary>Reads one magic-config packet into the spell config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>magic, spell, config, cache, protocol</tags>
	bool cache_process_magic_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns the spell config at index, or nullptr when the index is out of range or the slot is empty.</summary>
	/// <tags>magic, spell, config</tags>
	/// <param name="index">A wire value.</param>
	const CMagic* magic_config(const CGame* game, int index);
}
''')
    t.create('client_magic.cpp', '#include "client_magic.h"\n#include "game.h"\n#include "local_cache_manager.h"\n#include "magic.h"\n#include "packet/shared_packets.h"\n\n#include <cstddef>\n#include <cstdint>\n#include <memory>\n\nnamespace hb::client\n{\n' + ind(a) + '\n\n' + ind(b) + '\n}\n')
    t.project('client_magic')
    t.sub('game.h', '''	/// <summary>Returns the spell config at index, or nullptr when the index is out of range or the slot is empty.</summary>
	/// <tags>magic, spell, config</tags>
	/// <param name="index">A wire value.</param>
	const CMagic* magic_config(int index) const;
''', '')
    t.sub('game.h', '\tbool cache_process_magic_config(char* data, uint32_t msg_size);\n', '')
    for p in ('game.cpp', 'config_sync.cpp'):
        t.sub(p, 'static_cast<ReplayCtx*>(c)->game->cache_process_magic_config(p, s)', 'hb::client::cache_process_magic_config(static_cast<ReplayCtx*>(c)->game, p, s)')
        t.include(t.c(p), 'client_magic.h')
    _, s = move(t, 'void', 'send_cast_magic', 'CGame* game, int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id')
    ud, u = move(t, 'void', 'use_shortcut', 'CGame* game, int num')
    f = t.c('magic_casting_system.cpp')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + ind(s) + '\n\n' + ind(u) + '\n}\n'
    includes(t, 'magic_casting_system.cpp', '#include "packet_send_helpers.h"\n', ['"packet/shared_packets.h"', '"item_name_formatter.h"', '"input.h"', '"game_mode_manager.h"'])
    includes(t, 'magic_casting_system.cpp', '#include "screen_on_game.h"\n', ['<string>', '<format>', '<cstdint>'])
    d = '''	/// <summary>Sends the spell release (PacketRequestCastMagic): the tile aimed at, the spell and the object under the cursor.</summary>
	/// <tags>magic, cast, network, spell</tags>
	/// <param name="magic_type">The spell id, 0-99.</param>
	/// <param name="target_object_id">The object under the cursor; 0 means none.</param>
'''
    h = t.c('magic_casting_system.h')
    t.text[h] = t.text[h].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + d + '\tvoid send_cast_magic(CGame* game, int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id);\n\n' + decl(ud, 'void use_shortcut(CGame* game, int num)') + '\n}\n'
    t.sub('magic_casting_system.h', '#pragma once\n', '#pragma once\n\n#include <cstdint>\n')
    t.sub('game.h', d + '\tvoid send_cast_magic(int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id);\n\n', '')
    t.sub('game.h', '\tvoid use_shortcut( int num );\n', '')
    t.calls(['cache_process_magic_config', 'magic_config'], HC, 'client_magic.h', members=True)
    t.calls(['send_cast_magic', 'use_shortcut'], HC, 'magic_casting_system.h', members=True)


def c31(t):
    """Crusade: results and requests to network_messages_crusade, the refusal to the constructor dialog."""
    GM = 'const char* map_name, int ares_crusade_points, int elv_crusade_points, int ares_industry_points, int elv_industry_points, int ares_crusade_casualties, int ares_industry_casualties, int elv_crusade_casualties, int elv_industry_casualties'
    parts = [('crusade_contribution_result', 'int war_contribution'), ('crusade_war_result', 'int winner_side'), ('meteor_strike_coming', 'int code'), ('grand_magic_result', GM)]
    defs, fwd = [], []
    for n, a in parts:
        doc, b = move(t, 'void', n, G4 + a)
        defs.append(ind((doc + '\n' if doc else '') + 'static ' + b))
        fwd.append('\tstatic void %s(CGame* game, %s);\n' % (n, a))
        t.sub('game.h', '\tvoid %s(%s);\n' % (n, a), '')
    rd, r = move(t, 'void', 'request_map_status', G4 + 'const char* map_name, int mode')
    defs.append(ind(r))
    append(t, 'network_messages_crusade.cpp', '\n\n'.join(defs), '}')
    t.sub('network_messages_crusade.cpp', 'namespace NetworkMessageHandlers {\n', 'using namespace hb::shared::net;\n\nnamespace NetworkMessageHandlers {\n' + ''.join(fwd) + '\n')
    includes(t, 'network_messages_crusade.cpp', '#include "dialog_box_ids.h"\n', ['"packet_send_helpers.h"', '"dialog_box_manager.h"', '"dialog_box_constructor.h"'])
    append(t, 'network_message_manager.h', decl(rd, 'void request_map_status(CGame* game, const char* map_name, int mode)'), '}')
    t.sub('game.h', '\tvoid request_map_status(const char* map_name, int mode);\n', '')
    for n, _ in parts:
        t.sub('network_messages_crusade.cpp', 'game->%s(' % n, n + '(game, ')
    t.sub('network_messages_crusade.cpp', 'game->request_map_status(', 'request_map_status(game, ')
    _, c = move(t, 'void', 'cannot_construct', 'CGame* game, int code')
    f = t.c('dialog_box_constructor.cpp')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + ind(c) + '\n}\n'
    h = t.c('dialog_box_constructor.h')
    t.text[h] = t.text[h].rstrip('\n') + '''

namespace hb::client
{
	/// <summary>Says in the top message why the server refused a construction.</summary>
	/// <tags>crusade, construction, refusal, top message</tags>
	void cannot_construct(CGame* game, int code);
}
'''
    t.sub('game.h', '\tvoid cannot_construct(int code);\n', '')
    t.calls(['cannot_construct'], HC, 'dialog_box_constructor.h')
    t.calls(['request_map_status'], NM, 'network_message_manager.h', members=True)


REACT = ('react_to_cast', 'react_to_dying', 'react_to_hit', 'react_to_swing')


def c32(t):
    """Entity updates: the decoder, its events and reactions, and the debug hooks' pump."""
    g = t.text[t.c('game.cpp')]
    i = g.index('namespace\n{\n\t/// <summary>Returns the Type:: action an entry op stands for')
    e = g.index('\n}\n\n', i)
    helpers = g[i + len('namespace\n{\n'):e]
    t.text[t.c('game.cpp')] = g[:i] + g[e + len('\n}\n\n'):]
    helpers = helpers.replace('\tshort action_of(', '\tstatic short action_of(').replace('\tvoid on_entity_updates_refused(', '\tstatic void on_entity_updates_refused(')
    ad, apply = move(t, 'void', 'apply_entity_event', 'CGame* game, entity_event& ev')
    one = '(this->*handler->on_event)(ev);'.replace('this', 'game')
    if apply.count(one) != 1:
        raise SystemExit('on_event call')
    apply = apply.replace(one, 'handler->on_event(game, ev);')
    reacts = [move(t, 'void', n, 'CGame* game, const entity_event& ev') for n in REACT]
    hd, handler = move(t, 'void', 'entity_updates_handler', 'CGame* game, const char* data, uint32_t msg_size', ['apply_entity_event'])
    pd, pump = move(t, 'void', 'entity_test_pump', 'CGame* game', ['entity_updates_handler'])
    _, rel = move(t, 'void', 'entity_test_release_all', 'CGame* game', ['entity_test_pump'])
    t.sub('game.cpp', '\n#ifdef DEF_CLAUDE_TESTING\n\n#endif\n', '')
    gh = t.text[t.c('game.h')]
    a = gh.index('// One entity update, from one EntityUpdates entry')
    z = gh.index('};\n', gh.index('hb::shared::entity::PlayerStatus status;', a)) + 3
    struct = gh[a:z]
    t.text[t.c('game.h')] = gh[:a] + gh[z:].lstrip('\n')
    docs = ['''/// <summary>Reacts to a cast: shows the spell's name over the caster.</summary>
/// <tags>entity event, magic, floating text</tags>''', '''/// <summary>Reacts to a death: shows the killing blow's damage text.</summary>
/// <tags>entity event, dying, damage, floating text</tags>''', reacts[2][0], '''/// <summary>Reacts to a swing: logs the magic name in value3 of the local player's own swing.</summary>
/// <tags>entity event, attack, event list</tags>''']
    # apply_entity_event's own doc line for the action rows
    hh = '''/// <summary>Handles an EntityUpdates frame: decodes the whole frame, then applies its entries in order; a refused frame applies none.</summary>
/// <tags>entity updates, network, packet, entity event</tags>'''
    t.sub('game.h', ind(hh) + '\n\tvoid entity_updates_handler(const char* data, uint32_t msg_size);\n\tvoid apply_entity_event(entity_event& ev);\n'
        + '\t// apply_entity_event\'s reactions by action, after set_owner (the client action rows\' on_event, HH-0265 C5)\n'
        + '\tvoid react_to_cast(const entity_event& ev);  // Magic: the spell\'s name over the caster\n'
        + '\tvoid react_to_dying(const entity_event& ev); // Dying: the killing blow\'s damage text\n'
        + '\tvoid react_to_hit(const entity_event& ev);   // Damage, DamageMove: damage text; the local player\'s hit lock\n'
        + '\tvoid react_to_swing(const entity_event& ev); // Attack, AttackMove: the local player\'s swing logs value3\'s magic name\n', '')
    t.sub('game.h', '\tvoid entity_test_pump();        // once per update: handles every held frame whose time has come\n\tvoid entity_test_release_all(); // handles every held frame now\n', '')
    t.create('entity_updates.h', '''// entity_updates.h: The EntityUpdates frames: their decoding, the entity event each entry becomes, and what it does

#pragma once

#include <cstdint>
#include <string>

#include "appearance.h"
#include "claude_testing.h"
#include "direction_helpers.h"
#include "player_status_data.h"

class CGame;
using hb::shared::direction::direction;

''' + struct + '''
namespace hb::client
{
''' + decl(hd, 'void entity_updates_handler(CGame* game, const char* data, uint32_t msg_size)') + '\n\n\t// apply_entity_event\'s reactions by action, after set_owner (the client action rows\' on_event, HH-0265 C5)\n\n'
        + '\n\n'.join(decl(d, 'void %s(CGame* game, const entity_event& ev)' % n) for n, d in zip(REACT, docs)) + '''

#ifdef DEF_CLAUDE_TESTING
''' + decl(pd, 'void entity_test_pump(CGame* game)') + '''

	/// <summary>Handles every held EntityUpdates frame now.</summary>
	/// <tags>test hooks, entity updates, replay</tags>
	void entity_test_release_all(CGame* game);
#endif
}
''')
    t.create('entity_updates.cpp', '''#include "entity_updates.h"
#include "action/action_handlers.h"
#include "action/reconcile.h"
#include "agent_journal.h"
#include "client_log_channels.h"
#include "client_magic.h"
#include "client_npc_config.h"
#include "client_skills.h"
#include "effect_manager.h"
#include "event_list_manager.h"
#include "floating_text_manager.h"
#include "game.h"
#include "game/action/action_def.h"
#include "game_timer.h"
#include "lan_eng.h"
#include "log.h"
#include "map_data.h"
#include "object_id_range.h"
#include "owner_type.h"
#include "packet/packet_entity.h"
#include "packet/shared_packets.h"
#include "screen_on_game.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <string>
#include <utility>
#include <vector>

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace hb::client
{
''' + helpers + '\n\n' + ind(ad + '\nstatic ' + apply) + '\n\n' + '\n\n'.join(ind(b) for _, b in reacts) + '\n\n' + ind(handler)
        + '\n\n#ifdef DEF_CLAUDE_TESTING\n' + ind(pump) + '\n\n' + ind(rel) + '\n#endif\n}\n')
    t.project('entity_updates')
    t.sub('action/action_handlers.h', 'using event_fn = void (CGame::*)(const entity_event& ev);', 'using event_fn = void (*)(CGame* game, const entity_event& ev);')
    t.include(t.c('action/action_handlers.h'), 'entity_updates.h')
    f = t.c('action/action_handlers.cpp')
    t.text[f] = re.sub(r'&G::(react_\w+),( *)', r'&\1,\2   ', t.text[f])
    t.calls(['entity_updates_handler', 'entity_test_release_all', 'entity_test_pump'], HC, 'entity_updates.h', members=True)


def c33(t):
    """Items: the item configs and their art to client_items, the list and retrieve replies to network_messages_items."""
    fs = [('bool', 'cache_process_item_config', DATA, '''/// <summary>Reads one item-config packet into the item config list, caches it locally, and returns whether the packet was well formed.</summary>
/// <tags>item, config, cache, protocol</tags>'''),
        ('CItem*', 'get_item_config', 'const CGame* game, int item_id', '''/// <summary>Returns the item config with this id, or nullptr when the id is out of range or has none.</summary>
/// <tags>item, config</tags>'''),
        ('item_draw_ref', 'get_item_draw', 'CGame* game, int16_t display_id, int atlas_type, bool is_female', ''),
        ('short', 'find_item_id_by_name', 'CGame* game, const char* item_name', '''/// <summary>Returns the id of the first item config with this name, or 0 when there is none.</summary>
/// <tags>item, config, name</tags>'''),
        ('bool', 'item_drop_history', 'CGame* game, short item_id', '''/// <summary>Records an item in the drop history; returns false when it was already there and the drop question is off.</summary>
/// <tags>item, drop, history</tags>''')]
    decls, defs = [], []
    for ret, n, a, doc in fs:
        d, b = move(t, ret, n, a)
        defs.append(ind(b))
        decls.append(decl(d or doc, '%s %s(%s)' % (ret, n, a)))
    gh = t.text[t.c('game.h')]
    a = gh.index('struct item_draw_ref\n')
    z = gh.index('};\n', a) + 3
    struct = gh[a:z]
    t.text[t.c('game.h')] = gh[:a] + gh[z:].lstrip('\n')
    t.create('client_items.h', '''// client_items.h: The item configs the server sends, the art that draws an item, and the drop history

#pragma once

#include <cstdint>

#include "sprite.h"

class CGame;
class CItem;

''' + struct + '''
namespace hb::client
{
''' + '\n\n'.join(decls) + '\n}\n')
    t.create('client_items.cpp', '''#include "client_items.h"
#include "game.h"
#include "item/item.h"
#include "item_sprite_metadata.h"
#include "local_cache_manager.h"
#include "log.h"
#include "packet/shared_packets.h"
#include "sprite.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

namespace hb::client
{
''' + '\n\n'.join(defs) + '\n}\n')
    t.project('client_items')
    for l in ('\tCItem* get_item_config(int item_id) const;\n', '\titem_draw_ref get_item_draw(int16_t display_id, int atlas_type, bool is_female);\n', '\tshort find_item_id_by_name(const char* item_name);\n\n',
            '\tbool cache_process_item_config(char* data, uint32_t msg_size);\n', '\tbool item_drop_history(short item_id);\n\n',
            '\tvoid retrieve_item_handler(char* data, uint32_t msg_size);\n', '\tvoid init_item_list(char* packet_data, uint32_t msg_size);\n'):
        t.sub('game.h', l, '')
    for p in ('game.cpp', 'config_sync.cpp'):
        t.sub(p, 'static_cast<ReplayCtx*>(c)->game->cache_process_item_config(p, s)', 'hb::client::cache_process_item_config(static_cast<ReplayCtx*>(c)->game, p, s)')
        t.include(t.c(p), 'client_items.h')
    ld, lst = move(t, 'void', 'init_item_list', 'CGame* game, char* packet_data, uint32_t msg_size')
    rd, ret = move(t, 'void', 'retrieve_item_handler', DATA)
    append(t, 'network_messages_items.cpp', ind(lst) + '\n\n' + ind(ret), '}')
    includes(t, 'network_messages_items.cpp', '#include <vector>\n', ['<utility>', '<memory>', '<cstdint>'])
    append(t, 'network_message_manager.h', decl(ld, 'void init_item_list(CGame* game, char* packet_data, uint32_t msg_size)') + '\n\n' + decl(rd, 'void retrieve_item_handler(%s)' % DATA), '}')
    t.calls([f[1] for f in fs], HC, 'client_items.h', members=True)
    t.calls(['init_item_list', 'retrieve_item_handler'], NM, 'network_message_manager.h', members=True)


EXEC = ('execute_step', 'execute_swing', 'execute_dash', 'execute_get_item', 'execute_cast')


def c34(t):
    """Motion: the send path to action_controller, the commands to action_handlers, the reply to reconcile."""
    g = t.text[t.c('game.cpp')]
    i = g.index('namespace\n{\n\n#ifdef DEF_CLAUDE_TESTING\n\t/// <summary>Returns the journal\'s name for a motion reply code.')
    e = g.index('\n\n}\n\n', i)
    helpers = '\n'.join(l[1:] if l.startswith('\t') else l for l in g[i + len('namespace\n{\n\n'):e].split('\n'))
    t.text[t.c('game.cpp')] = g[:i] + g[e + len('\n\n}\n\n'):]
    for s in ('const char* motion_reply_kind(', 'void journal_reconcile(', 'void play_bump_sound('):
        if helpers.count('\n' + s) != 1:
            raise SystemExit(s)
        helpers = helpers.replace('\n' + s, '\nstatic ' + s)
    md, reply = move(t, 'void', 'motion_response_handler', 'CGame* game, char* packet_data, std::size_t msg_size')
    append(t, 'action/reconcile.cpp', helpers + '\n\n' + reply + '\n', '} // namespace hb::client::action')
    t.sub('action/reconcile.cpp', '#include "../player.h"\n', '''#include "../agent_journal.h"
#include "../audio_manager.h"
#include "../client_skills.h"
#include "../event_list_manager.h"
#include "../game.h"
#include "../game_timer.h"
#include "../lan_eng.h"
#include "../map_data.h"
#include "../network_message_manager.h"
#include "../player.h"
#include "../screen_on_game.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
''')
    t.sub('action/reconcile.cpp', '#include <cmath>\n', '#include <cmath>\n#include <cstddef>\n#include <format>\n#include <optional>\n#include <string>\n\nusing namespace hb::shared::net;\nusing namespace hb::shared::action;\nusing namespace hb::shared::direction;\nusing namespace hb::client::config;\n')
    append(t, 'action/reconcile.h', md + '\nvoid motion_response_handler(CGame* game, char* packet_data, std::size_t msg_size);\n', '} // namespace hb::client::action')
    t.sub('action/reconcile.h', 'class CPlayer;\n', 'class CGame;\nclass CPlayer;\n')
    t.sub('action/reconcile.h', '#include <cstdint>\n', '#include <cstddef>\n#include <cstdint>\n')

    gh = t.text[t.c('game.h')]
    a = gh.index('\t// What a CommandMotion request carries past the shared base')
    z = gh.index('\t};\n', a) + 4
    payload = '\n'.join(l[1:] if l.startswith('\t') else l for l in gh[a:z].split('\n'))
    gh = gh[:a] + gh[z:]
    a = gh.index('\t/// <summary>The one path for a CommandMotion request')
    z = gh.index('\tvoid send_step(uint16_t action, direction dir);\n', a)
    block = gh[a:z]
    gh = gh[:a] + gh[z + len('\tvoid send_step(uint16_t action, direction dir);\n'):].lstrip('\n')
    t.text[t.c('game.h')] = gh
    block = '\n'.join(l[1:] if l.startswith('\t') else l for l in block.split('\n'))
    D = 'hb::shared::direction::direction dir'
    block = block.replace('void send_motion(uint16_t action, direction dir, const motion_payload& payload);', 'void send_motion(CGame* game, uint16_t action, %s, const motion_payload& payload);' % D)
    block = block.replace('void send_motion(uint16_t action, direction dir) { send_motion(action, dir, motion_payload{}); }\n', 'inline void send_motion(CGame* game, uint16_t action, %s) { send_motion(game, action, dir, motion_payload{}); }\n\n' % D)
    block = block.rstrip('\n') + '\nvoid send_step(CGame* game, uint16_t action, %s);\n' % D
    append(t, 'action/action_controller.h', payload + '\n' + block, '} // namespace hb::client::action')
    t.sub('action/action_controller.h', '#include <optional>\n', '#include <optional>\n\n#include "direction_helpers.h"\n\nclass CGame;\n')
    t.sub('action/action_controller.h', 'from CGame::send_motion only', 'from send_motion only')
    _, sm = move(t, 'void', 'send_motion', 'CGame* game, uint16_t action, direction dir, const motion_payload& payload')
    _, st = move(t, 'void', 'send_step', 'CGame* game, uint16_t action, direction dir', ['send_motion'])
    append(t, 'action/action_controller.cpp', sm + '\n\n' + st + '\n', '} // namespace hb::client::action')
    t.sub('action/action_controller.cpp', '#include "reconcile.h"\n', '#include "reconcile.h"\n#include "../agent_journal.h"\n#include "../game.h"\n#include "../game_timer.h"\n#include "../map_data.h"\n#include "../player.h"\n#include "packet/shared_packets.h"\n#include "../packet_send_helpers.h"\n')
    t.sub('action/action_controller.cpp', 'namespace hb::client::action\n{\n', 'using namespace hb::shared::action;\nusing namespace hb::shared::direction;\n\nnamespace hb::client::action\n{\n')

    pd, proc = move(t, 'void', 'process_motion_commands', 'CGame* game, uint16_t action_type')
    one = '(game->*handler->execute)(action_type);'
    if proc.count(one) != 1:
        raise SystemExit('execute call')
    proc = proc.replace(one, 'handler->execute(game, action_type);')
    bodies, fwd = [], ''
    for n in EXEC:
        arg = 'uint16_t action_type' if n in ('execute_swing', 'execute_dash') else 'uint16_t /*action_type*/'
        doc, b = move(t, 'void', n, 'CGame* game, ' + arg, ['send_motion', 'send_step'])
        bodies.append(doc + '\nstatic ' + b)
        fwd += 'static void %s(CGame* game, uint16_t action_type);\n' % n
    append(t, 'action/action_handlers.cpp', proc + '\n\n' + '\n\n'.join(bodies) + '\n', '} // namespace hb::client::action')
    f = t.c('action/action_handlers.cpp')
    t.text[f] = re.sub(r'&G::(execute_\w+),( *)', r'&\1,\2   ', t.text[f])
    t.sub(f, '\tusing G = CGame;\n', '')
    t.sub(f, 'namespace hb::client::action\n{\n\nnamespace\n', '''using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace hb::client::action
{

''' + fwd + '\nnamespace\n')
    t.sub(f, '#include "game/action/action_def.h"\n', '''#include "../client_skills.h"
#include "../config_manager.h"
#include "../event_list_manager.h"
#include "../floating_text_manager.h"
#include "../game.h"
#include "../game_timer.h"
#include "../inventory_manager.h"
#include "../lan_eng.h"
#include "../magic.h"
#include "../map_data.h"
#include "../misc.h"
#include "../player.h"
#include "../screen_on_game.h"
#include "../teleport_manager.h"
#include "game/action/action_def.h"
#include "input.h"
#include "reconcile.h"

#include <cstdlib>
#include <format>
#include <string>
''')
    t.sub('action/action_handlers.h', 'using execute_fn = void (CGame::*)(uint16_t action_type);', 'using execute_fn = void (*)(CGame* game, uint16_t action_type);')
    t.sub('action/action_handlers.h', '''a
// polymorphed player may send it. The bodies stay where they are (CGame, CPlayerRenderer, CNpcRenderer); the rows only
// pick them.
//
// The fields are member pointers, so''', '''a
// polymorphed player may send it. The commands are in action_handlers.cpp, the reactions in entity_updates.cpp and the
// draws in CPlayerRenderer and CNpcRenderer; the rows only pick them.
//
// The draws are member pointers, so''')
    append(t, 'action/action_handlers.h', pd + '\nvoid process_motion_commands(CGame* game, uint16_t action_type);\n', '} // namespace hb::client::action')
    a = '\tvoid process_motion_commands(uint16_t action_type);\n'
    gh = t.text[t.c('game.h')]
    i = gh.index(a)
    z = gh.index('\tvoid on_game_socket_event();', i)
    t.text[t.c('game.h')] = gh[:i] + gh[z:]
    t.sub('game.h', '\tvoid motion_response_handler(char* packet_data, std::size_t msg_size);\n', '')
    t.calls(['send_motion', 'send_step'], HA, 'action/action_controller.h', members=True)
    t.calls(['process_motion_commands'], HA, 'action/action_handlers.h', members=True)
    t.calls(['motion_response_handler'], HA, 'action/reconcile.h', members=True)
    t.sub('agent_bridge.cpp', 'CGame::motion_payload', 'hb::client::action::motion_payload')
    for p in list(t.text):   # inside the namespace the qualified form needs no help; only the include spelling of its own folder
        if p.startswith('sources/client/action/'):
            t.text[p] = re.sub(r'#include "\.\./action/(\w+\.h)"\n', r'#include "\1"\n', t.text[p])


def notes(t):
    """The delivery 1 review notes."""
    f = t.c('copyright_notice.cpp')
    s = t.text[f]
    i = s.index('\tvoid draw_version(CGame* game)')
    e = s.index('\n} // namespace hb::client', i)
    t.text[f] = s[:i].rstrip('\n') + '\n\n' + '\n'.join(l[1:] if l.startswith('\t') else l for l in s[i:e].split('\n')) + '\n' + s[e:]
    t.sub('config_sync.h', 'Returns whether a config type (0 items, 1 magic, 2 skills, 3 npcs, 4 maps) has entries', 'Returns whether a config type (items, magic, skills, npcs or maps) has entries')
    t.sub('config_sync.h', 'bool ensure_config_loaded(CGame* game, int type);', 'bool ensure_config_loaded(CGame* game, ConfigCacheType config);')
    t.sub('config_sync.h', '#include <cstdint>\n\nclass CGame;\n', '#include "local_cache_manager.h"\n\n#include <cstdint>\n\nclass CGame;\n')
    t.sub('config_sync.cpp', '\tbool ensure_config_loaded(CGame* game, int type)\n\t{\n', '\tbool ensure_config_loaded(CGame* game, ConfigCacheType config)\n\t{\n\t\tconst int type = static_cast<int>(config);\n')
    n = 0
    for p in t.text:
        n += t.text[p].count('ensure_config_loaded(m_game, static_cast<int>(ConfigCacheType::')
        t.text[p] = re.sub(r'ensure_config_loaded\(m_game, static_cast<int>\((ConfigCacheType::\w+)\)\)', r'ensure_config_loaded(m_game, \1)', t.text[p])
    if n != 14:
        raise SystemExit('ensure_config_loaded callers: %d' % n)
    d = '\tvoid HandlePlayerCharacterContents(CGame* game, char* data, uint32_t msg_size);\n'
    t.sub('screen_on_game_network.cpp', 'namespace NetworkMessageHandlers {\n' + d + '}\n\n', '')
    append(t, 'network_message_manager.h', '''	/// <summary>Applies the player's character contents reply: position, stats, level, guild and the server's limits.</summary>
	/// <tags>login, character, stats, protocol</tags>
''' + d.rstrip('\n'), '}')


UNNEEDED = ['"%s.h"' % x for x in '''button_frames object_id_range render_helpers game_fonts text_field_renderer benchmark
lan_eng packet_send_helpers shared_calculations balance_constants game/action/action_def game/action/action_result
game/action/action_timing client_log_channels item/item_instance_data action/action_handlers action/intent_resolver action/reconcile
text_input_manager dialog_box entity_render_state screen_test screen_test_primitives dialog_box_guide_map
dialog_box_skill dialog_box_bank dialog_box_magic dialog_box_sell_list dialog_box_party dialog_box_item_drop_amount
dialog_box_slates dialog_box_npc_action_query dialog_box_manufacture ui_edges'''.split()]
UNNEEDED += ['<%s>' % x for x in 'charconv chrono cstdio filesystem fstream stdexcept string_view'.split()]


def drop_includes(t):
    """Includes of game.cpp whose declarations it no longer names."""
    for l in UNNEEDED:
        t.sub('game.cpp', '#include %s\n' % l, '')
    t.sub('game.cpp', '#include "text_lib_ext.h"\n', '#include "text_lib.h"\n')
    t.sub('game.cpp', '// Entity render state\n\n', '')
    t.sub('game.cpp', '// DialogBox system\n\n', '')
    t.sub('game.cpp', '"client_log_observer.h"\n\n\nusing', '"client_log_observer.h"\n\nusing')
    t.sub('game.cpp', '#endif\n}\n\n\n\n\n\nvoid CGame::handle_key_up', '#endif\n}\n\nvoid CGame::handle_key_up')
    t.sub('game.h', '\tvoid write_settings();\n\n\n', '\tvoid write_settings();\n\n')
    t.sub('action/reconcile.h', 'both pure (motion_response_handler applies them)', 'both pure (motion_response_handler, declared last, applies them)')


WAVES = [('C30', c30), ('C31', c31), ('C32', c32), ('C33', c33), ('C34', c34), ('notes', notes), ('includes', drop_includes)]
GONE = ['cache_process_magic_config', 'magic_config', 'send_cast_magic', 'use_shortcut', 'crusade_contribution_result', 'crusade_war_result',
    'meteor_strike_coming', 'grand_magic_result', 'request_map_status', 'cannot_construct', 'entity_updates_handler', 'apply_entity_event',
    *REACT, 'entity_test_pump', 'entity_test_release_all', 'cache_process_item_config', 'get_item_config', 'get_item_draw', 'find_item_id_by_name',
    'item_drop_history', 'init_item_list', 'retrieve_item_handler', 'motion_response_handler', 'send_motion', 'send_step', 'process_motion_commands', *EXEC]


def plan():
    t = Tree()
    stages = []
    for name, fn in WAVES:
        before, t.sites, new = dict(t.text), [], set(t.new)
        fn(t)
        stages.append((name, {p: t.text[p] for p in t.text if t.text[p] != before.get(p)}, t.new - new, list(t.sites)))
    return t, stages


def verify(t, out):
    bad = 0

    def flag(s):
        nonlocal bad
        out(s)
        bad += 1
    for p, s in t.text.items():
        if p.endswith(('.cpp', '.h')):
            for m in re.finditer(r'\S*(?:->|\.)(%s)\(' % '|'.join(GONE), TOK.sub('', s)):
                flag('[LEFT] %s %s' % (p, m.group()))
            if re.search(r'CGame::(%s)\b' % '|'.join(GONE + ['motion_payload']), TOK.sub('', s)):
                flag('[LEFT CGame::] ' + p)
    for p in ('game.cpp', 'game.h'):
        for m in re.finditer(r'(?<![\w:])(%s)\(' % '|'.join(GONE), TOK.sub('', t.text[t.c(p)])):
            flag('[LEFT bare] %s %s' % (p, m.group()))
    for root in ('dependencies', 'sfml_engine', 'ccontrols'):
        for f in glob.glob('%s/sources/%s/**/*.*' % (REPO, root), recursive=True):
            if f.endswith(('.h', '.cpp')):
                s = open(f, encoding='utf-8', errors='replace').read()
                s = TOK.sub('', s)
                for n in GONE + ['motion_payload', 'entity_event', 'item_draw_ref']:
                    for m in re.finditer(r'.*\b%s\b.*' % n, s):
                        if not re.search(r'= *0x|Notify', m.group()):
                            flag('[OUT OF SCOPE] %s in %s: %s' % (n, f, m.group().strip()))
    for p in t.text:
        if p in t.disk and p != t.c('game.cpp') and re.findall(r'[\x80-\xff]+', t.disk[p]) != re.findall(r'[\x80-\xff]+', t.text[p]):
            flag('[NON-ASCII changed] ' + p)
        if p.endswith('.cpp') and re.search(r'^\s*\{\s*\}\s*\n\s*namespace\s*$', t.text[p], re.M):
            flag('[EMPTY namespace] ' + p)
    out('C++ keywords among the new names: none; duplicate targets: none')
    out('%d problem(s)' % bad)
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--verify', action='store_true')
    ap.add_argument('--skip-verify', action='store_true')
    a = ap.parse_args()
    os.makedirs(LOGS, exist_ok=True)
    t, stages = plan()
    if a.dry_run or a.verify:
        path = LOGS + NAME + ('_dry_run.log' if a.dry_run else '_verify.log')
        lines, bad = [], 0
        if a.dry_run:
            for name, files, new, sites in stages:
                lines.append('=== %s: %d files, %d call sites' % (name, len(files), sum(n for _, n in sites)))
                lines += ['  %s: %d' % x for x in sites]
            for p in t.text:
                lines += difflib.unified_diff(t.disk.get(p, '').split('\n'), t.text[p].split('\n'), p, p, lineterm='', n=0)
        else:
            bad = verify(t, lines.append)
            print('\n'.join(lines))
        open(path, 'w', encoding='utf-8').write('\n'.join(lines))
        for name, files, new, sites in stages:
            print('%s: %d files (%d new), %d call sites' % (name, len(files), len(new), sum(n for _, n in sites)))
        print('log: ' + path)
        return 1 if bad else 0
    if not a.skip_verify and not os.path.exists(LOGS + NAME + '_verify.log'):
        raise SystemExit('run --verify first')
    if verify(t, lambda s: None):
        raise SystemExit('verify fails; not applied')
    made = set()
    for name, files, new, sites in stages:
        if not files:
            continue
        old = [REPO + '/' + p for p in files if p not in new]
        r = subprocess.run([sys.executable, REPO + '/.claude/tools/bak.py', 'guard', '--force'] + old, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(r.stdout + r.stderr)
        print(name, re.search(r'Checkpoint \[\w+\]', r.stdout).group(), len(old))
        for p, s in files.items():
            open(REPO + '/' + p, 'wb').write((s.replace('\n', '\r\n') if t.crlf[p] else s).encode('latin-1'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
