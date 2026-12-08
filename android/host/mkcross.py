"""A savegame of an earlier run loaded by a new process (its pointers would be those of the run that saved), played,
saved, loaded again, played; then a level change from the loaded game. usage: mkcross.py <out dir> <name> <save>
<next map>"""
import sys

out, name, save, nextmap = sys.argv[1:5]
lines = [
    'alias w10 "wait;wait;wait;wait;wait;wait;wait;wait;wait;wait"',
    'alias w50 "w10;w10;w10;w10;w10"',
    'alias fire "+attack;w10;w10;w10;-attack;weapnext;w10"',
    'alias play "+forward;w50;-forward;+left;w10;w10;-left;+forward;+moveup;w10;w10;-moveup;w10;-forward;fire;fire;fire;fire;+right;w10;w10;-right;+back;w50;-back"',
    'set sv_cinematics 0', 'set developer 1', 'set unlimited_saves 1',
    'w50',
    'load %s' % save, 'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
    'god', 'notarget', 'play', 'fire', 'fire',
    'save dksan3_%s' % name, 'w50',
    'load dksan3_%s' % name, 'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
    'play', 'screenshot', 'w10',
    'gamemap %s' % nextmap, 'w50', 'w50', 'w50', 'w50', 'w50', 'w50',
    'play', 'screenshot', 'w10',
    'quit', '']
open('%s/%s.cfg' % (out, name), 'w', newline='\n').write('\n'.join(lines))
print(name)
