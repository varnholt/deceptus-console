"""What changed in the original game since the console last caught up, as a porting to-do list.

Compares a deceptus_engine checkout between the revision the console was last compared with (the
bundled snapshot's, assets/game/SOURCE.json, or a module's own 'reviewed' revision in
tools/port_map.json) and a newer one (origin/master by default; fetch it first). Lists:

- console modules whose original files changed, with the commits that changed them;
- original code that changed but no console module reimplements;
- changed game content (maps, scripts, sprites, configuration);
- object layers new to the maps, which name mechanisms the console has never seen.

It changes nothing. After porting a module, set its 'reviewed' revision in tools/port_map.json; after
adopting the content, run tools/import_game_content.py.
"""
import argparse
import json
from pathlib import Path
import subprocess
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PORT_MAP = ROOT / 'tools/port_map.json'
SNAPSHOT = ROOT / 'assets/game/SOURCE.json'
# original code the console could reimplement; the rest (rendering, menus, editor, desktop audio) has
# console counterparts of its own design or none.
CODE_FOLDERS = ('src/game/mechanisms/', 'src/game/player/', 'src/game/weapons/', 'src/game/items/',
                'src/game/level/', 'src/game/physics/', 'src/game/animation/')
CONTENT_KINDS = (('maps', '.tmx'), ('scripts', '.lua'), ('configuration', '.json'),
                 ('sprites', '.png'), ('sprites', '.psd'), ('sounds', '.wav'), ('sounds', '.ogg'))


def git(source, *arguments):
    return subprocess.check_output(['git', '-C', str(source), *arguments], text=True, encoding='utf-8')


def changed_files(source, since, until, paths=()):
    return [line for line in git(source, 'diff', '--name-only', f'{since}..{until}', '--', *paths).splitlines() if line]


def added_files(source, since, until, paths=()):
    return set(git(source, 'diff', '--name-only', '--diff-filter=A', f'{since}..{until}', '--', *paths).splitlines())


def label(name, added):
    return f'`{name}` (new)' if name in added else f'`{name}`'


def commits(source, since, until, paths):
    return [line for line in git(source, 'log', '--format=%h %s', f'{since}..{until}', '--', *paths).splitlines() if line]


def object_layers(source, revision, path):
    """the object layer names in one map at one revision; empty when the map did not exist."""
    try:
        text = git(source, 'show', f'{revision}:{path}')
    except subprocess.CalledProcessError:
        return set()
    return {layer.get('name', '') for layer in ET.fromstring(text).iter('objectgroup')}


def module_section(source, port_map, since, until):
    lines = []
    for module, entry in sorted(port_map['modules'].items()):
        reviewed = entry.get('reviewed', since)
        changed = changed_files(source, reviewed, until, entry['mirrors'])
        if not changed:
            continue
        lines.append(f'- `{module}` (compared with {reviewed[:8]}): {", ".join(f"`{name}`" for name in changed)}')
        lines += [f'  - {commit}' for commit in commits(source, reviewed, until, changed)]
    return lines


def unported_section(source, port_map, since, until):
    mirrored = {name for entry in port_map['modules'].values() for name in entry['mirrors']}
    changed = [name for name in changed_files(source, since, until, CODE_FOLDERS)
               if name.endswith('.cpp') and name not in mirrored]
    added = added_files(source, since, until, CODE_FOLDERS)
    lines = []
    for name in changed:
        lines.append(f'- {label(name, added)}')
        lines += [f'  - {commit}' for commit in commits(source, since, until, [name])]
    return lines


def content_section(source, since, until):
    changed = changed_files(source, since, until, ['data'])
    added = added_files(source, since, until, ['data'])
    groups = {}
    for name in changed:
        kind = next((kind for kind, suffix in CONTENT_KINDS if name.endswith(suffix)), 'other')
        groups.setdefault(kind, []).append(name)
    lines = []
    for kind in ('maps', 'scripts', 'configuration', 'sprites', 'sounds', 'other'):
        names = groups.get(kind, [])
        if not names:
            continue
        shown = names if kind in ('maps', 'scripts', 'configuration') else names[:10]
        lines.append(f'- {kind} ({len(names)}): ' + ', '.join(label(name, added) for name in shown) +
                     (', ...' if len(shown) < len(names) else ''))
    return lines, [name for name in changed if name.endswith('.tmx')]


def new_layer_section(source, since, until, maps):
    lines = []
    for path in maps:
        added = sorted(object_layers(source, until, path) - object_layers(source, since, path))
        if added:
            lines.append(f'- `{path}`: ' + ', '.join(f'`{name}`' for name in added))
    return lines


def report(source, until):
    port_map = json.loads(PORT_MAP.read_text(encoding='utf-8'))
    since = json.loads(SNAPSHOT.read_text(encoding='utf-8'))['revision']
    until = git(source, 'rev-parse', until).strip()
    count = len(git(source, 'rev-list', f'{since}..{until}').split())
    output = [f'# Original changes to port: {since[:8]}..{until[:8]} ({count} commits)', '']
    content, maps = content_section(source, since, until)
    sections = (
        ('Console modules whose original changed', module_section(source, port_map, since, until)),
        ('Original code no console module reimplements', unported_section(source, port_map, since, until)),
        ('Changed game content', content),
        ('Object layers new to the maps', new_layer_section(source, since, until, maps)),
    )
    for title, lines in sections:
        output += [f'## {title}', ''] + (lines or ['- none']) + ['']
    return '\n'.join(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('source', type=Path, help='original deceptus_engine checkout')
    parser.add_argument('--until', default='origin/master', help='original revision to compare with (default origin/master)')
    arguments = parser.parse_args()
    print(report(arguments.source.resolve(), arguments.until))
