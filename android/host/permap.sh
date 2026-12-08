#!/bin/bash
# permap.sh <bin dir> <work prefix> <parallel> <maps...>: one map per run (map, play, save, load, play, save, load),
# N runs at once. DK_RUNNER / DK_ASAN_EXTRA / DK_UBSAN_EXTRA pass through to run_san.sh.
S=${DK_SCEN_DIR:?the folder of the scenario scripts (mkscen.py) and scen/}
GAME=${DK_GAME:?the retail game folder}
BIN=$1 WP=$2 P=$3
shift 3
mkdir -p $S/scen/pm "$(dirname "$WP")"
for m in "$@"; do
    python3 $S/mkscen.py $S/scen/pm pm_$m $m > /dev/null
done
printf '%s\n' "$@" | xargs -P "$P" -I{} bash -c \
    "$(dirname "$(readlink -f "$0")")/run_sanitizers.sh $BIN \"$GAME\" ${WP}{} $S/scen/pm/pm_{}.cfg 5400 > ${WP}{}.out 2>&1"
echo permap done
