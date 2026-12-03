"""HH-0356 client half, set 1: the borderline game.cpp functions move to the plan's default homes (Mode 2).

Justification: 21 files (4 new) share one mechanical pattern (a CGame member that becomes a free function of its subsystem, and
every call of it); the script proves completeness and replays on HEAD. change_game_mode and send_game_packet_raw wait
for config_sync.cpp, which another editor holds and which calls both.

Usage: client_d090_borderline.py --dry-run | --verify | --apply (one bak.py guard)
"""
import argparse
import difflib
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import client_d090_c30_c34 as base
from client_d090_c25_c29 import LOGS, REPO, TOK, Tree, free_call, ind
from client_d090_c30_c34 import append, decl, includes, move

NAME = 'client_d090_borderline'
base.METHODS += ['change_game_mode', 'game_link', 'login_link', 'send_game_packet', 'on_game']
HC = free_call('hb::client::')
NET = ['connect_to_game_server', 'on_game_socket_event', 'on_log_socket_event', 'dispatch_link_events', 'check_send_result', 'send_game_packet_impl']
GONE = NET + ['read_settings', 'write_settings', 'update_alt_enter', 'format_comma_number', 'game_recv_msg_handler']
# Includes of game.cpp whose declarations it no longer names
UNNEEDED = ['client_items', 'client_magic', 'client_npc_config', 'client_skills', 'map_names', 'config_sync', 'login_session',
    'dialog_box_sys_menu', 'network_message_manager']


def plan():
    t = Tree()
    t.sites = []

    _, b = move(t, 'std::string', 'format_comma_number', 'uint64_t value')
    doc = '/// <summary>Returns a number with a comma every three digits (DEF_COMMA_GOLD), or plain without it.</summary>\n/// <tags>number, format, comma, gold, experience</tags>'
    t.create('number_format.h', '// number_format.h: Numbers as the text the client shows\n\n#pragma once\n\n#include <cstdint>\n#include <string>\n\nnamespace hb::client\n{\n' + decl(doc, 'std::string format_comma_number(uint64_t value)') + '\n}\n')
    t.create('number_format.cpp', '#include "number_format.h"\n#include "global_def.h"\n\n#include <cstdint>\n#include <format>\n#include <string>\n\nnamespace hb::client\n{\n' + ind(b) + '\n}\n')
    t.project('number_format')
    t.sub('game.h', '\tstd::string format_comma_number(uint64_t value);\n', '')
    t.calls(['format_comma_number'], lambda who, n: 'hb::client::format_comma_number(', 'number_format.h')

    d, b = move(t, 'void', 'update_alt_enter', 'CGame* game')
    t.create('window_state.h', '// window_state.h: The window\'s state as the player switches it\n\n#pragma once\n\nclass CGame;\n\nnamespace hb::client\n{\n' + decl(d, 'void update_alt_enter(CGame* game)') + '\n}\n')
    t.create('window_state.cpp', '#include "window_state.h"\n#include "config_manager.h"\n#include "dialog_box_sys_menu.h"\n#include "display_settings.h"\n#include "game.h"\n#include "game_mode_manager.h"\n#include "input.h"\n#include "screen_on_game.h"\n#include "window.h"\n\nnamespace hb::client\n{\n' + ind(b) + '\n}\n')
    t.project('window_state')
    t.sub('game.h', '\tvoid update_alt_enter();   // Alt+Enter: windowed <-> the saved fullscreen mode, on every screen\n', '')
    t.calls(['update_alt_enter'], HC, 'window_state.h', members=True)

    _, r = move(t, 'void', 'read_settings', 'CGame* game')
    _, w = move(t, 'void', 'write_settings', 'CGame* game')
    f = t.c('config_manager.cpp')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + ind(r) + '\n\n' + ind(w) + '\n}\n'
    t.sub(f, '#include "config_manager.h"\n', '#include "config_manager.h"\n#include "audio_manager.h"\n#include "game.h"\n')
    f = t.c('config_manager.h')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' \
        + decl('/// <summary>Loads settings.json and applies its shortcuts and audio settings to the game.</summary>\n/// <tags>settings, shortcuts, audio, startup</tags>', 'void read_settings(CGame* game)') + '\n\n' \
        + decl('/// <summary>Takes the game\'s shortcuts and audio settings into the settings and saves settings.json.</summary>\n/// <tags>settings, shortcuts, audio, save</tags>', 'void write_settings(CGame* game)') + '\n}\n'
    t.sub(f, '#include <cstdint>\n', '#include <cstdint>\n\nclass CGame;\n')
    t.sub('game.h', '\tvoid read_settings();\n\tvoid write_settings();\n\n', '')
    t.calls(['read_settings', 'write_settings'], HC, 'config_manager.h', members=True)

    docs = {
        'connect_to_game_server': '/// <summary>Opens the game link to the server address and port the login gave.</summary>\n/// <tags>network, connection, game server</tags>',
        'on_game_socket_event': '/// <summary>Dispatches the game link\'s events from the network thread.</summary>\n/// <tags>network, game server, network thread</tags>',
        'on_log_socket_event': '/// <summary>Dispatches the login link\'s events from the network thread.</summary>\n/// <tags>network, login server, network thread</tags>',
        'check_send_result': '/// <summary>Returns whether a send on the game link went out; otherwise closes the link, and loses the connection or, on a critical error, closes the window.</summary>\n/// <tags>network, send, connection lost</tags>',
        'send_game_packet_impl': '/// <summary>Sends a packet on the game link, under a random key when encrypt is set. False when the link is closed or the send failed.</summary>\n/// <tags>network, send, packet</tags>',
    }
    sig = {'connect_to_game_server': ('void', 'CGame* game'), 'on_game_socket_event': ('void', 'CGame* game'), 'on_log_socket_event': ('void', 'CGame* game'),
        'dispatch_link_events': ('void', 'CGame* game, ServerType server'), 'check_send_result': ('bool', 'CGame* game, int result'),
        'send_game_packet_impl': ('bool', 'CGame* game, const hb::net::packet_base& pkt, size_t size, bool encrypt')}
    defs, decls = [], []
    for n in ('dispatch_link_events', 'on_game_socket_event', 'on_log_socket_event', 'check_send_result', 'send_game_packet_impl', 'connect_to_game_server'):
        ret, args = sig[n]
        d, b = move(t, ret, n, args, NET)
        b = b.replace('game_recv_msg_handler(size, data)', 'NetworkMessageHandlers::game_recv_msg_handler(game, size, data)')
        if n == 'dispatch_link_events':   # nothing outside calls it
            defs.append(d + '\nstatic ' + b)
        else:
            defs.append(b)
            decls.append(docs[n] + '\n%s %s(%s);' % (ret, n, args.replace('bool encrypt', 'bool encrypt = true')))
    append(t, 'net_link.cpp', '\n\n'.join(defs) + '\n', '} // namespace hb::client')
    t.sub('net_link.cpp', '#include "common_types.h"\n', '#include "agent_journal.h"\n#include "common_types.h"\n#include "game.h"\n#include "game_timer.h"\n#include "login_session.h"\n#include "network_message_manager.h"\n#include "window.h"\n')
    t.sub('net_link.cpp', '#include <cstring>\n', '#include <cstdlib>\n#include <cstring>\n')
    append(t, 'net_link.h', '\n\n'.join(decls) + '\n', '} // namespace hb::client')
    t.sub('net_link.h', '\nnamespace hb::client\n{\n', '\nclass CGame;\n\nnamespace hb::net { struct packet_base; }\n\nnamespace hb::client\n{\n')
    for l in ('\tvoid connect_to_game_server();\n\n', '\tvoid on_log_socket_event();  // dispatches the login link\'s events from the network thread\n',
            '\tbool send_game_packet_impl(const hb::net::packet_base& pkt, size_t size, bool encrypt = true);\n\n', '\tbool check_send_result(int result);\n',
            '\tvoid on_game_socket_event();  // dispatches the game link\'s events from the network thread\n', '\tvoid dispatch_link_events(ServerType server);\n'):
        t.sub('game.h', l, '')
    t.sub('game.h', 'return send_game_packet_impl(pkt, sizeof(PacketT), encrypt);', 'return hb::client::send_game_packet_impl(this, pkt, sizeof(PacketT), encrypt);')
    t.calls(NET, HC, 'net_link.h', members=True)

    _, b = move(t, 'void', 'game_recv_msg_handler', 'CGame* game, uint32_t msg_size, char* data')
    b = re.sub(r'(?<!:)\bConfigRetryLevel::', 'CGame::ConfigRetryLevel::', b)
    append(t, 'network_message_manager.cpp', ind(b), '}')
    includes(t, 'network_message_manager.cpp', '#include "lan_eng.h"\n', ['"local_cache_manager.h"', '"game_timer.h"', '"config_sync.h"', '"client_skills.h"', '"client_npc_config.h"',
        '"client_magic.h"', '"client_items.h"', '"map_names.h"', '"agent_journal.h"', '"game_screen.h"', '"game_mode_manager.h"'])
    append(t, 'network_message_manager.h', decl('''/// <summary>Handles one message from the game server: offers it to the active screen, then routes the messages every screen shares (configs, login replies, ping, server time).</summary>
/// <tags>network, protocol, dispatch, config, ping</tags>''', 'void game_recv_msg_handler(CGame* game, uint32_t msg_size, char* data)'), '}')
    t.sub('game.h', '\tvoid game_recv_msg_handler(uint32_t msg_size, char * data);\n', '')

    for l in UNNEEDED:
        t.sub('game.cpp', '#include "%s.h"\n' % l, '')
    t.sub('game.cpp', '// Dialog boxes\n', '')
    t.sub('game.cpp', 'namespace sock = hb::shared::net::socket;\n', '')
    g = t.c('game.cpp')
    t.text[g] = re.sub(r'\n{4,}', '\n\n\n', t.text[g])
    return t


def verify(t):
    bad = []
    for p, s in t.text.items():
        if p.endswith(('.cpp', '.h')):
            c = TOK.sub('', s)
            bad += ['[LEFT] %s %s' % (p, m.group()) for m in re.finditer(r'(?:m_game->|(?<!\w)game->|active_game\.|this->|CGame::)(%s)\b' % '|'.join(GONE), c)]
    for p in ('game.cpp', 'game.h'):
        bad += ['[LEFT bare] %s %s' % (p, m.group()) for m in re.finditer(r'(?<![\w:])(%s)\(' % '|'.join(GONE), TOK.sub('', t.text[t.c(p)]))]
    for p in t.disk:
        if p != t.c('game.cpp') and re.findall(r'[\x80-\xff]+', t.disk[p]) != re.findall(r'[\x80-\xff]+', t.text[p]):
            bad.append('[NON-ASCII changed] ' + p)
    if t.text[t.c('config_sync.cpp')] != t.disk[t.c('config_sync.cpp')]:
        bad.append('[OFF LIMITS] config_sync.cpp')
    return bad


def main():
    ap = argparse.ArgumentParser()
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument('--dry-run', action='store_true')
    g.add_argument('--verify', action='store_true')
    g.add_argument('--apply', action='store_true')
    a = ap.parse_args()
    os.makedirs(LOGS, exist_ok=True)
    t = plan()
    files = [p for p in t.text if t.text[p] != t.disk.get(p)]
    bad = verify(t)
    print('\n'.join(bad + ['%d problem(s), %d files (%d new)' % (len(bad), len(files), len(t.new))] + ['%s: %d calls' % x for x in t.sites]))
    if a.dry_run:
        lines = []
        for p in files:
            lines += difflib.unified_diff(t.disk.get(p, '').split('\n'), t.text[p].split('\n'), p, p, lineterm='', n=0)
        open(LOGS + NAME + '_dry_run.log', 'w', encoding='utf-8').write('\n'.join(lines))
    if not a.apply or bad:
        return 1 if bad else 0
    r = subprocess.run([sys.executable, REPO + '/.claude/tools/bak.py', 'guard', '--force'] + [REPO + '/' + p for p in files if p not in t.new], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stdout + r.stderr)
    print(re.search(r'Checkpoint \[\w+\].*', r.stdout).group())
    for p in files:
        open(REPO + '/' + p, 'wb').write((t.text[p].replace('\n', '\r\n') if t.crlf[p] else t.text[p]).encode('latin-1'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
