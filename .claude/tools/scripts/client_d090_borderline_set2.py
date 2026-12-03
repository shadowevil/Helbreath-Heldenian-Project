"""HH-0356 client half, set 2, and HH-0346's game_recv_msg_handler split (Mode 2).

Justification: change_game_mode is called from 21 files with one mechanical pattern (a CGame member that becomes a free
function of its subsystem); the split cuts the cases by their text, so the script can prove it on replay. Two waves, one
guard each: moves (change_game_mode, send_game_packet_raw), then split (game_recv_msg_handler only dispatches).

Usage: client_d090_borderline_set2.py --dry-run | --verify | --apply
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

NAME = 'client_d090_borderline_set2'
base.METHODS += ['game_link', 'login_link', 'request_quit']
HC = free_call('hb::client::')
GONE = ['change_game_mode', 'send_game_packet_raw']
SCREENS = ['screen_main_menu', 'screen_login', 'screen_select_character', 'screen_create_new_character', 'screen_create_account', 'screen_quit', 'screen_loading']
OVERLAYS = ['overlay_connecting', 'overlay_waiting_response', 'overlay_query_delete_character', 'overlay_log_res_msg', 'overlay_change_password',
    'overlay_version_not_match', 'overlay_connection_lost', 'overlay_wait_init_data']


def moves(t):
    d, b = move(t, 'void', 'change_game_mode', 'CGame* game, GameMode mode')
    f = t.c('game_mode_manager.cpp')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + ind(b) + '\n}\n'
    t.sub(f, '#include "game_screen.h"\n', '#include "game_screen.h"\n' + ''.join('#include "%s.h"\n' % x for x in SCREENS + ['screen_on_game'] + OVERLAYS))
    f = t.c('game_mode_manager.h')
    t.text[f] = t.text[f].rstrip('\n') + '\n\nnamespace hb::client\n{\n' + decl(d, 'void change_game_mode(CGame* game, GameMode mode)') + '\n}\n'
    t.sub(f, 'For special cases such as the quit path in game.cpp.', 'For special cases such as change_game_mode\'s quit path.')
    t.sub('game.h', '\tvoid change_game_mode(GameMode mode);\n', '')
    t.sub('game.h', '\t// Camera for viewport management\n', '\tusing application::request_quit;   // change_game_mode ends the run loop\n\n\t// Camera for viewport management\n')
    for x in SCREENS + OVERLAYS:
        t.sub('game.cpp', '#include "%s.h"\n' % x, '')
    t.sub('game.cpp', '// Overlay system\n\n', '')
    t.calls(['change_game_mode'], HC, 'game_mode_manager.h', members=True)

    _, b = move(t, 'bool', 'send_game_packet_raw', 'CGame* game, const char* data, uint32_t size, bool encrypt')
    b = b.replace('hb::client::check_send_result(game, result)', 'check_send_result(game, result)')
    t.sub('net_link.cpp', '\nvoid connect_to_game_server(CGame* game)\n', '\n' + b + '\n\nvoid connect_to_game_server(CGame* game)\n')
    a = 'bool send_game_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size, bool encrypt = true);\n'
    t.sub('net_link.h', a, a + '''
/// <summary>Sends size bytes on the game link, under a random key when encrypt is set. False when the link is closed or the send failed.</summary>
/// <tags>network, send, raw packet</tags>
bool send_game_packet_raw(CGame* game, const char* data, uint32_t size, bool encrypt = true);
''')
    t.sub('game.h', '\tbool send_game_packet_raw(const char* data, uint32_t size, bool encrypt = true);\n', '')
    t.sub('game.h', '(caller constructs packet, CGame owns the wire)', '(the caller constructs the packet, net_link sends it)')
    t.calls(['send_game_packet_raw'], HC, 'net_link.h', members=True)
    t.sub('game.cpp', '#include <cstdlib>\n', '')
    g = t.c('game.cpp')
    t.text[g] = re.sub(r'\n{4,}', '\n\n\n', t.text[g])


CFG = [('items', 'Items', 'item'), ('magic', 'Magic', 'magic'), ('skills', 'Skills', 'skill'), ('npcs', 'Npcs', 'npc'), ('maps', 'Maps', 'map'),
    ('balance', 'BalanceConfig', 'balance'), ('color_palette', 'ColorPalette', 'colorPalette'), ('attribute_types', 'AttributeTypes', 'attributeType')]
WORDS = {'items': 'item', 'magic': 'magic', 'skills': 'skill', 'npcs': 'npc', 'maps': 'map name', 'balance': 'balance', 'color_palette': 'colour palette', 'attribute_types': 'attribute type'}
PKT = 'const hb::net::PacketResponseConfigCacheStatus* cachePkt'


def dedent(s, n):
    return '\n'.join(l[n:] if l.startswith('\t' * n) else l for l in s.split('\n'))


def cut(s, a, b):
    """The text of s from a to the next b, both one time."""
    if s.count(a) != 1:
        raise SystemExit('cut: %r x%d' % (a, s.count(a)))
    i = s.index(a)
    j = s.index(b, i)
    return s[i:j], s[:i] + s[j:]


def split(t):
    f = t.c('network_message_manager.cpp')
    s = t.text[f]
    i = s.index('\tvoid game_recv_msg_handler(CGame* game')
    h = s[i:]
    # Configs: the cache status reply, the reload notice and the config pages
    case, h = cut(h, '\t\tcase MSGID_RESPONSE_CONFIGCACHESTATUS:\n\t\t{\n', '\t\tcase MsgId::NotifyConfigReload:')
    body = dedent(case, 2)
    body = body[body.index('{\n') + 2:body.rindex('}\nbreak;')]
    head, _, rest = body.partition('\n\tstruct ReplayCtx { CGame* game; };\n\tReplayCtx ctx{ game };\n\tbool need_items = false, need_magic = false, need_skills = false, need_npcs = false;\n')
    head = head.replace('if (!cachePkt) break;', 'if (!cachePkt) return;')
    clear, _, rest = rest.partition('\tif (cachePkt->itemCacheValid) {')
    rest = '\tif (cachePkt->itemCacheValid) {' + rest
    replays, calls = [], ''
    for k, (n, typ, pk) in enumerate(CFG):
        end = '\tif (need_items ||' if n == 'attribute_types' else '\n\tif (cachePkt->%sCacheValid)' % CFG[k + 1][2] if k < 3 else '\n\tbool need_%s = false;\n' % CFG[k + 1][0]
        j = rest.index(end)
        block, rest = rest[:j].strip('\n'), rest[j:].lstrip('\n')
        if k < 4:
            block = '\tbool need_%s = false;\n' % n + block
        replays.append('''/// <summary>Replays the cached %s configs when the server calls the cache valid; returns whether they must be asked of the server.</summary>
/// <tags>config, cache replay, login</tags>
static bool replay_or_need_%s(CGame* game, %s)
{
	struct ReplayCtx { CGame* game; };
	ReplayCtx ctx{ game };
%s
	return need_%s;
}''' % (WORDS[n], n, PKT, block, n))
        calls += '\tconst bool need_%s = replay_or_need_%s(game, cachePkt);\n' % (n, n)
    status = 'void config_cache_status_handler(CGame* game, char* data, uint32_t msg_size)\n{\n' + head.rstrip('\n') + '\n' + clear.rstrip('\n') + '\n\n' + calls + '\n' + rest.rstrip('\n') + '\n}'
    case, h = cut(h, '\t\tcase MsgId::NotifyConfigReload:\n\t\t{\n', '\t\tcase MsgId::ItemConfigContents:')
    body = dedent(case, 2)
    body = body[body.index('{\n') + 2:body.rindex('}\nbreak;')]
    reload = 'void config_reload_handler(CGame* game, char* data, uint32_t msg_size)\n{\n' + body.replace('if (!reloadPkt) break;', 'if (!reloadPkt) return;').rstrip('\n') + '\n}'
    pages, disp, decls = [], '', []
    for enum, n, w in (('Item', 'item', 'an item-config'), ('Magic', 'magic', 'a magic-config'), ('Skill', 'skill', 'a skill-config'), ('Npc', 'npc', 'an npc-config'),
            ('Map', 'map', 'a map-config'), ('ColorPalette', 'color_palette', 'a colour-palette')):
        a = '\t\tcase MsgId::%sConfigContents:\n' % enum
        case, h = cut(h, a, '\t\tcase MsgId::%s' % {'Item': 'Magic', 'Magic': 'Skill', 'Skill': 'Npc', 'Npc': 'Map', 'Map': 'BalanceConfig', 'ColorPalette': 'AttributeType'}[enum])
        body = dedent(case[len(a):], 2)
        body = body[:body.rindex('\tbreak;\n')].rstrip('\n')
        pages.append('void %s_config_handler(CGame* game, char* data, uint32_t msg_size)\n{\n%s\n}' % (n, body))
        decls.append(('/// <summary>Handles %s packet: caches and applies it, then enters the game if that was the last config missing.</summary>\n/// <tags>config, protocol, login</tags>' % w, n + '_config_handler'))
        h = h.replace('\t\tcase MsgId::%s' % {'Item': 'Magic', 'Magic': 'Skill', 'Skill': 'Npc', 'Npc': 'Map', 'Map': 'BalanceConfig', 'ColorPalette': 'AttributeType'}[enum],
            a + '\t\t\thb::client::%s_config_handler(game, data, msg_size);\n\t\t\tbreak;\n' % n + '\t\tcase MsgId::%s' % {'Item': 'Magic', 'Magic': 'Skill', 'Skill': 'Npc', 'Npc': 'Map', 'Map': 'BalanceConfig', 'ColorPalette': 'AttributeType'}[enum], 1)
    h = h.replace('\t\tcase MsgId::ItemConfigContents:', '\t\tcase MSGID_RESPONSE_CONFIGCACHESTATUS:\n\t\t\thb::client::config_cache_status_handler(game, data, msg_size);\n\t\t\tbreak;\n'
        '\t\tcase MsgId::NotifyConfigReload:\n\t\t\thb::client::config_reload_handler(game, data, msg_size);\n\t\t\tbreak;\n\t\tcase MsgId::ItemConfigContents:', 1)
    sys_defs = []
    for m, n, nxt in (('CommandCheckConnection', 'check_connection_handler', '\t\tcase MsgId::ResponseServerTime:'), ('ResponseServerTime', 'server_time_handler', '\t\t}\n\t}\n}')):
        a = '\t\tcase MsgId::%s:\n\t\t{\n' % m
        case, h = cut(h, a, nxt)
        body = dedent(case, 2)
        body = body[body.index('{\n') + 2:body.rindex('}\nbreak;')].rstrip('\n')
        sys_defs.append('void %s(CGame* game, char* data, uint32_t msg_size)\n{\n%s\n}' % (n, body))
        k = h.rindex(nxt)
        h = h[:k] + '\t\tcase MsgId::%s:\n\t\t\tcheck\n' .replace('\t\t\tcheck\n', '\t\t\t%s(game, data, msg_size);\n\t\t\tbreak;\n\n') % (m, n) + h[k:]
    h = h.replace('\t\t\tbreak;\n\n\t\t}\n\t}\n}', '\t\t\tbreak;\n\t\t}\n\t}\n}')
    t.text[f] = s[:i] + h
    for x in ('local_cache_manager', 'client_skills', 'client_npc_config', 'client_magic', 'client_items', 'map_names'):
        t.sub(f, '#include "%s.h"\n' % x, '')

    f = 'config_sync.cpp'
    append(t, f, '\n\n'.join(ind(x) for x in replays + [status, reload] + pages), '}')
    t.sub(f, '#include "packet/shared_packets.h"\n', '#include "packet/shared_packets.h"\n#include "screen_on_game.h"\n')
    decls = [('/// <summary>Handles the config cache status reply: drops the entries of a previous login, replays each local cache the server calls valid, and asks the server for the rest.</summary>\n/// <tags>config, cache replay, login, protocol</tags>', 'config_cache_status_handler'),
        ('/// <summary>Handles the server\'s notice that configs changed: resets what it is about to send again and says so in the top message.</summary>\n/// <tags>config, reload, protocol</tags>', 'config_reload_handler')] + decls
    append(t, 'config_sync.h', '\n\n'.join(decl(d, 'void %s(CGame* game, char* data, uint32_t msg_size)' % n) for d, n in decls), '}')
    append(t, 'network_messages_system.cpp', '\n\n'.join(sys_defs) + '\n', '} // namespace NetworkMessageHandlers')
    append(t, 'network_message_manager.h', decl('/// <summary>Handles the server\'s echo of a CheckConnection: takes the latency from its send time.</summary>\n/// <tags>ping, latency, protocol</tags>', 'void check_connection_handler(CGame* game, char* data, uint32_t msg_size)')
        + '\n\n' + decl('/// <summary>Handles the server time reply: feeds it to the server clock as a sample.</summary>\n/// <tags>server time, clock sync, protocol</tags>', 'void server_time_handler(CGame* game, char* data, uint32_t msg_size)'), '}')
    includes(t, 'network_messages_system.cpp', '#include "login_version.h"\n', ['"game_timer.h"'])


WAVES = [('moves', moves), ('split', split)]


def plan():
    t = Tree()
    stages = []
    for name, fn in WAVES:
        before, t.sites = dict(t.text), []
        fn(t)
        stages.append((name, {p: t.text[p] for p in t.text if t.text[p] != before.get(p)}, list(t.sites)))
    return t, stages


def verify(t):
    bad = []
    for p, s in t.text.items():
        if p.endswith(('.cpp', '.h')):
            c = TOK.sub('', s)
            bad += ['[LEFT] %s %s' % (p, m.group()) for m in re.finditer(r'(?:->|(?<!\w)active_game\.|this\.|CGame::)(%s)\b' % '|'.join(GONE), c)]
    for p in ('game.cpp', 'game.h'):
        bad += ['[LEFT bare] %s %s' % (p, m.group()) for m in re.finditer(r'(?<![\w:])(%s)\(' % '|'.join(GONE), TOK.sub('', t.text[t.c(p)]))]
    for p in t.disk:
        if re.findall(r'[\x80-\xff]+', t.disk[p]) != re.findall(r'[\x80-\xff]+', t.text[p]):
            bad.append('[NON-ASCII changed] ' + p)
    return bad


def main():
    ap = argparse.ArgumentParser()
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument('--dry-run', action='store_true')
    g.add_argument('--verify', action='store_true')
    g.add_argument('--apply', action='store_true')
    a = ap.parse_args()
    os.makedirs(LOGS, exist_ok=True)
    t, stages = plan()
    bad = verify(t)
    print('\n'.join(bad + ['%d problem(s)' % len(bad)]))
    for name, files, sites in stages:
        print('%s: %d files, %d call sites in %d files' % (name, len(files), sum(n for _, n in sites), len({p for p, _ in sites})))
    if a.dry_run:
        lines = []
        for p in t.text:
            lines += difflib.unified_diff(t.disk.get(p, '').split('\n'), t.text[p].split('\n'), p, p, lineterm='', n=0)
        open(LOGS + NAME + '_dry_run.log', 'w', encoding='utf-8').write('\n'.join(lines))
    if not a.apply or bad:
        return 1 if bad else 0
    for name, files, _ in stages:
        r = subprocess.run([sys.executable, REPO + '/.claude/tools/bak.py', 'guard', '--force'] + [REPO + '/' + p for p in files], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(r.stdout + r.stderr)
        print(name, re.search(r'Checkpoint \[\w+\].*', r.stdout).group())
        for p, s in files.items():
            open(REPO + '/' + p, 'wb').write((s.replace('\n', '\r\n') if t.crlf[p] else s).encode('latin-1'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
