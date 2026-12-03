"""
EXPORT CURRENT DROPS TO RESTORE SCRIPT
=======================================
This script reads the CURRENT drop state of world.db (tools/world_db.py) and generates
a restore_all_drops.py script that can recreate that exact state (in world.db; write it back into the
source with sources/database/build_databases.py).

Usage: python export_drops_snapshot.py
Output: Creates/overwrites restore_all_drops.py with current data
"""

import json
import re
import os
import inspect
import sys
from datetime import datetime

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from world_db import open_world, required_world_db_path

SERVER_DIR = os.path.join(HERE, '..', '..', 'game', 'server')
DB_PATH = required_world_db_path()
OUTPUT_PATH = os.path.join(HERE, 'restore_all_drops.py')


def read_server_config(folder):
    """server.json from folder with server.local.json laid over it, as the server reads them.

    // and /* */ comments and a UTF-8 BOM are allowed; an empty or comment-only file is {}.
    Objects merge key by key, lists replace whole.
    """
    def load(path):
        with open(path, 'r', encoding='utf-8-sig') as f:
            text = f.read()
        text = re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', lambda m: m.group(0) if m.group(0)[0] == '"' else '', text, flags=re.S)
        return json.loads(text) if text.strip() else {}

    def merge(base, patch):
        for key, value in patch.items():
            if isinstance(value, dict) and isinstance(base.get(key), dict):
                merge(base[key], value)
            else:
                base[key] = value

    cfg = load(os.path.join(folder, 'server.json'))
    local = os.path.join(folder, 'server.local.json')
    if os.path.isfile(local):
        merge(cfg, load(local))
    return cfg


def set_local_values(folder, changes):
    """Set dotted keys (e.g. 'drop_rates.gold') in folder/server.local.json, never in server.json.

    A leading // comment header is kept; comments inside the body are dropped on rewrite.
    An empty or comment-only file counts as {}. The file is replaced atomically (temp file, os.replace);
    the temp file is removed on any failure.
    """
    path = os.path.join(folder, 'server.local.json')
    header, cfg = '', {}
    if os.path.isfile(path):
        with open(path, 'r', encoding='utf-8-sig') as f:
            text = f.read()
        for line in text.splitlines(keepends=True):
            if line.lstrip().startswith('//'):
                header += line
            elif line.strip():
                break
        text = re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', lambda m: m.group(0) if m.group(0)[0] == '"' else '', text, flags=re.S)
        cfg = json.loads(text) if text.strip() else {}
    for dotted, value in changes.items():
        *parents, leaf = dotted.split('.')
        node = cfg
        for key in parents:
            if not isinstance(node.get(key), dict):
                node[key] = {}
            node = node[key]
        node[leaf] = value
    tmp = path + '.tmp'
    try:
        with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
            f.write(header)
            json.dump(cfg, f, indent='\t', ensure_ascii=False)
            f.write('\n')
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.remove(tmp)
        raise


LOCAL_WRITER_SRC = inspect.getsource(set_local_values)


def export():
    if not os.path.exists(DB_PATH):
        print(f"Error: {DB_PATH} not found.")
        return
    
    conn = open_world(DB_PATH, read_only=True)
    cursor = conn.cursor()
    
    # Fetch all data
    cursor.execute("SELECT drop_table_id, name, description FROM drop_tables ORDER BY drop_table_id")
    tables = cursor.fetchall()
    
    cursor.execute("SELECT drop_table_id, tier, item_id, weight, min_count, max_count FROM drop_entries ORDER BY drop_table_id, tier, item_id")
    entries = cursor.fetchall()
    
    cursor.execute("""
        SELECT n.npc_id, l."enUS", n.drop_table_id
        FROM npc_configs AS n JOIN localization AS l ON l."key" = 'npc.' || n.unique_name || '.name'
        WHERE n.drop_table_id > 0 ORDER BY n.npc_id
    """)
    configs = cursor.fetchall()
    
    settings = {}
    try:
        _cfg = read_server_config(SERVER_DIR)
        _rates = _cfg.get('drop_rates', {})
        if 'gold' in _rates:
            settings['gold-drop-rate'] = str(_rates['gold'])
        if 'secondary' in _rates:
            settings['secondary-drop-rate'] = str(_rates['secondary'])
    except (FileNotFoundError, KeyError):
        pass
    
    conn.close()

    for _key in ('gold-drop-rate', 'secondary-drop-rate'):
        if _key in settings and not 0 <= float(settings[_key]) <= 100:
            print(f"Error: {_key} = {settings[_key]} is outside the server's range 0 to 100; fix server.local.json first.")
            return

    # Generate Python script
    timestamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    
    script = f'''"""
MASTER DROP RESTORE SCRIPT
===========================
Auto-generated snapshot from world.db
Generated: {timestamp}

Usage: python restore_all_drops.py
"""

import json
import re
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from world_db import open_world, required_world_db_path

SERVER_DIR = os.path.join(HERE, '..', '..', 'game', 'server')
DB_PATH = required_world_db_path()


{LOCAL_WRITER_SRC}

def restore():
    if not os.path.exists(DB_PATH):
        print(f"Error: {{DB_PATH}} not found.")
        return
    
    conn = open_world(DB_PATH)
    cursor = conn.cursor()
    
    print("Clearing existing drop data...")
    cursor.execute("DELETE FROM drop_entries")
    cursor.execute("DELETE FROM drop_tables")
    
    print("Restoring drop_tables...")
    DROP_TABLES = {repr(tables)}
    
    for tid, name, desc in DROP_TABLES:
        cursor.execute("INSERT OR REPLACE INTO drop_tables (drop_table_id, name, description) VALUES (?, ?, ?)", (tid, name, desc))
    
    print("Restoring drop_entries...")
    DROP_ENTRIES = {repr(entries)}
    
    for entry in DROP_ENTRIES:
        cursor.execute("""
            INSERT OR REPLACE INTO drop_entries (drop_table_id, tier, item_id, weight, min_count, max_count)
            VALUES (?, ?, ?, ?, ?, ?)
        """, entry)
    
    print("Linking NPCs to drop tables...")
    NPC_LINKS = {repr([(c[1], c[2]) for c in configs])}
    
    for npc_name, tid in NPC_LINKS:
        cursor.execute("""
            UPDATE npc_configs SET drop_table_id = ?
            WHERE 'npc.' || unique_name || '.name' IN (
                SELECT "key" FROM localization WHERE "enUS" = ?
            )
        """, (tid, npc_name))
    
    print("Setting global rates in server.local.json...")
    set_local_values(SERVER_DIR, {{
        'drop_rates.gold': {float(settings.get('gold-drop-rate', '1.0'))},
        'drop_rates.secondary': {float(settings.get('secondary-drop-rate', '1.0'))},
    }})
    
    conn.commit()
    conn.close()
    
    print("\\nOK: all drops restored")
    print(f"   - Drop tables: {{len(DROP_TABLES)}} entries")
    print(f"   - Drop entries: {{len(DROP_ENTRIES)}} entries")
    print(f"   - NPC links: {{len(NPC_LINKS)}} entries")

if __name__ == "__main__":
    restore()
'''
    
    with open(OUTPUT_PATH, 'w', encoding='utf-8') as f:
        f.write(script)
    
    print(f"OK: snapshot exported to {OUTPUT_PATH}")
    print(f"   - Drop tables: {len(tables)}")
    print(f"   - Drop entries: {len(entries)}")
    print(f"   - NPC configs: {len(configs)}")
    print(f"\nRun 'python {OUTPUT_PATH}' to restore this exact state.")

if __name__ == "__main__":
    export()
