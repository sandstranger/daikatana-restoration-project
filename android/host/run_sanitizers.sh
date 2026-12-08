#!/bin/bash
# run_sanitizers.sh <build bin dir> <game folder> <work dir> <cfg> [seconds]
#
# The Linux host build (android/host) under ASan and UBSan on the retail game's data. The game folder is not
# written to: <work dir>/game/data holds links to its paks and sound/music/model folders and copies of its small
# files (the configs the game rewrites). <cfg> (a file of console commands, exec'd after the start) is copied into
# it; the game is killed after [seconds] (default 120) if it has not quit. Offscreen (EGL), no sound device.
# Reports: <work dir>/<cfg name>.log (the game's output) and <cfg name>.reports (one line per distinct report,
# symbolize_reports.py: the stacks are symbolized after the run - the sanitizers' llvm-symbolizer pipe hung the
# game when several of its threads reported at once).
set -u
BIN=$(readlink -f "$1")
GAME=$2
WORK=$(readlink -f "$3")
CFG=$4
SECS=${5:-120}
NAME=$(basename "$CFG" .cfg)

mkdir -p "$WORK/game/data"
for f in "$GAME"/data/*; do
    b=$(basename "$f")
    t="$WORK/game/data/$b"
    case "$b" in
        *.pak|models|music|sounds|maps|textures|pics) [ -e "$t" ] || ln -s "$f" "$t" ;;
        *) [ -d "$f" ] || cp -f "$f" "$t"; chmod u+w "$t" 2>/dev/null ;;
    esac
done
cp -f "$CFG" "$WORK/game/data/$NAME.cfg"

# the symbolizer of the compiler that built it (DK_SYMBOLIZER), else the newest llvm-N one, else the one on PATH
SYMB=${DK_SYMBOLIZER:-$(ls -d /usr/lib/llvm-*/bin/llvm-symbolizer 2>/dev/null | sort -V | tail -1)}
SYMB=${SYMB:-$(command -v llvm-symbolizer)}
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=0:detect_stack_use_after_return=0:alloc_dealloc_mismatch=0:abort_on_error=0:symbolize=0
export UBSAN_OPTIONS=print_stacktrace=1:report_error_type=1:halt_on_error=0:symbolize=0
export SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy
export LD_LIBRARY_PATH="$BIN${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

cd "$WORK/game" || exit 1
timeout -s KILL "$SECS" "$BIN/daikatana_host" +set vid_fullscreen 0 +set gl_mode 3 +exec "$NAME.cfg" \
    > "$WORK/$NAME.log" 2>&1
echo "exit=$?"
python3 "$(dirname "$(readlink -f "$0")")/symbolize_reports.py" "$SYMB" "$WORK/$NAME.log" > "$WORK/$NAME.reports"
echo "$(grep -c 'runtime error:' "$WORK/$NAME.log") ubsan, $(grep -c 'ERROR: AddressSanitizer' "$WORK/$NAME.log") asan, $(wc -l < "$WORK/$NAME.reports") distinct"
