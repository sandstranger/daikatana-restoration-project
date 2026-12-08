"""savegame_audit.py <root>: the savegame field tables against the structs they describe.

For each AI_SaveHook / Item_SaveInfo (f, x, <fields>, sizeof(<type>)) and the edict/level tables: the members of the
struct that are pointers (T *, T (*)(), a typedef of a pointer such as GOALSTACK_PTR, arrays of them) that the table
does not list, lists with a type that writes the pointer's bytes (F_INT ...), lists once for a whole array, or lists
as a pointer when they are not one. A pointer written raw is read back as an address of the run that saved: on
Android (randomized heap) a save loaded later points anywhere.

Known reports that are no bugs: camlightHook_t.flare (a pointer: "userEntity_t*" parsed as a value), edict record
(F_PRECORD writes nothing), gibHook_t (its table is not used), level_locals_t.changemap (in user/p_local.h only, not
in the struct compiled), staveHook_t.owner (the weapons DLL's struct of that name; the world DLL saves its own).
"""
import glob
import re
import sys

ROOT = sys.argv[1]
POINTER_TYPES = {'F_LSTRING', 'F_GSTRING', 'F_EDICT', 'F_ITEM', 'F_CLIENT', 'F_FUNC', 'F_RESTORE_AS_NULL',
                 'F_PRECORD', 'F_EPAIR', 'F_DATA', 'F_USERHOOK', 'F_ENTITY'}

texts = {}
for pat in ('dlls/**/*.[ch]pp', 'dlls/**/*.[CH]PP', 'dlls/**/*.h', 'dlls/**/*.H', 'user/*.h', 'base/physics/*.h',
            'base/physics/*.cpp'):
    for p in glob.glob(ROOT + '/' + pat, recursive=True):
        t = open(p, encoding='latin-1').read()
        t = re.sub(r'/\*.*?\*/', '', t, flags=re.S)
        texts[p] = re.sub(r'//[^\n]*', '', t)
alltext = '\n'.join(texts.values())

# names that are pointers: "} X, *X_PTR;"  "typedef T *X;"  "typedef T (*X)(...)" (function pointer types)
ptr_types = set(re.findall(r'\}\s*\w+\s*,\s*\*\s*(\w+)\s*;', alltext))
ptr_types |= set(re.findall(r'typedef\s+[\w\s]+?\*\s*(\w+)\s*;', alltext))
ptr_types |= set(re.findall(r'typedef\s+[\w\s\*]+?\(\s*\*\s*(\w+)\s*\)\s*\(', alltext))
ptr_types |= {'think_t', 'touch_t', 'use_t', 'pain_t', 'die_t', 'blocked_t', 'remove_t', 'LPVOID', 'PVOID'}


def body_after(m):
    i = alltext.index('{', m.end() - 1)
    depth = 0
    for j in range(i, len(alltext)):
        if alltext[j] == '{':
            depth += 1
        elif alltext[j] == '}':
            depth -= 1
            if depth == 0:
                return alltext[i + 1:j], j
    return None, None


def struct_body(typename):
    m = re.search(r'\bclass\s+' + typename + r'\b[^;{]*\{', alltext)
    if m:
        return body_after(m)[0]
    for m in re.finditer(r'typedef\s+struct\s*\w*\s*\{', alltext):
        body, j = body_after(m)
        if body is not None and re.match(r'\s*' + typename + r'\s*[;,]', alltext[j + 1:]):
            return body
    m = re.search(r'\bstruct\s+' + typename + r'\s*\{', alltext)
    if m:
        return body_after(m)[0]
    return None


def pointer_members(body):
    body = re.sub(r'\)\s*(const\s*)?\{[^{}]*\}', ');', body)      # inline member functions
    out = []
    for decl in body.split(';'):
        decl = ' '.join(decl.split())
        decl = re.sub(r'^(public|private|protected)\s*:\s*', '', decl)
        if not decl or decl.startswith('#'):
            continue
        fm = re.search(r'\(\s*\*\s*(\w+)\s*\)\s*\(', decl)
        if fm:
            out.append((fm.group(1), 'fnptr'))
            continue
        if '(' in decl:
            continue
        m = re.match(r'(?:(?:unsigned|signed|const|struct|class|volatile)\s+)*(\w+)\s+(.*)$', decl)
        if not m:
            continue
        base, rest = m.group(1), m.group(2)
        for part in rest.split(','):
            part = part.strip()
            nm = re.search(r'(\**)\s*(\w+)\s*(\[[^\]]*\])?\s*(:\s*\d+)?\s*$', part)
            if not nm:
                continue
            if nm.group(1) or base in ptr_types:
                out.append((nm.group(2), (nm.group(1) or base) + (nm.group(3) or '')))
    return out


tables = {}
for m in re.finditer(r'field_t\s+(\w+)\s*\[\]\s*=\s*\{(.*?)\n\s*\}\s*;', alltext, re.S):
    entries = re.findall(r'\{\s*"[^"]*"\s*,\s*\w+\s*\(\s*(\w+)\s*(\[\s*\d+\s*\])?\s*\)\s*,\s*(\w+)', m.group(2))
    # an array converted element by element counts as listed (with no [i]: as the whole member)
    tables[m.group(1)] = {name: (ftype if not idx else 'F_RESTORE_AS_NULL' if ftype == 'F_RESTORE_AS_NULL' else
                                 ftype + '_ELEMENTS') for name, idx, ftype in entries}
    for name, idx, ftype in entries:
        if idx:
            POINTER_TYPES.add(ftype + '_ELEMENTS')

pairs = set(re.findall(r'\w+\s*\(\s*f\s*,\s*[\w>\-]+\s*,\s*(\w+_fields)\s*,\s*sizeof\s*\(\s*(\w+)\s*\)\s*\)', alltext))
# tables used with a block of their own (the event generator's events: event_t)
for name in tables:
    if not any(name == p[0] for p in pairs):
        print('table not checked against a struct:', name)
pairs.add(('fields', 'edict_s'))
pairs |= {('item_info_fields', 'itemInfo_t'), ('event_generator_event_fields', 'event_t'),
          ('levelfields', 'level_locals_t'), ('ammo_touch_hook_fields', 'ammoTouchHook_t'),
          ('anim_hook_fields', 'animHook_t'), ('dynalight_hook_fields', 'dynalightHook_t'),
          ('gib_hook_fields', 'gibHook_t')}
problems = 0
for fields, typename in sorted(pairs):
    body = struct_body(typename)
    table = tables.get(fields)
    if body is None or table is None:
        print('?? %s / %s: %s' % (fields, typename, 'no struct' if body is None else 'no table'))
        continue
    pointer_names = set()
    for name, kind in pointer_members(body):
        pointer_names.add(name)
        t = table.get(name)
        if t is None:
            print('%-26s %-20s NOT LISTED      %-16s %s' % (fields, typename, kind, name))
            problems += 1
        elif t not in POINTER_TYPES:
            print('%-26s %-20s listed as %-6s %-16s %s' % (fields, typename, t, kind, name))
            problems += 1
        elif '[' in kind and t != 'F_RESTORE_AS_NULL' and not t.endswith('_ELEMENTS'):
            print('%-26s %-20s ARRAY as %-7s %-16s %s (only its first element converted)' % (fields, typename, t, kind, name))
            problems += 1
    # the other way round: a pointer field type for a member that is no pointer (an int read as a pointer)
    for name, t in table.items():
        if t in POINTER_TYPES and t != 'F_RESTORE_AS_NULL' and name not in pointer_names and \
                re.search(r'\b' + name + r'\b', body):
            print('%-26s %-20s %-6s on a non pointer member %s' % (fields, typename, t, name))
            problems += 1
print(len(pairs), 'tables,', problems, 'pointer members written raw')
