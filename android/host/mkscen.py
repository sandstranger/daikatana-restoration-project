"""Scenario cfgs for the sanitizer runs: each map of a list in turn (the first by "map", the next by "gamemap": a
level change that carries the player over), played for a while (god, every item, walk, turn, jump, fire every
weapon), saved, played, loaded, played, saved and loaded again; quit at the end.
One small cfg per map (<name>.cfg, <name>_1.cfg, ...), each exec'ing the next: the whole script in the command
buffer overflowed it (SZ_GetSpace) as soon as an alias expanded.
usage: mkscen.py <out dir> <name> <maps...>   (-single: every map by "map", -nosave: no save/load)"""
import glob
import os
import sys

args = sys.argv[1:]
single = '-single' in args
nosave = '-nosave' in args
args = [a for a in args if not a.startswith('-')]
out, name, maps = args[0], args[1], args[2:]
for old in glob.glob(os.path.join(out, name + '_*.cfg')):
    os.remove(old)

head = [
    'alias w10 "wait;wait;wait;wait;wait;wait;wait;wait;wait;wait"',
    'alias w50 "w10;w10;w10;w10;w10"',
    'alias fire "+attack;w10;w10;w10;-attack;weapnext;w10"',
    'alias play "+forward;w50;-forward;+left;w10;w10;-left;+forward;+moveup;w10;w10;-moveup;w10;-forward;fire;fire;fire;fire;+right;w10;w10;-right;+back;w50;-back"',
    'set sv_cinematics 0',
    'set developer 1',
    'set unlimited_saves 1',
]


def part_name(n):
    return name if n == 0 else '%s_%d' % (name, n)


for n, m in enumerate(maps):
    lines = list(head) if n == 0 else []
    lines += [('map %s' if (n == 0 or single) else 'gamemap %s') % m,
              'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
              'god', 'notarget', 'give all', 'w10',
              'play', 'fire', 'fire', 'fire', 'fire']
    if not nosave:
        lines += ['save dksan_%s' % name, 'w50',
                  'play',
                  'load dksan_%s' % name, 'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
                  'play',
                  'save dksan2_%s' % name, 'w50', 'load dksan2_%s' % name, 'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
                  'play']
    lines += ['screenshot', 'w10']
    lines += ['exec %s.cfg' % part_name(n + 1)] if n + 1 < len(maps) else ['quit']
    open(os.path.join(out, part_name(n) + '.cfg'), 'w', newline='\n').write('\n'.join(lines) + '\n')
print(name, len(maps), 'maps')
