"""HH-0351: d-090 client waves C25-C29 plus the HH-0350 leftovers (Mode 2).

Justification: the waves touch 47 (add_event_list), 33 (draw_text_button), 19 (draw_version), 15 (ensure_*) and 11
(set_top_msg) files with one mechanical pattern each, a call through CGame that becomes a call of the function's own
subsystem. A script is appropriate because the rewrite is identical at every site, must skip comments and strings, and
its completeness can be counted.

Usage: client_d090_c25_c29.py --dry-run | --verify | (no flag: apply, one bak.py guard per wave)
"""
import argparse
import difflib
import glob
import os
import re
import subprocess
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..')).replace('\\', '/')
CLIENT = REPO + '/sources/client/'
LOGS = REPO + '/.claude/scratch/tools/bulk/'
NAME = 'client_d090_c25_c29'
TOK = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'', re.S)


class Tree:
    """The client sources in memory (latin-1, LF), with each file's own ending kept for the write."""

    def __init__(self):
        self.text, self.crlf, self.new = {}, {}, set()
        for pat in ('*.h', '*.cpp', 'action/*.h', 'action/*.cpp', 'animation/*.h', 'animation/*.cpp', 'Client.vcxproj', 'Client.vcxproj.filters'):
            for p in glob.glob(CLIENT + pat):
                p = p.replace('\\', '/')[len(REPO) + 1:]
                self.read(p)
        self.read('sources/dependencies/shared/game/action/action_def.h')
        self.disk = dict(self.text)

    def read(self, p):
        s = open(REPO + '/' + p, 'rb').read().decode('latin-1')
        self.crlf[p] = '\r\n' in s
        if self.crlf[p] and s.count('\n') != s.count('\r\n'):
            raise SystemExit('mixed line endings: ' + p)
        self.text[p] = s.replace('\r\n', '\n')

    def c(self, p):
        return 'sources/client/' + p

    def sub(self, p, old, new, n=1):
        p = p if p.startswith('sources/') else self.c(p)
        have = self.text[p].count(old)
        if have != n:
            raise SystemExit('%s: expected %d of %r, found %d' % (p, n, old, have))
        self.text[p] = self.text[p].replace(old, new)

    def create(self, p, s):
        self.text[self.c(p)] = s
        self.crlf[self.c(p)] = False
        self.new.add(self.c(p))

    def include(self, p, header):
        """Adds #include "header" after the file's game.h include, or after its first quoted one."""
        if p.endswith('/' + header):
            return
        s = self.text[p]
        up = '../' if p.startswith('sources/client/action/') or p.startswith('sources/client/animation/') else ''
        line = '#include "%s%s"' % (up, header)
        if re.search(r'^#include "(\.\./)?%s"' % re.escape(header), s, re.M):
            return
        m = re.search(r'^#include "(\.\./)?game\.h".*$', s, re.M) or re.search(r'^#include ".*$', s, re.M)
        if not m:
            raise SystemExit('no include anchor: ' + p)
        if 'game.h' not in m.group() and '#if' in s[:m.start()].split('#endif')[-1]:
            raise SystemExit('include anchor inside #if: ' + p)
        self.text[p] = s[:m.end()] + '\n' + line + s[m.end():]

    def calls(self, names, rewrite, header, members=False):
        """rewrite(receiver, name) gives the text that replaces `receiver->name(`; members: game.cpp's unqualified calls too."""
        pat = re.compile(r'(?<![\w.>:])(m_game|game|active_game)(->|\.)(%s)\(([ \t]*\))?' % '|'.join(names))
        bare = re.compile(r'(?<![\w.>:])(%s)\(([ \t]*\))?' % '|'.join(names))
        for p in [p for p in self.text if p.endswith(('.cpp', '.h'))]:
            hits = 0

            def fix(code):
                nonlocal hits

                def one(m):
                    nonlocal hits
                    hits += 1
                    who = m.group(1) if m.group(2) == '->' else '&' + m.group(1)
                    return close(rewrite(who, m.group(3)), m.group(4))

                def own(m):
                    nonlocal hits
                    hits += 1
                    return close(rewrite('this', m.group(1)), m.group(2))

                def close(t, empty):
                    return (t[:-2] if t.endswith(', ') else t) + ')' if empty else t
                code = pat.sub(one, code)
                return bare.sub(own, code) if members and p == self.c('game.cpp') else code
            s = code_only(self.text[p], fix)
            if hits:
                self.text[p] = s
                self.include(p, header)
                self.sites.append((p, hits))

    def take(self, sig, indent=''):
        """Cuts a function out of game.cpp, with its /// lines."""
        g = self.c('game.cpp')
        ls = self.text[g].split('\n')
        at = [i for i, l in enumerate(ls) if l.startswith(indent + sig) and not l.rstrip().endswith(';')]
        if len(at) != 1:
            raise SystemExit('take %r: %r' % (sig, at))
        i = d = at[0]
        e = next(j for j in range(i, len(ls)) if ls[j] == indent + '}')
        while ls[d - 1].startswith(indent + '///'):
            d -= 1
        doc = '\n'.join(l[len(indent):] for l in ls[d:i])
        body = '\n'.join(l[len(indent):] if l.startswith(indent) else l for l in ls[i:e + 1])
        rest = e + 1
        if ls[rest] == '' and ls[d - 1] == '':
            rest += 1
        self.text[g] = '\n'.join(ls[:d] + ls[rest:])
        return doc, body

    def project(self, stem):
        self.sub('Client.vcxproj', '    <ClInclude Include="screenshot.h" />\n', '    <ClInclude Include="screenshot.h" />\n    <ClInclude Include="%s.h" />\n' % stem)
        self.sub('Client.vcxproj', '    <ClCompile Include="screenshot.cpp" />\n', '    <ClCompile Include="screenshot.cpp" />\n    <ClCompile Include="%s.cpp" />\n' % stem)
        for k, e in (('ClInclude', 'h'), ('ClCompile', 'cpp')):
            a = '    <%s Include="screenshot.%s">\n      <Filter>Core</Filter>\n    </%s>\n' % (k, e, k)
            self.sub('Client.vcxproj.filters', a, a + a.replace('screenshot', stem))


def code_only(s, fn):
    out, at = [], 0
    for m in TOK.finditer(s):
        out += [fn(s[at:m.start()]), m.group()]
        at = m.end()
    return ''.join(out) + fn(s[at:])


def free(s, methods=()):
    def fn(c):
        c = re.sub(r'(?<![\w.>:])(m_\w+)', r'game->\1', c)
        for n in methods:
            c = re.sub(r'(?<![\w.>:])(%s)\(' % n, r'game->\1(', c)
        return c
    return code_only(s, fn)


def ind(s):
    return '\n'.join('\t' + l if l and not l.startswith('#') else l for l in s.split('\n'))


def resign(body, sig):
    return sig + '\n' + body.split('\n', 1)[1]


def free_call(prefix):
    return lambda who, name: '%s%s(%s, ' % (prefix, name, who)


def leftovers(t):
    """ensure_*_configs_loaded and the set_pending_login_packet template leave CGame; stale comments; one shared declaration."""
    kinds = {'item': 'Items', 'magic': 'Magic', 'skill': 'Skills'}
    for k, e in kinds.items():
        t.calls(['ensure_%s_configs_loaded' % k], lambda who, n, e=e: 'hb::client::ensure_config_loaded(%s, static_cast<int>(ConfigCacheType::%s), ' % (who, e), 'config_sync.h')
    for p in [p for p, _ in t.sites]:
        t.include(p, 'local_cache_manager.h')
    for i, k in enumerate(('item', 'magic', 'skill', 'npc')):
        line = '\tbool ensure_%s_configs_loaded()' % k + ' ' * {'item': 2, 'magic': 1, 'skill': 1, 'npc': 3}[k] + '{ return hb::client::ensure_config_loaded(this, %d); }\n' % i
        t.sub('game.h', line, '')
    t.sub('game.h', '// All configs loaded, safe to enter game\n\n\n\n', '// All configs loaded, safe to enter game\n\n')
    g = t.text[t.c('game.h')]
    a = g.index('\t/// <summary>Queues a request for the login server, sent once')
    b = g.index('\tbool check_send_result(int result);')
    block = g[a:b].rstrip('\n')
    t.text[t.c('game.h')] = g[:a] + g[b:]
    moved = block.replace('void set_pending_login_packet(const PacketT& pkt', 'void set_pending_login_packet(CGame* game, const PacketT& pkt')
    moved = moved.replace('hb::client::set_pending_login_packet_impl(this, pkt', 'set_pending_login_packet_impl(game, pkt')
    moved = code_only(moved, lambda c: re.sub(r'(?<![\w.>:])(m_\w+)', r'game->\1', c))
    impl = '\tvoid set_pending_login_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size);\n'
    t.sub('login_session.h', impl, impl + '\n' + moved + '\n')
    t.sub('login_session.h', '#include <cstddef>\n#include <cstdint>\n\nclass CGame;\n\nnamespace hb::net { struct packet_base; }\n',
        '#include "game.h"\n#include "login_version.h"\n\n#include <cstddef>\n#include <cstdint>\n#include <vector>\n')
    t.sub('game.h', '#include "config_sync.h"\n#include "login_session.h"\n', '')
    t.calls(['set_pending_login_packet'], free_call('hb::client::'), 'login_session.h')
    t.sub('game.cpp', '#include "client_skills.h"\n', '#include "client_skills.h"\n#include "config_sync.h"\n#include "login_session.h"\n')
    decl = '\tvoid HandleServerConfigUpdate(CGame* game, char* data, uint32_t msg_size);\n'
    t.sub('login_session.cpp', 'namespace NetworkMessageHandlers {\n' + decl + '}\n\n', '')
    t.sub('login_session.cpp', '#include "net_messages.h"\n', '#include "net_messages.h"\n#include "network_message_manager.h"\n')
    t.sub('screen_on_game_network.cpp', decl, '')
    n = t.c('network_message_manager.h')
    t.text[n] = t.text[n].rstrip('\n')[:-1] + '\n\t/// <summary>Applies the server\'s changed settings (the level, stat and bank limits among them) and says so in the top message.</summary>\n\t/// <tags>server config, limits, reload</tags>\n' + decl + '}\n'
    t.sub('action/intent_resolver.h', '''// The reach and approach rules were copied four times in game.cpp (Ctrl + left click, left click on a hostile,
// Ctrl + right click, right click on a hostile). They are one pure function of the click now; each site's
// differences are kept and are named by click_kind. Which targets a site may attack (hostility, invisibility, NPC
// talk) stays with the site.
''', '''// The reach and approach rules of the four click sites (Ctrl + left click, left click on a hostile, Ctrl + right
// click, right click on a hostile) are pure functions of the click (resolve_walk, resolve_attack); each site's
// differences are named by click_kind. walk_to and attack_target read the game, resolve the click and set the
// command. Which targets a site may attack (hostility, invisibility, NPC talk) stays with the site
// (player_controller.cpp).
''')
    t.sub('action/reconcile.h', '// Two decisions, both pure (CGame applies them in motion_response_handler):\n', '// Two decisions, both pure (motion_response_handler applies them):\n')
    t.sub('action/reconcile.h', '// A stale reject (its seq no longer in flight) never gets here.\n', '// A stale reject (its seq no longer in flight) never gets here. action_timing, which reads the player and the settings,\n// gives the action controller its timing status.\n')
    t.sub('sources/dependencies/shared/game/action/action_def.h', '// is_step (game.cpp mouse handling, apply', '// is_step (player_controller.cpp mouse handling, apply')


def c25(t):
    """add_event_list: the CGame forward goes, callers use the manager it forwarded to."""
    t.take('void CGame::add_event_list(')
    t.sub('game.h', '\tvoid add_event_list(const char* txt, char color = 0, bool dup_allow = true);\n', '')
    t.calls(['add_event_list'], lambda who, n: 'event_list_manager::get().add_event(', 'event_list_manager.h', members=True)


def c26(t):
    """set_top_msg goes beside draw_top_msg, with the Screen_OnGame members it writes."""
    _, b = t.take('void CGame::set_top_msg(')
    SIG = 'void set_top_msg(CGame* game, const char* string, unsigned char last_sec)'
    f = t.c('screen_on_game_draw_objects.cpp')
    new = 'namespace hb::client\n{\n' + ind(free(resign(b, SIG), ['on_game'])) + '\n}\n\n'
    t.sub(f, 'void Screen_OnGame::draw_top_msg()\n', new + 'void Screen_OnGame::draw_top_msg()\n')
    t.sub('screen_on_game.h', 'class CPlayer;\n', '''class CGame;
class CPlayer;

namespace hb::client
{
	/// <summary>Shows a message across the top of the screen for a number of seconds, replacing the one there.</summary>
	/// <tags>top message, notice, hud</tags>
	void set_top_msg(CGame* game, const char* string, unsigned char last_sec);
}

''')
    t.sub('game.h', '\tvoid set_top_msg(const char* string, unsigned char last_sec);\n', '')
    t.calls(['set_top_msg'], free_call('hb::client::'), 'screen_on_game.h', members=True)


def c27(t):
    """The npc config cache."""
    fs = [('bool', 'cache_process_npc_config', 'CGame* game, char* data, uint32_t msg_size)', 'Reads one npc-config packet into the npc config list, caches it locally, and returns whether the packet was well formed.', 'npc config, cache, protocol'),
        ('const char*', 'get_npc_config_name_by_id', 'const CGame* game, short npcConfigId)', 'Returns the configured npc\'s name, or "Unknown" when the id has no config.', 'npc config, name'),
        ('short', 'resolve_npc_type', 'const CGame* game, short npcConfigId)', 'Returns the configured npc\'s owner type, or 0 when the id has no config.', 'npc config, owner type')]
    decls, defs = [], []
    for ret, n, args, doc, tags in fs:
        _, b = t.take('%s CGame::%s(' % (ret, n))
        defs.append(ind(free(resign(b, '%s %s(%s' % (ret, n, args)))))
        decls.append('\t/// <summary>%s</summary>\n\t/// <tags>%s</tags>\n\t%s %s(%s;\n' % (doc, tags, ret, n, args))
    t.create('client_npc_config.h', '// client_npc_config.h: The npc configs the server sends: their cache, names and owner types\n\n#pragma once\n\n#include <cstdint>\n\nclass CGame;\n\nnamespace hb::client\n{\n' + '\n'.join(decls) + '}\n')
    t.create('client_npc_config.cpp', '#include "client_npc_config.h"\n#include "game.h"\n#include "local_cache_manager.h"\n#include "packet/shared_packets.h"\n\n#include <cstddef>\n#include <cstdint>\n\nnamespace hb::client\n{\n' + '\n\n'.join(defs) + '\n}\n')
    t.project('client_npc_config')
    for l in ('\tconst char* get_npc_config_name_by_id(short npcConfigId) const;\n', '\tshort resolve_npc_type(short npcConfigId) const;\n', '\tbool cache_process_npc_config(char* data, uint32_t msg_size);\n'):
        t.sub('game.h', l, '')
    for p in ('game.cpp', 'config_sync.cpp'):
        t.sub(p, 'static_cast<ReplayCtx*>(c)->game->cache_process_npc_config(p, s)', 'hb::client::cache_process_npc_config(static_cast<ReplayCtx*>(c)->game, p, s)')
        t.include(t.c(p), 'client_npc_config.h')
    t.calls([f[1] for f in fs], free_call('hb::client::'), 'client_npc_config.h', members=True)


def c28(t):
    """The map config cache joins map_names."""
    _, b = t.take('bool CGame::cache_process_map_config(')
    f = t.c('map_names.cpp')
    sig = 'bool cache_process_map_config(CGame* game, char* data, uint32_t msg_size)'
    t.text[f] = t.text[f].rstrip('\n')[:-1].rstrip('\n') + '\n\n' + ind(free(resign(b, sig))) + '\n}\n'
    t.sub('map_names.cpp', '#include "lan_eng.h"\n', '#include "lan_eng.h"\n#include "local_cache_manager.h"\n#include "packet/shared_packets.h"\n')
    t.sub('map_names.cpp', '#include <cstddef>\n', '#include <cstddef>\n#include <cstdint>\n#include <cstring>\n')
    h = t.c('map_names.h')
    t.text[h] = t.text[h].rstrip('\n')[:-1] + '''
	/// <summary>Reads one map-config packet into the map display names, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>map config, display name, cache, protocol</tags>
	''' + sig + ';\n}\n'
    t.sub('game.h', '\tbool cache_process_map_config(char* data, uint32_t msg_size);\n', '')
    for p in ('game.cpp', 'config_sync.cpp'):
        t.sub(p, 'static_cast<ReplayCtx*>(c)->game->cache_process_map_config(p, s)', 'hb::client::map_names::cache_process_map_config(static_cast<ReplayCtx*>(c)->game, p, s)')
        t.include(t.c(p), 'map_names.h')
    t.calls(['cache_process_map_config'], free_call('hb::client::map_names::'), 'map_names.h', members=True)


def c29(t):
    """Text buttons and dialog art to panel_kit, the version line to copyright_notice."""
    d, b = t.take('const baked_button* baked_button_of(', '\t')
    g = t.text[t.c('game.cpp')]
    m = re.search(r'namespace\n\{\n(\t// The text buttons of the old Button sheet.*?\n\t\}\(\);\n)\n?\}\n\n', g, re.S)
    table = m.group(1)
    t.text[t.c('game.cpp')] = g[:m.start()] + g[m.end():]
    _, tb = t.take('void CGame::draw_text_button(')
    _, ti = t.take('void CGame::draw_text_button_in(')
    _, nd = t.take('void CGame::draw_new_dialog_box(')
    TB = 'void draw_text_button(CGame* game, int sX, int sY, int frame, bool is_trans'
    TI = 'void draw_text_button_in(CGame* game, int frame, const hb::client::kit_rect& r, bool is_trans'
    ND = 'void draw_new_dialog_box(CGame* game, char type, int sX, int sY, int frame, bool is_no_color_key'
    tb = resign(tb, TB + ')').replace('\tdraw_text_button_in(frame', '\tdraw_text_button_in(game, frame')
    ti = free(resign(ti, TI + ')'), ['get_panel_kit'])
    ti = ti.replace('const baked_button* baked = baked_button_of(', 'const baked_text::baked_button* baked = baked_text::baked_button_of(')
    nd = free(resign(nd, ND + ', bool is_trans)'))
    p = t.c('panel_kit.cpp')
    t.text[p] = t.text[p].rstrip('\n') + '\n\nnamespace hb::client::baked_text\n{\n' + table + '\n' + ind('static ' + b) + '\n}\n\nnamespace hb::client\n{\n' + '\n\n'.join(map(ind, (tb, ti, nd))) + '\n}\n'
    t.sub('panel_kit.cpp', '#include "panel_kit.h"\n', '#include "panel_kit.h"\n#include "button_frames.h"\n#include "game.h"\n')
    t.sub('panel_kit.cpp', '#include <algorithm>\n', '#include <algorithm>\n#include <array>\n')
    doc = '''	/// <summary>Draws a text button of the old Button sheet from the panel kit; not a sprite draw.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
	/// <param name="sX">With sY, where the old frame was drawn.</param>
	/// <param name="frame">Picks the label, size, placement offset and hover state (button_frames.h).</param>
'''
    doc2 = '''	/// <summary>Draws the same button into r instead of the frame's own place and size; the label keeps the kit's size.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
'''
    t.sub('game.h', doc + '\tvoid draw_text_button(int sX, int sY, int frame, bool is_trans = false);\n', '')
    t.sub('game.h', doc2 + '\tvoid draw_text_button_in(int frame, const hb::client::kit_rect& r, bool is_trans = false);\n', '')
    t.sub('game.h', '\tvoid draw_new_dialog_box(char type, int sX, int sY, int frame, bool is_no_color_key = false, bool is_trans = false);\n', '')
    h = t.c('panel_kit.h')
    doc = doc + "\t/// <remarks>The frame's offset positions the wide buttons, so the drawn button is exactly the area callers hit-test.</remarks>\n"
    t.text[h] = t.text[h].rstrip('\n')[:-1] + '\n' + doc + '\t' + TB + ' = false);\n\n' + doc2 + '\t' + TI + ' = false);\n\n' + '''	/// <summary>Draws a frame of a loaded interface sprite at (sX, sY), with its color key or without, or at 0.25 alpha when is_trans; a sprite that is not loaded draws nothing.</summary>
	/// <tags>dialog art, sprite, transparency</tags>
''' + '\t' + ND + ' = false, bool is_trans = false);\n}\n'
    t.sub('panel_kit.h', 'namespace hb::shared::render\n', 'class CGame;\n\nnamespace hb::shared::render\n')
    vd, v = t.take('void CGame::draw_version(')
    t.sub('copyright_notice.cpp', '} // namespace hb::client', '\n' + ind(free(resign(v, 'void draw_version(CGame* game)'))) + '\n} // namespace hb::client')
    t.sub('copyright_notice.cpp', '#include "copyright_notice.h"\n', '#include "copyright_notice.h"\n#include "game.h"\n#include "game_fonts.h"\n')
    t.sub('copyright_notice.cpp', '#include "log.h"\n#include <cstddef>\n', '#include "text_lib.h"\n#include "version.h"\n#include "log.h"\n#include <cstddef>\n#include <format>\n#include <string>\n')
    h = t.c('copyright_notice.h')
    t.text[h] = t.text[h].rstrip('\n')[:-1] + '\n' + ind(vd) + '\n\tvoid draw_version(CGame* game);\n}\n'
    t.sub('copyright_notice.h', 'namespace hb::shared::render\n', 'class CGame;\n\nnamespace hb::shared::render\n')
    t.sub('game.h', '\tvoid draw_version();\n', '')
    t.calls(['draw_text_button_in', 'draw_text_button', 'draw_new_dialog_box'], free_call('hb::client::'), 'panel_kit.h', members=True)
    t.calls(['draw_version'], free_call('hb::client::'), 'copyright_notice.h', members=True)
    for p in ('button_frames.h', 'dialog_box.h', 'game_screen.h'):
        t.sub(p, 'CGame::draw_text_button', 'hb::client::draw_text_button')


WAVES = [('leftovers', leftovers), ('C25', c25), ('C26', c26), ('C27', c27), ('C28', c28), ('C29', c29)]
GONE = ['add_event_list', 'set_top_msg', 'get_npc_config_name_by_id', 'resolve_npc_type', 'cache_process_npc_config', 'cache_process_map_config',
    'draw_text_button', 'draw_text_button_in', 'draw_new_dialog_box', 'draw_version', 'set_pending_login_packet', 'ensure_item_configs_loaded',
    'ensure_magic_configs_loaded', 'ensure_skill_configs_loaded', 'ensure_npc_configs_loaded']
ADDED = ['baked_text', 'set_top_msg', 'draw_text_button', 'draw_text_button_in', 'draw_new_dialog_box', 'draw_version',
    'get_npc_config_name_by_id', 'resolve_npc_type', 'set_pending_login_packet']


def plan():
    t = Tree()
    stages = []
    for name, fn in WAVES:
        before, t.sites, new = dict(t.text), [], set(t.new)
        fn(t)
        stages.append((name, {p: t.text[p] for p in t.text if t.text[p] != before.get(p)}, t.new - new, list(t.sites)))
    return t, stages


def verify(t, stages, out):
    bad = 0
    recv = re.compile(r'(?:m_game|game|active_game|\))(?:->|\.)(%s)\(' % '|'.join(GONE))
    for p, s in t.text.items():
        if not p.endswith(('.cpp', '.h')):
            continue
        for m in recv.finditer(TOK.sub('', s)):
            out('[LEFT] %s %s' % (p, m.group()))
            bad += 1
    for n in GONE:
        if re.search(r'(?<![\w.>:])%s\(' % n, TOK.sub('', t.text[t.c('game.cpp')])):
            out('[LEFT bare] game.cpp ' + n)
            bad += 1
    for m in re.finditer(r'\b(%s)\(' % '|'.join(GONE), TOK.sub('', t.text[t.c('game.h')])):
        out('[LEFT game.h] ' + m.group())
        bad += 1
    for root in ('dependencies', 'sfml_engine', 'ccontrols'):
        for f in glob.glob('%s/sources/%s/**/*.*' % (REPO, root), recursive=True):
            if f.endswith(('.h', '.cpp')):
                s = open(f, encoding='utf-8', errors='replace').read()
                for n in set(GONE + ADDED):
                    if re.search(r'\b%s\b' % n, s):
                        out('[OUT OF SCOPE] %s in %s' % (n, f))
                        bad += 1
    for n in ADDED:
        for p, s in t.disk.items():
            if re.search(r'namespace %s\b' % n, s):
                out('[COLLISION] namespace %s in %s' % (n, p))
                bad += 1
    for p in t.text:
        if p in t.disk and p.endswith(('.cpp', '.h')):
            a = re.findall(r'[\x80-\xff]+', t.disk[p])
            if p not in (t.c('game.cpp'),) and a != re.findall(r'[\x80-\xff]+', t.text[p]):
                out('[NON-ASCII changed] ' + p)
                bad += 1
    out('C++ keywords among the new names: none' if not {'register', 'default', 'class', 'new', 'delete'} & set(ADDED) else 'KEYWORD')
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
        lines = []
        if a.dry_run:
            for name, files, new, sites in stages:
                lines.append('=== %s: %d files, %d call sites' % (name, len(files), sum(n for _, n in sites)))
                lines += ['  %s: %d' % x for x in sites]
            for p in t.text:
                lines += difflib.unified_diff(t.disk.get(p, '').split('\n'), t.text[p].split('\n'), p, p, lineterm='', n=0)
        else:
            bad = verify(t, stages, lines.append)
            print('\n'.join(lines))
        open(path, 'w', encoding='utf-8').write('\n'.join(lines))
        for name, files, new, sites in stages:
            print('%s: %d files (%d new), %d call sites' % (name, len(files), len(new), sum(n for _, n in sites)))
        print('log: ' + path)
        return 1 if a.verify and bad else 0
    if not a.skip_verify and not os.path.exists(LOGS + NAME + '_verify.log'):
        raise SystemExit('run --verify first')
    if verify(t, stages, lambda s: None):
        raise SystemExit('verify fails; not applied')
    for name, files, new, sites in stages:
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
