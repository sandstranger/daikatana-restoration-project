#!/bin/bash
# gameplay.sh <bin dir> <work prefix> <parallel> <maps...>: mkgameplay.py's scenario, one map per process (N at once):
# the game played, saved, loaded, died, loaded, changed level; then the Continue process (the last save loaded at the
# start) in the same work dir. DK_GAME: the game folder (on a file system with 32 bit inode numbers for a 32 bit
# build without LFS); DK_RUNNER / DK_ASAN_EXTRA / DK_UBSAN_EXTRA pass through to run_sanitizers.sh.
# One line per map: the exit codes, the sanitizer reports, saves and loads done, errors, and the steps reached
# (condump markers).
HOST=$(dirname "$(readlink -f "$0")")
GAME=${DK_GAME:?the game folder}
BIN=$(readlink -f "$1") WP=$2 P=$3
shift 3
SCEN=$(dirname "$WP")/gameplay-scen
mkdir -p "$SCEN"
maps=("$@")
for i in "${!maps[@]}"; do
    python3 "$HOST/mkgameplay.py" "$SCEN" "${maps[$i]}" ${maps[$((i + 1))]:-} > /dev/null
done

one() {
    local m=$1 w=${WP}$1
    rm -rf "$w"
    mkdir -p "$w"
    local r1 r2
    r1=$("$HOST/run_sanitizers.sh" "$BIN" "$GAME" "$w" "$SCEN/gp_$m.cfg" 3000 | head -1)
    r2=$("$HOST/run_sanitizers.sh" "$BIN" "$GAME" "$w" "$SCEN/gpc_$m.cfg" 1800 | head -1)
    local reports=$(cat "$w"/*.reports 2>/dev/null | grep -c .)
    local saves=$(cat "$w"/gp*.log | grep -c "Saving game")
    local loads=$(cat "$w"/gp*.log | grep -c "Loading game")
    local refused=$(cat "$w"/gp*.log | grep -c "You can not save")
    local nosave=$(cat "$w"/gp*.log | grep -c "No such savegame")
    local nosound=$(cat "$w"/gp*.log | grep -c "Could not load")
    local errors=$(cat "$w"/gp*.log | grep -E "Sys_Error|ERROR:|Error:" | grep -vc "removing entity")
    local steps=$(ls "$w"/game/data/*.txt 2>/dev/null | sed -E 's|.*/gpc?_[a-z0-9]+_||; s|\.txt$||' | sort | tr '\n' ',')
    echo "$m gp:$r1 gpc:$r2 reports=$reports saves=$saves refused=$refused loads=$loads nosave=$nosave nosound=$nosound errors=$errors steps=$steps"
}
export -f one
export HOST GAME BIN WP SCEN
printf '%s\n' "${maps[@]}" | xargs -P "$P" -I{} bash -c 'one {}'
