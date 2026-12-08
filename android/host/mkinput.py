"""input.cfg + input.txt: the console, keyboard, mouse, gamepad (hotplug) and menu under the sanitizers.
usage: mkinput.py <out dir> <name> <map> [frame scale]"""
import sys

out, name, mapname = sys.argv[1], sys.argv[2], sys.argv[3]
scale = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
steps = []
f = [400]


def at(cmd, gap=4):
    steps.append((int(f[0] * scale), cmd))
    f[0] += gap


def tap(key, gap=4):
    at('key %s tap' % key, gap)


def console_line(text):
    at('type %s' % text, 2)
    tap('Return', 6)


# --- the console: open, commands, a long listing scrolled, history, completion, editing, close
at('log console', 1)
tap('`', 10)
console_line('god')
console_line('give all')
console_line('cvarlist')
console_line('cmdlist')
for _ in range(8):
    tap('PageUp')
for _ in range(8):
    tap('PageDown')
for _ in range(4):
    tap('Up')
tap('Down')
at('type gi', 2)
tap('Tab', 6)
tap('Tab', 6)
for _ in range(6):
    tap('Backspace', 2)
console_line('echo dksan console')
console_line('nonexistentcommand_dksan')
tap('`', 10)
# open and close in a row
for _ in range(12):
    tap('`', 3)
f[0] += 20

# --- keyboard: walk, turn, jump, fire, weapons, scoreboard
at('log keyboard', 1)
for key, frames in (('Up', 50), ('Left', 25), ('Right', 25), ('Down', 30), ('W', 30), ('A', 20), ('S', 20), ('D', 20)):
    at('key %s down' % key, frames)
    at('key %s up' % key, 4)
tap('Space', 15)
at('key Left Ctrl down', 40)
at('key Left Ctrl up', 6)
for n in '1234567890':
    tap(n, 12)
at('key Tab down', 20)
at('key Tab up', 6)
tap('F1', 10)
tap('Escape', 15)

# --- mouse: look around, fire, alt fire, wheel
at('log mouse', 1)
for dx, dy in ((40, 0), (-80, 0), (40, 20), (0, -40), (0, 20), (120, 0), (-120, 0)):
    at('mmove %d %d' % (dx, dy), 3)
for _ in range(4):
    at('mbutton 1 tap', 12)
at('mbutton 3 tap', 12)
at('mbutton 2 tap', 12)
for n in (1, 1, -1, -1, 1, -1):
    at('wheel %d' % n, 8)
f[0] += 20

# --- gamepad: hotplug, every axis, every button, out and in again
at('log gamepad', 1)
at('padattach', 20)
for axis in range(6):
    for v in (-32768, -16000, 0, 16000, 32767, 0):
        at('padaxis %d %d' % (axis, v), 3)
for b in range(15):
    at('padbutton %d tap' % b, 8)
at('padaxis 1 -32767', 40)
at('padaxis 1 0', 4)
at('paddetach', 20)
at('padattach', 20)
for b in (0, 1, 9, 10, 4, 5):
    at('padbutton %d tap' % b, 8)
at('padaxis 2 30000', 20)
at('padaxis 2 0', 4)
at('paddetach', 30)

# --- the menu: each item of the main menu opened and left
at('log menu', 1)
for item in range(12):
    tap('Escape', 25)          # the main menu
    for _ in range(item):
        tap('Down', 4)
    tap('Return', 30)          # its submenu
    tap('Down', 6)
    tap('Up', 6)
    tap('Escape', 15)          # back
    tap('Escape', 25)          # out of the menu
# the tilde over the menu leaves it (keys.cpp, "5.08 dsn allow tilde to escape from menu"), then opens the console
tap('Escape', 20)
tap('`', 20)
tap('`', 10)
console_line('echo console after the menu')
tap('`', 10)

# --- save and load typed in the console
at('log save load', 1)
tap('`', 10)
console_line('save dksaninput')
tap('`', 60)
tap('`', 10)
# the commands after a load run once the client is back in the game: condump writes the file the script waits for
# (the level loads again: the frames of the load screen are not counted). The load closes the console.
console_line('load dksaninput;condump dksan_%s_loaded' % name)
at('wait data/dksan_%s_loaded.txt' % name, 30)
tap('`', 10)
console_line('echo after load')
tap('`', 30)
at('log end', 1)
tap('`', 10)
console_line('quit')
last = f[0]

# the frames count from the level loaded: the cfg condumps this file after the map (input_harness.c, "start")
ready = 'data/dksan_%s_ready.txt' % name
open('%s/%s.txt' % (out, name), 'w', newline='\n').write('start %s\n' % ready +
                                                          '\n'.join('%d %s' % s for s in steps) + '\n')
waits = int((last * scale) / 50) * 3 + 100   # a fallback: the harness quits through the console
cfg = ['alias w10 "wait;wait;wait;wait;wait;wait;wait;wait;wait;wait"',
       'alias w50 "w10;w10;w10;w10;w10"',
       'set sv_cinematics 0', 'set developer 1', 'set in_joystick 1', 'set in_mouse 1', 'set unlimited_saves 1',
       'map %s' % mapname, 'condump dksan_%s_ready' % name, '']
# (no waits after the map: the commands typed in the console are added after the buffer's contents; the
# harness types quit at the end, run_sanitizers.sh's timeout is the fallback. The commands after "map" run once the
# client is in the game: condump then writes the file the script starts at)
open('%s/%s.cfg' % (out, name), 'w', newline='\n').write('\n'.join(cfg))
print(name, len(steps), 'steps, last frame', int(last * scale), 'waits', waits * 50)
