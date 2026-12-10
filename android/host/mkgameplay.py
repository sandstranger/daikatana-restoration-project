"""Gameplay scenario cfgs for the sanitizer runs (run_sanitizers.sh), one map per process, as a player plays it:
every weapon fired (select 1-7) while walking, strafing, jumping, crouching and looking around, the sidekick orders,
the HUD and the inventory; a save mid-fight, played on, loaded back; death (kill: 10000 damage, god off), fire to go
on, the save loaded; every weapon again; a second save and load; then a level change (gamemap) to the next map.
A second process, the phone's Continue, starts with the last save loaded, plays, saves and loads again.
One small cfg per step (<name>.cfg, <name>_1.cfg, ...), each exec'ing the next: the whole script in the command buffer
overflows it (SZ_GetSpace) as soon as an alias expands.
usage: mkgameplay.py <out dir> <map> [next map]   ->  gp_<map>*.cfg and gpc_<map>*.cfg"""
import glob
import os
import sys

out, mapname = sys.argv[1], sys.argv[2]
nextmap = sys.argv[3] if len(sys.argv) > 3 else None

HEAD = [
    'alias w10 "wait;wait;wait;wait;wait;wait;wait;wait;wait;wait"',
    'alias w50 "w10;w10;w10;w10;w10"',
    'alias w200 "w50;w50;w50;w50"',
    'alias fire "+attack;w10;w10;w10;-attack;w10"',
    'alias burst "+attack;w50;-attack;w10"',
    'alias move "+forward;w50;-forward;+back;w10;w10;-back;+moveup;w10;-moveup;+movedown;w10;w10;-movedown"',
    'alias strafe "+moveleft;w10;w10;-moveleft;+moveright;w10;w10;-moveright"',
    'alias look "+left;w10;w10;-left;+right;w10;w10;w10;-right;+lookup;w10;-lookup;+lookdown;w10;w10;-lookdown;centerview"',
    'alias orders "sidekick_get;w10;sidekick_come;w10;sidekick_stay;w10;sidekick_attack;w10;sidekick_backoff;w10;sidekick_swap;w10;sidekick_swap;w10"',
    'alias huds "show_huds;w10;hud_cycle;w10;hud_next;w10;hud_previous;w10;hud_use;w10;inv_next;w10;inv_prev;w10;inv_open;w10;inv_open;w10;show_huds;w10"',
    'set sv_cinematics 0',
    'set developer 1',
    'set unlimited_saves 1',
]


def save(name):
    # the game refuses a save in the air or on a moving platform (P_CanSave): standing still first, and once more
    # after a while if it was refused
    return ['-forward', '-attack', 'w50', 'save %s' % name, 'w200', 'save %s' % name, 'w50']


def weapon(slot):
    return ['weapon_select_%d' % slot, 'w50', 'fire', 'move', 'fire', 'strafe', 'burst', 'look', 'fire',
            'weapnext', 'w10', 'fire']


def write_chain(name, steps, last):
    for old in glob.glob(os.path.join(out, name + '_*.cfg')):
        os.remove(old)
    parts = []
    cur = list(HEAD)
    for step in steps:
        cur += step
        parts.append(cur)
        cur = []
    for n, lines in enumerate(parts):
        part = name if n == 0 else '%s_%d' % (name, n)
        follow = ['exec %s_%d.cfg' % (name, n + 1)] if n + 1 < len(parts) else last
        open(os.path.join(out, part + '.cfg'), 'w', newline='\n').write('\n'.join(lines + follow) + '\n')
    return len(parts)


save1, save2, save3 = 'gp1_' + mapname, 'gp2_' + mapname, 'gp3_' + mapname
settle = ['w200', 'w200', 'w200']
steps = [
    ['map %s' % mapname] + settle,
    ['god', 'give all', 'w10', 'condump gp_%s_start' % mapname],
]
steps += [weapon(s) for s in (1, 2, 3, 4)]
steps += [['orders', 'huds']]
steps += [save(save1) + ['condump gp_%s_saved1' % mapname]]
steps += [weapon(5), ['move', 'strafe', 'fire']]
steps += [['load %s' % save1] + settle + ['condump gp_%s_loaded1' % mapname]]
steps += [weapon(s) for s in (6, 7)]
steps += [['kill', 'w200', 'fire', 'w200', 'w200', 'condump gp_%s_died' % mapname]]
steps += [['load %s' % save1] + settle + ['god', 'w10', 'condump gp_%s_loaded2' % mapname]]
steps += [weapon(s) for s in (1, 3, 5, 7)]
steps += [['orders', 'huds']]
steps += [save(save2) + ['load %s' % save2] + settle + ['condump gp_%s_loaded3' % mapname]]
steps += [weapon(2), ['move', 'look']]
if nextmap:
    steps += [['gamemap %s' % nextmap] + settle + ['god', 'w10'], weapon(1), ['condump gp_%s_next' % mapname]]
steps += [['screenshot', 'w10', 'condump gp_%s_end' % mapname]]
n1 = write_chain('gp_' + mapname, steps, ['quit'])

cont = [
    ['w50', 'load %s' % save2] + settle + ['god', 'w10', 'condump gpc_%s_loaded' % mapname],
]
cont += [weapon(s) for s in (2, 4, 6)]
cont += [save(save3) + ['load %s' % save3] + settle + ['condump gpc_%s_loaded2' % mapname]]
cont += [weapon(1), ['screenshot', 'w10', 'condump gpc_%s_end' % mapname]]
n2 = write_chain('gpc_' + mapname, cont, ['quit'])
print(mapname, n1, 'steps', n2, 'continue steps')
